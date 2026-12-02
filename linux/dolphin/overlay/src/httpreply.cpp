#include "httpreply.h"

#include <functional>
#include <utility>

namespace httpdetail {

constexpr qsizetype kMaxHeaderBlock = 64 * 1024;
constexpr qsizetype kMaxChunkLine = 1024;

// The framing both parsers share: the status line and headers, then the body split out of Content-Length, chunked or
// until-close framing and handed to a sink. Never buffers the body itself.
class Decoder {
public:
    // The sink takes body bytes and returns false (after setting m_error through fail) to stop.
    using Sink = std::function<bool(QByteArrayView)>;
    // maxBody < 0 means no cap on a declared length.
    Decoder(qsizetype maxBody, Sink sink) : m_maxBody(maxBody), m_sink(std::move(sink)) {}

    HttpState feed(QByteArrayView data) {
        if (m_state != HttpState::Incomplete) return m_state;
        m_buf.append(data.data(), data.size());
        process();
        // Consumed bytes are skipped by offset while parsing and dropped once here, so a feed holding many tiny chunks
        // costs linear time
        if (m_pos > 0) {
            m_buf.remove(0, m_pos);
            m_pos = 0;
        }
        return m_state;
    }

    HttpState finish() {
        if (m_state != HttpState::Incomplete) return m_state;
        if (m_phase == Phase::UntilClose) m_state = HttpState::Done;
        else fail(QStringLiteral("The connection closed before the reply was complete"));
        return m_state;
    }

    int status() const { return m_status; }
    QString error() const { return m_error; }
    bool fail(const QString &why) {
        m_state = HttpState::Error;
        m_error = why;
        m_buf.clear();
        m_pos = 0;
        return false;
    }

private:
    enum class Phase { Headers, Length, ChunkSize, ChunkData, ChunkEnd, Trailer, UntilClose, Finished };

    static bool isHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

    void process() {
        while (m_state == HttpState::Incomplete) {
            bool progress = false;
            switch (m_phase) {
            case Phase::Headers: progress = parseHeaders(); break;
            case Phase::Length: progress = takeLength(); break;
            case Phase::ChunkSize: progress = parseChunkSize(); break;
            case Phase::ChunkData: progress = takeChunk(); break;
            case Phase::ChunkEnd: progress = parseChunkEnd(); break;
            case Phase::Trailer: progress = parseTrailer(); break;
            case Phase::UntilClose: progress = takeAll(); break;
            case Phase::Finished: m_state = HttpState::Done; break;
            }
            if (!progress) break;
        }
    }

    void done() {
        setPhase(Phase::Finished);
        m_state = HttpState::Done;
        m_buf.clear();
        m_pos = 0;
    }

    // Every phase change goes through here so a search offset from one phase never leaks into the next
    void setPhase(Phase p) {
        m_phase = p;
        m_scan = 0;
    }

    qsizetype avail() const { return m_buf.size() - m_pos; }

