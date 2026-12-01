#include "daemonclient.h"

#include "httpreply.h"
#include "logging.h"
#include "paths.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>

namespace {

QByteArray requestFor(const QByteArray &target) {
    return "GET " + target + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
}

QStringList stringsOf(const QJsonValue &v) {
    QStringList out;
    for (const QJsonValue &e : v.toArray())
        if (e.isString()) out << e.toString();
    return out;
}

// One GET on its own connection. Deletes itself when it has called back, or when its parent (the client) goes.
class GetRequest : public QObject {
public:
    GetRequest(const QString &socketPath, const QByteArray &target, const Timings &t, DaemonClient::GetDone done, QObject *parent)
        : QObject(parent), m_done(std::move(done)), m_reply(kMaxStatesBody), m_readMs(t.readMs), m_request(requestFor(target)) {
        m_socket = new QLocalSocket(this);
        m_timer.setSingleShot(true);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { finish(std::nullopt); });
        QObject::connect(m_socket, &QLocalSocket::connected, this, [this] {
            m_socket->write(m_request);
            m_timer.start(m_readMs);
        });
        QObject::connect(m_socket, &QLocalSocket::readyRead, this, [this] {
            m_timer.start(m_readMs);
            if (m_reply.feed(m_socket->readAll()) != HttpState::Incomplete) complete(m_reply.status());
        });
        QObject::connect(m_socket, &QLocalSocket::disconnected, this, [this] {
            if (m_reply.finish() == HttpState::Incomplete) finish(std::nullopt);
            else complete(m_reply.status());
        });
        QObject::connect(m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
            if (e != QLocalSocket::PeerClosedError) finish(std::nullopt);  // a close ends in disconnected()
        });
        // Connecting can fail on the spot (no socket file, nobody listening), so it starts from the event loop: the
        // callback must never run inside get()
        QMetaObject::invokeMethod(
            this,
            [this, socketPath, connectMs = t.connectMs] {
                m_timer.start(connectMs);
                m_socket->connectToServer(socketPath);
            },
            Qt::QueuedConnection);
    }

private:
    void complete(int status) {
        if (m_reply.finish() != HttpState::Done) return finish(std::nullopt);
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(m_reply.body(), &err);
        m_status = status;
        finish(err.error == QJsonParseError::NoError ? std::optional<QJsonDocument>(doc) : std::nullopt);
    }
    void finish(std::optional<QJsonDocument> body) {
        if (m_finished) return;
        m_finished = true;
        m_timer.stop();
        m_socket->disconnect(this);
        m_socket->abort();
        if (m_done) m_done(std::move(body), m_status);
        deleteLater();
    }

    DaemonClient::GetDone m_done;
    HttpReply m_reply;
    QLocalSocket *m_socket;
    QTimer m_timer;
    int m_readMs;
    QByteArray m_request;
    int m_status = 0;
    bool m_finished = false;
};

}  // namespace

DaemonClient::DaemonClient(QString socketPath, uint uid, Timings timings, QObject *parent)
    : QObject(parent), m_socketPath(std::move(socketPath)), m_uid(uid), m_t(std::move(timings)) {
    m_idle.setSingleShot(true);
    m_retry.setSingleShot(true);
    connect(&m_idle, &QTimer::timeout, this, &DaemonClient::streamFailed);
    connect(&m_retry, &QTimer::timeout, this, &DaemonClient::openStream);
}

DaemonClient::~DaemonClient() {
    if (m_stream) {
        m_stream->disconnect(this);
        m_stream->abort();
    }
    delete m_lines;
}

bool DaemonClient::folderTrusted() {
    const QString folder = QFileInfo(m_socketPath).absolutePath();
    const QString problem = socketFolderProblem(folder, m_uid);
    if (problem.isEmpty()) {
        m_warned = false;
        return true;
    }
    const QFileInfo info(folder);
    if (!info.exists() && !info.isSymLink()) return false;  // no daemon running: nothing to say
    if (!m_warned) {
        m_warned = true;
        qCWarning(overlayLog).noquote() << problem;
    }
    return false;
}

void DaemonClient::get(const QByteArray &target, GetDone done) {
    if (!folderTrusted()) {
        QTimer::singleShot(0, this, [done = std::move(done)] { done(std::nullopt, 0); });
        return;
    }
    new GetRequest(m_socketPath, target, m_t, std::move(done), this);
}

void DaemonClient::startEvents() {
    if (m_started) return;
    m_started = true;
    openStream();
}

void DaemonClient::openStream() {
    if (!folderTrusted()) return streamFailed();
    m_stream = new QLocalSocket(this);
    m_lines = new HttpLineStream(kMaxEventLine);
    connect(m_stream, &QLocalSocket::connected, this, [this] {
        m_stream->write(requestFor("/fm/events"));
        m_idle.start(m_t.eventsIdleMs);
    });
    connect(m_stream, &QLocalSocket::readyRead, this, &DaemonClient::streamData);
    connect(m_stream, &QLocalSocket::disconnected, this, &DaemonClient::streamFailed);
    connect(m_stream, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError e) {
        if (e != QLocalSocket::PeerClosedError) streamFailed();
    });
    m_idle.start(m_t.connectMs);
    m_stream->connectToServer(m_socketPath);
}

void DaemonClient::streamData() {
    QPointer<DaemonClient> self(this);
    const HttpState state = m_lines->feed(m_stream->readAll());
    const QList<QByteArray> lines = m_lines->takeLines();
    if (state == HttpState::Error || (m_lines->status() != 0 && m_lines->status() != 200)) return streamFailed();
    for (const QByteArray &line : lines) {
        m_idle.start(m_t.eventsIdleMs);
        onLine(line);
        if (!self) return;
    }
    if (state == HttpState::Done) streamFailed();
}

void DaemonClient::onLine(const QByteArray &line) {
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) return;
    const QJsonObject event = doc.object();
    const QString type = event.value(QStringLiteral("type")).toString();
    const bool known = type == QLatin1String("hello") || type == QLatin1String("reset") || type == QLatin1String("changed");
    if (!known) return;  // ping and anything newer
    m_failures = 0;
    if (!m_up) {
        m_up = true;
        Q_EMIT streamUp(true);
    }
    if (type == QLatin1String("changed")) Q_EMIT changed(stringsOf(event.value(QStringLiteral("paths"))), stringsOf(event.value(QStringLiteral("subtrees"))));
    else Q_EMIT reset();
}

void DaemonClient::streamFailed() {
    m_idle.stop();
    if (m_stream) {
        m_stream->disconnect(this);
        m_stream->abort();
        m_stream->deleteLater();
        m_stream = nullptr;
    }
    delete m_lines;
    m_lines = nullptr;
    const int delay = m_t.backoffMs.isEmpty() ? 1000 : m_t.backoffMs.at(qMin<qsizetype>(m_failures, m_t.backoffMs.size() - 1));
    ++m_failures;
    m_retry.start(delay);
    if (m_up) {
        m_up = false;
        Q_EMIT streamUp(false);
    }
}
