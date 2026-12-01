// What Dolphin shows over each item: the folder states cache, the items it asked about, and the daemon's live updates.
#pragma once

#include "daemonclient.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonDocument>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <deque>
#include <optional>

class OverlayModel : public QObject {
    Q_OBJECT
public:
    static constexpr int kCacheFolders = 256;   // folders whose states are kept, least recently used first out
    static constexpr int kTrackLimit = 20000;   // items kept current; asks past it are answered but not followed
    static constexpr int kMaxRequests = 8;      // states requests out at once (each is a socket in Dolphin's process)

    OverlayModel(DaemonClient *client, Timings timings, QObject *parent = nullptr);

    // The emblems of the item at an absolute local path, from memory only. When they aren't known yet it answers with
    // what it has (nothing, or a stale emblem), asks the daemon, and emits overlaysChanged once they change.
    QStringList overlaysFor(const QString &localPath);

Q_SIGNALS:
    void overlaysChanged(const QString &localPath, const QStringList &overlays);

private:
    struct Folder {
        QHash<QString, QString> emblems;  // child name -> emblem; children without one are left out
        QElapsedTimer fetchedAt;
        bool fresh = true;  // false for an answer a change may have overtaken: shown until the next one comes
        quint64 used = 0;   // when last read, for least recently used first out
    };
    struct Pending {
        bool started = false;
        quint64 generation = 0;            // m_generation when the request went out
        bool outdated = false;             // a change covered the folder while the request was out
        QHash<QString, QString> waiting;   // items asked meanwhile that aren't tracked: name -> emblem answered
    };
    struct Emit {
        QString path;
        QStringList overlays;
    };

    bool rootVisible() const { return m_rootKnown && !m_hidden; }
    void askRoot();
    void onRoot(quint64 generation, const std::optional<QJsonDocument> &body, int status);
    void refreshTracked();
    bool track(const QString &folder, const QString &name, const QString &emblem);
    void fetch(const QString &folder);
    void startQueued();
    void onStates(const QString &folder, const std::optional<QJsonDocument> &body, int status);
    void store(const QString &folder, const QHash<QString, QString> &emblems, bool fresh);
    void apply(const QString &folder, const QHash<QString, QString> &emblems, const QHash<QString, QString> &waiting, QList<Emit> &emits);
    void onChanged(const QStringList &paths, const QStringList &subtrees);
    void onReset();

    DaemonClient *m_client;
    Timings m_t;
    quint64 m_generation = 1;  // bumped by every reset: answers to requests made before one are old

    bool m_rootKnown = false;
    bool m_hidden = false;  // a virtual drive that isn't mounted: what is at its path isn't the drive
    QString m_syncDir;
    bool m_rootAsking = false;
    QTimer m_rootRetry;

    bool m_streamUp = false;

    QHash<QString, Folder> m_cache;
    quint64 m_tick = 0;

    QHash<QString, Pending> m_pending;  // by folder: at most one request each, out or queued
    std::deque<QString> m_queue;        // pending folders not started yet, oldest first
    int m_running = 0;

    QHash<QString, QHash<QString, QString>> m_tracked;  // folder -> item name -> the emblem Dolphin was last given
    int m_trackedCount = 0;
};