    bool parseHeaders() {
        // Resume the terminator search where the last one stopped (less 3 bytes, in case it straddles two feeds)
        qsizetype end = m_buf.indexOf("\r\n\r\n", m_pos + m_scan);
        if (end < 0) {
            if (avail() > kMaxHeaderBlock) return fail(QStringLiteral("The reply headers are too large"));
            m_scan = qMax<qsizetype>(0, avail() - 3);
            return false;
        }
        end -= m_pos;
        if (end > kMaxHeaderBlock) return fail(QStringLiteral("The reply headers are too large"));
        const QByteArray block = m_buf.mid(m_pos, end);
        m_pos += end + 4;

        const QList<QByteArray> lines = block.split('\n');
        const QByteArray statusLine = lines.first().trimmed();
        // HTTP/1.x SP 3-digit-status [SP reason]
        if (statusLine.size() < 12 || !statusLine.startsWith("HTTP/1.") || statusLine[7] < '0' || statusLine[7] > '9' ||
            statusLine[8] != ' ')
            return fail(QStringLiteral("Malformed status line"));
        for (int i = 9; i < 12; ++i)
            if (statusLine[i] < '0' || statusLine[i] > '9') return fail(QStringLiteral("Malformed status line"));
        if (statusLine.size() > 12 && statusLine[12] != ' ') return fail(QStringLiteral("Malformed status line"));
        m_status = statusLine.mid(9, 3).toInt();
        if (m_status < 200) return fail(QStringLiteral("Unexpected informational reply"));

        bool chunked = false;
        qint64 length = -1;
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines[i].trimmed();
            const qsizetype colon = line.indexOf(':');
            if (colon <= 0) return fail(QStringLiteral("Malformed header"));
            const QByteArray name = line.left(colon).trimmed().toLower();
            const QByteArray value = line.mid(colon + 1).trimmed();
            if (name == "transfer-encoding") {
                if (value.toLower().contains("chunked")) chunked = true;
            } else if (name == "content-length") {
                bool ok = false;
                const qint64 n = value.toLongLong(&ok);
                const bool digits = !value.isEmpty() && value.toStdString().find_first_not_of("0123456789") == std::string::npos;
                if (!ok || !digits || n < 0) return fail(QStringLiteral("Bad Content-Length"));
                if (length >= 0 && length != n) return fail(QStringLiteral("Conflicting Content-Length"));
                length = n;
            }
        }

        if (m_status == 204 || m_status == 304) {
            done();
            return false;
        }
        if (chunked) {
            setPhase(Phase::ChunkSize);
        } else if (length >= 0) {
            if (m_maxBody >= 0 && length > m_maxBody) return fail(QStringLiteral("The reply body is too large"));
            m_remaining = length;
            if (length == 0) {
                done();
                return false;
            }
            setPhase(Phase::Length);
        } else {
            setPhase(Phase::UntilClose);
        }
        return true;
    }

    bool deliver(qsizetype n) {
        if (n > 0 && !m_sink(QByteArrayView(m_buf).sliced(m_pos, n))) {
            if (m_state != HttpState::Error) fail(QStringLiteral("The reply body was refused"));
            return false;
        }
        m_pos += n;
        return true;
    }

    bool takeLength() {
        if (avail() == 0) return false;
        const qsizetype n = qMin<qint64>(avail(), m_remaining);
        if (!deliver(n)) return false;
        m_remaining -= n;
        if (m_remaining == 0) {
            done();
            return false;
        }
        return false; // all buffered bytes consumed
    }

    bool takeAll() {
        if (avail() == 0) return false;
        if (!deliver(avail())) return false;
        return false;
    }

    bool parseChunkSize() {
        const qsizetype found = m_buf.indexOf("\r\n", m_pos);
        if (found < 0) {
            if (avail() > kMaxChunkLine) return fail(QStringLiteral("Malformed chunk"));
            return false;
        }
        const qsizetype eol = found - m_pos;
        if (eol > kMaxChunkLine) return fail(QStringLiteral("Malformed chunk"));
        QByteArray size = m_buf.mid(m_pos, eol);
        const qsizetype semi = size.indexOf(';'); // chunk extensions are ignored
        if (semi >= 0) size.truncate(semi);
        size = size.trimmed();
        if (size.isEmpty() || size.size() > 15) return fail(QStringLiteral("Malformed chunk"));
        for (char c : size)
            if (!isHex(c)) return fail(QStringLiteral("Malformed chunk"));
        m_remaining = size.toLongLong(nullptr, 16);
        m_pos += eol + 2;
        if (m_remaining == 0) {
            setPhase(Phase::Trailer);
            m_trailerBytes = 0;
        } else {
            setPhase(Phase::ChunkData);
        }
        return true;
    }

    bool takeChunk() {
        if (avail() == 0) return false;
        const qsizetype n = qMin<qint64>(avail(), m_remaining);
        if (!deliver(n)) return false;
        m_remaining -= n;
        if (m_remaining == 0) {
            setPhase(Phase::ChunkEnd);
            return true;
        }
        return false;
    }

