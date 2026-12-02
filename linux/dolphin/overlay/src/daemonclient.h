// The daemon client: one-shot GET requests and the persistent /fm/events stream over the control socket, never blocking.
#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>
#include <optional>

class QLocalSocket;
class HttpLineStream;

struct Timings {
    int connectMs = 500;
    int readMs = 2000;
    int eventsIdleMs = 75000;  // two missed pings: the daemon is gone
    int rootRetryMs = 5000;    // used by the plugin, kept here with the other timings
    int staleMs = 10000;       // used by the plugin, kept here with the other timings
    QList<int> backoffMs = {1000, 2000, 4000, 8000, 16000, 30000};
};

class DaemonClient : public QObject {
    Q_OBJECT
public:
    using GetDone = std::function<void(std::optional<QJsonDocument> body, int status)>;

    DaemonClient(QString socketPath, uint uid, Timings timings, QObject *parent = nullptr);
    ~DaemonClient() override;

    // GET target on its own connection. done gets nullopt on any failure (untrusted socket folder, no daemon, connect or
    // read timeout, bad reply, invalid JSON), with the HTTP status when one arrived (else 0). It runs exactly once, never
    // inside get() itself, unless the client is destroyed first (then never).
    void get(const QByteArray &target, GetDone done);

    // Follows /fm/events for good, reconnecting with backoff. Calling it again does nothing.
    void startEvents();

Q_SIGNALS:
    void changed(QStringList paths, QStringList subtrees);
    void reset();  // everything may have changed: a hello (new connection) or a reset event
    void streamUp(bool up);

private:
    bool folderTrusted();  // false (and warns once until trusted again) for an untrusted folder; quiet if it is missing
    void openStream();
    void streamData();
    void streamFailed();
    void onLine(const QByteArray &line);

    QString m_socketPath;
    uint m_uid;
    Timings m_t;
    bool m_warned = false;
    bool m_started = false;
    QLocalSocket *m_stream = nullptr;
    HttpLineStream *m_lines = nullptr;
    QTimer m_idle;
    QTimer m_retry;
    int m_failures = 0;
    bool m_up = false;
};
