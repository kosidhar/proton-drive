// A stand-in for the daemon's control socket: canned replies per target, an /fm/events stream, a log of what was asked.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QLocalServer>
#include <QObject>
#include <QPointer>
#include <QTemporaryDir>

class QLocalSocket;

class FakeDaemon : public QObject {
    Q_OBJECT
public:
    explicit FakeDaemon(QObject *parent = nullptr);
    ~FakeDaemon() override;
    bool isListening() const { return m_server.isListening(); }

    QString socketPath() const;
    QString folder() const;  // <tmp>/protondrive, 0700 unless the test changes it

    void setReply(const QByteArray &target, const QByteArray &body, int status = 200);
    void setNoAnswer(const QByteArray &target);  // accept and read the request, never reply
    void setRawReply(const QByteArray &target, const QByteArray &wire);
    void hold(const QByteArray &target);     // requests for target wait, unanswered, for release()
    void release(const QByteArray &target);  // answers them with target's reply as it is now, and stops holding it

    QList<QByteArray> requests() const { return m_requests; }  // the raw bytes of each request, in order
    int connections() const { return m_connections; }
    QList<qint64> streamConnectTimes() const { return m_streamTimes; }  // ms since the fake started, per /fm/events request

    void pushEvent(const QByteArray &line);  // one line to every open stream
    void dropStreams();                      // close every open stream
    int openStreams() const;

private:
    void onConnection();
    void onData(QLocalSocket *s);
    void answer(QLocalSocket *s, const QByteArray &target);

    QTemporaryDir m_dir;
    QLocalServer m_server;
    QElapsedTimer m_clock;
    struct Reply {
        QByteArray wire;
        bool silent = false;
    };
    QHash<QByteArray, Reply> m_replies;
    QHash<QByteArray, QList<QPointer<QLocalSocket>>> m_held;  // held targets, with the requests waiting on each
    QHash<QLocalSocket *, QByteArray> m_buffers;
    QList<QPointer<QLocalSocket>> m_streams;
    QList<QByteArray> m_requests;
    QList<qint64> m_streamTimes;
    int m_connections = 0;
};