    bool parseChunkEnd() {
        if (avail() < 2) return false;
        if (m_buf.at(m_pos) != '\r' || m_buf.at(m_pos + 1) != '\n') return fail(QStringLiteral("Malformed chunk"));
        m_pos += 2;
        setPhase(Phase::ChunkSize);
        return true;
    }

    // After the zero chunk: trailer lines (ignored) up to the empty line
    bool parseTrailer() {
        for (;;) {
            const qsizetype found = m_buf.indexOf("\r\n", m_pos + m_scan);
            if (found < 0) {
                if (m_trailerBytes + avail() > kMaxHeaderBlock) return fail(QStringLiteral("The reply trailer is too large"));
                m_scan = qMax<qsizetype>(0, avail() - 1); // resume here, less the CR that may be half of the terminator
                return false;
            }
            const qsizetype eol = found - m_pos;
            m_scan = 0;
            m_trailerBytes += eol + 2;
            if (m_trailerBytes > kMaxHeaderBlock) return fail(QStringLiteral("The reply trailer is too large"));
            const bool empty = eol == 0;
            m_pos += eol + 2;
            if (empty) {
                done();
                return false;
            }
        }
    }

    qsizetype m_maxBody;
    Sink m_sink;
    QByteArray m_buf;
    Phase m_phase = Phase::Headers;
    HttpState m_state = HttpState::Incomplete;
    int m_status = 0;
    qint64 m_remaining = 0;
    qsizetype m_trailerBytes = 0;
    qsizetype m_pos = 0;  // the start of the unconsumed bytes in m_buf
    qsizetype m_scan = 0; // how far into them a terminator search already looked
    QString m_error;
};

} // namespace httpdetail

using httpdetail::Decoder;

// ---- HttpReply ----

HttpReply::HttpReply(qsizetype maxBody) : m_maxBody(maxBody) {
    m_dec = std::make_unique<Decoder>(maxBody, [this](QByteArrayView d) {
        if (m_body.size() + d.size() > m_maxBody) return m_dec->fail(QStringLiteral("The reply body is too large"));
        m_body.append(d.data(), d.size());
        return true;
    });
}
HttpReply::~HttpReply() = default;

HttpReply::State HttpReply::feed(QByteArrayView data) { return m_dec->feed(data); }
HttpReply::State HttpReply::finish() { return m_dec->finish(); }
int HttpReply::status() const { return m_dec->status(); }
QByteArray HttpReply::body() const { return m_body; }
QString HttpReply::error() const { return m_dec->error(); }

// ---- HttpLineStream ----

HttpLineStream::HttpLineStream(qsizetype maxLine) : m_maxLine(maxLine) {
    m_dec = std::make_unique<Decoder>(-1, [this](QByteArrayView d) {
        m_pending.append(d.data(), d.size());
        qsizetype start = 0;
        for (;;) {
            const qsizetype nl = m_pending.indexOf('\n', qMax(start, m_scanned)); // never rescan what was searched
            if (nl < 0) break;
            if (nl - start > m_maxLine) return m_dec->fail(QStringLiteral("An event line is too long"));
            QByteArray line = m_pending.mid(start, nl - start);
            if (line.endsWith('\r')) line.chop(1);
            if (!line.trimmed().isEmpty()) m_lines.append(line);
            start = nl + 1;
            m_scanned = 0;
        }
        if (start > 0) m_pending.remove(0, start);
        m_scanned = m_pending.size();
        if (m_pending.size() > m_maxLine) return m_dec->fail(QStringLiteral("An event line is too long"));
        return true;
    });
}
HttpLineStream::~HttpLineStream() = default;

HttpLineStream::State HttpLineStream::feed(QByteArrayView data) { return m_dec->feed(data); }
int HttpLineStream::status() const { return m_dec->status(); }
QString HttpLineStream::error() const { return m_dec->error(); }
QList<QByteArray> HttpLineStream::takeLines() { return std::exchange(m_lines, {}); }
