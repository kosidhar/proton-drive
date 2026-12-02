// Parsers for the daemon's HTTP/1.1 replies over its control socket: a whole reply (Content-Length, chunked or until close)
// and the /fm/events stream (a chunked or until-close body split into lines). Both are bounded and take bytes as they arrive.
#pragma once

#include <QByteArray>
#include <QtGlobal>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QByteArrayView>
#else
#include "qt5compat.h"
#endif
#include <QList>
#include <QString>
#include <memory>

constexpr qsizetype kMaxStatesBody = 64 * 1024 * 1024; // the largest /fm/states reply accepted
constexpr qsizetype kMaxEventLine = 8 * 1024 * 1024;   // the longest /fm/events line accepted

enum class HttpState { Incomplete, Done, Error };

namespace httpdetail {
class Decoder;
}

// One whole reply. Done means the full body is in (204 and 304 have none; 1xx is an Error, the daemon never sends it).
class HttpReply {
public:
    using State = HttpState;
    explicit HttpReply(qsizetype maxBody);
    ~HttpReply();
    HttpReply(const HttpReply &) = delete;
    HttpReply &operator=(const HttpReply &) = delete;

    State feed(QByteArrayView data);
    State finish(); // the peer closed
    int status() const;
    QByteArray body() const;
    QString error() const;

private:
    std::unique_ptr<httpdetail::Decoder> m_dec;
    QByteArray m_body;
    qsizetype m_maxBody;
};

// The event stream. The status is known once the headers are in; the stream stays Incomplete while open and is Done
// when the terminating zero-length chunk (or the declared length) arrives.
class HttpLineStream {
public:
    using State = HttpState;
    explicit HttpLineStream(qsizetype maxLine);
    ~HttpLineStream();
    HttpLineStream(const HttpLineStream &) = delete;
    HttpLineStream &operator=(const HttpLineStream &) = delete;

    State feed(QByteArrayView data);
    int status() const;
    // Complete non-empty lines, without their line ending. The caller must call this after every feed(): the lines
    // waiting here are not capped, only a single line is.
    QList<QByteArray> takeLines();
    QString error() const;

private:
    std::unique_ptr<httpdetail::Decoder> m_dec;
    QByteArray m_pending;
    qsizetype m_scanned = 0;
    QList<QByteArray> m_lines;
    qsizetype m_maxLine;
};
