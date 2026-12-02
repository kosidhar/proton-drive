#include "fakedaemon.h"

#include <QDir>
#include <QFile>
#include <QLocalSocket>

FakeDaemon::FakeDaemon(QObject *parent) : QObject(parent) {
    m_clock.start();
    if (!m_dir.isValid()) return;
    QDir().mkdir(folder());
    QFile::setPermissions(folder(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    connect(&m_server, &QLocalServer::newConnection, this, &FakeDaemon::onConnection);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    m_server.listen(socketPath());
}

FakeDaemon::~FakeDaemon() {
    // The connections' handlers use our members, so they go while those are still alive
    qDeleteAll(m_server.findChildren<QLocalSocket *>(QString(), Qt::FindDirectChildrenOnly));
}

QString FakeDaemon::folder() const { return m_dir.filePath(QStringLiteral("protondrive")); }
QString FakeDaemon::socketPath() const { return folder() + QStringLiteral("/control.sock"); }

void FakeDaemon::setReply(const QByteArray &target, const QByteArray &body, int status) {
    const QByteArray head = "HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
                            QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n";
    m_replies[target] = {head + body, false};
}
void FakeDaemon::setNoAnswer(const QByteArray &target) { m_replies[target] = {{}, true}; }
void FakeDaemon::setRawReply(const QByteArray &target, const QByteArray &wire) { m_replies[target] = {wire, false}; }
void FakeDaemon::hold(const QByteArray &target) { m_held[target]; }  // added, keeping any requests already waiting

void FakeDaemon::release(const QByteArray &target) {
    const QList<QPointer<QLocalSocket>> waiting = m_held.take(target);
    for (const QPointer<QLocalSocket> &s : waiting)
        if (s) answer(s, target);
}

void FakeDaemon::onConnection() {
    while (QLocalSocket *s = m_server.nextPendingConnection()) {
        ++m_connections;
        connect(s, &QLocalSocket::readyRead, this, [this, s] { onData(s); });
        connect(s, &QLocalSocket::disconnected, this, [this, s] {
            m_buffers.remove(s);
            s->deleteLater();
        });
    }
}

void FakeDaemon::onData(QLocalSocket *s) {
    QByteArray &buf = m_buffers[s];
    buf += s->readAll();
    const qsizetype end = buf.indexOf("\r\n\r\n");
    if (end < 0) return;
    const QByteArray request = buf.left(end + 4);
    buf.clear();
    m_requests << request;
    const QList<QByteArray> parts = request.left(request.indexOf("\r\n")).split(' ');
    const QByteArray target = parts.value(1);
    if (target == "/fm/events" && !m_replies.contains(target)) {
        m_streamTimes << m_clock.elapsed();
        s->write("HTTP/1.1 200 OK\r\nContent-Type: application/x-ndjson\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n");
        m_streams << QPointer<QLocalSocket>(s);
        return;
    }
    if (target == "/fm/events") m_streamTimes << m_clock.elapsed();
    const auto held = m_held.find(target);
    if (held != m_held.end()) {
        held->append(QPointer<QLocalSocket>(s));
        return;
    }
    answer(s, target);
}

void FakeDaemon::answer(QLocalSocket *s, const QByteArray &target) {
    const Reply r = m_replies.value(target, Reply{"HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}", false});
    if (r.silent) return;
    s->write(r.wire);
    s->disconnectFromServer();
}

void FakeDaemon::pushEvent(const QByteArray &line) {
    const QByteArray data = line + '\n';
    const QByteArray chunk = QByteArray::number(data.size(), 16) + "\r\n" + data + "\r\n";
    for (const QPointer<QLocalSocket> &s : std::as_const(m_streams))
        if (s) s->write(chunk);
}

void FakeDaemon::dropStreams() {
    const auto streams = m_streams;
    m_streams.clear();
    for (const QPointer<QLocalSocket> &s : streams)
        if (s) s->disconnectFromServer();
}

int FakeDaemon::openStreams() const {
    int n = 0;
    for (const QPointer<QLocalSocket> &s : m_streams)
        if (s && s->state() == QLocalSocket::ConnectedState) ++n;
    return n;
}
