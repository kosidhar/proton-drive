#include "overlaymodel.h"

#include "emblems.h"
#include "logging.h"
#include "paths.h"

#include <QDir>
#include <QJsonObject>
#include <QPointer>
#include <QSet>

namespace {

// Whether path is top or inside it
bool within(const QString &path, const QString &top) {
    if (path == top) return true;
    return top.endsWith(QLatin1Char('/')) ? path.startsWith(top) : path.startsWith(top + QLatin1Char('/'));
}

QString parentOf(const QString &cleanPath) {
    const qsizetype slash = cleanPath.lastIndexOf(QLatin1Char('/'));
    return slash <= 0 ? QStringLiteral("/") : cleanPath.left(slash);
}

QString pathOf(const QString &folder, const QString &name) {
    return folder.endsWith(QLatin1Char('/')) ? folder + name : folder + QLatin1Char('/') + name;
}

QStringList listOf(const QString &emblem) { return emblem.isEmpty() ? QStringList() : QStringList{emblem}; }

template <typename Hash>
void addWithin(QSet<QString> &out, const Hash &hash, const QString &top) {
    for (auto it = hash.keyBegin(); it != hash.keyEnd(); ++it)
        if (within(*it, top)) out.insert(*it);
}

}  // namespace

OverlayModel::OverlayModel(DaemonClient *client, Timings timings, QObject *parent)
    : QObject(parent), m_client(client), m_t(std::move(timings)) {
    m_rootRetry.setSingleShot(true);
    connect(&m_rootRetry, &QTimer::timeout, this, [this] {
        if (!rootVisible() && !m_tracked.isEmpty()) askRoot();
    });
    connect(m_client, &DaemonClient::changed, this, &OverlayModel::onChanged);
    connect(m_client, &DaemonClient::reset, this, &OverlayModel::onReset);
    connect(m_client, &DaemonClient::streamUp, this, [this](bool up) { m_streamUp = up; });
}

QStringList OverlayModel::overlaysFor(const QString &localPath) {
    if (!m_rootKnown) {
        // Followed from now, so that it gets its emblem once the root is known
        if (const auto split = splitInDrive(QStringLiteral("/"), localPath)) track(split->parent, split->name, QString());
        askRoot();
        return {};
    }
    const auto split = splitInDrive(m_syncDir, localPath);
    if (!split) return {};
    const QString &folder = split->parent;
    const QString &name = split->name;
    if (m_hidden) {
        track(folder, name, QString());
        askRoot();  // mounting sends no event: the root is checked again
        return {};
    }
    QString emblem;
    bool fresh = false;
    const auto entry = m_cache.find(folder);
    if (entry != m_cache.end()) {
        entry->used = ++m_tick;
        emblem = entry->emblems.value(name);
        fresh = entry->fresh && (m_streamUp || !entry->fetchedAt.hasExpired(m_t.staleMs));
    }
    const bool tracked = track(folder, name, emblem);
    if (!fresh) {
        fetch(folder);
        if (!tracked) {
            const auto pending = m_pending.find(folder);
            if (pending != m_pending.end()) pending->waiting.insert(name, emblem);
        }
    }
    return listOf(emblem);
}

// --- the root ---

void OverlayModel::askRoot() {
    if (m_rootAsking || m_rootRetry.isActive()) return;
    m_rootAsking = true;
    m_client->get("/fm/root", [self = QPointer<OverlayModel>(this), generation = m_generation](std::optional<QJsonDocument> body, int status) {
        if (self) self->onRoot(generation, body, status);
    });
}

void OverlayModel::onRoot(quint64 generation, const std::optional<QJsonDocument> &body, int status) {
    m_rootAsking = false;
    if (generation != m_generation) {  // a reset came meanwhile: this answer may be older than it
        if (!m_tracked.isEmpty()) askRoot();
        return;
    }
    const QJsonObject root = body && status == 200 ? body->object() : QJsonObject();
    const QString syncDir = root.value(QStringLiteral("syncDir")).toString();
    if (!QDir::isAbsolutePath(syncDir)) {
        qCDebug(overlayLog) << "No sync folder from the daemon (status" << status << "); asking again later";
        m_rootRetry.start(m_t.rootRetryMs);
        return;
    }
    const QString clean = QDir::cleanPath(syncDir);
    const bool hidden = root.value(QStringLiteral("mode")).toString() == QLatin1String("virtual") &&
                        !root.value(QStringLiteral("mounted")).toBool();
    if (hidden) m_rootRetry.start(m_t.rootRetryMs);
    if (m_rootKnown && clean == m_syncDir && hidden == m_hidden) return;
    qCDebug(overlayLog) << "The drive is at" << clean << (hidden ? "(not mounted)" : "");
    m_rootKnown = true;
    m_syncDir = clean;
    m_hidden = hidden;
    m_cache.clear();
    refreshTracked();
}

// Brings the items Dolphin asked about in line with a new root: those outside it lose their emblem and stop being
// followed, those inside it are fetched again (or lose their emblem while the drive isn't mounted)
void OverlayModel::refreshTracked() {
    QList<Emit> emits;
    QStringList toFetch;
    for (auto folder = m_tracked.begin(); folder != m_tracked.end();) {
        const bool inDrive = within(folder.key(), m_syncDir);
        if (!inDrive || m_hidden) {
            for (auto item = folder->begin(); item != folder->end(); ++item) {
                if (item->isEmpty()) continue;
                emits << Emit{pathOf(folder.key(), item.key()), {}};
                item->clear();
            }
        }
        if (!inDrive) {
            m_trackedCount -= folder->size();
            folder = m_tracked.erase(folder);
            continue;
        }
        if (!m_hidden) toFetch << folder.key();
        ++folder;
    }
    for (const QString &folder : std::as_const(toFetch)) fetch(folder);
    for (const Emit &e : std::as_const(emits)) Q_EMIT overlaysChanged(e.path, e.overlays);
}

// --- items ---

// Follows the item (up to kTrackLimit) and records what Dolphin was given for it. False when it isn't followed.
bool OverlayModel::track(const QString &folder, const QString &name, const QString &emblem) {
    const auto items = m_tracked.find(folder);
    if (items != m_tracked.end()) {
        const auto item = items->find(name);
        if (item != items->end()) {
            *item = emblem;
            return true;
        }
    }
    if (m_trackedCount >= kTrackLimit) return false;
    m_tracked[folder].insert(name, emblem);
    ++m_trackedCount;
    return true;
}

// --- folder states ---

void OverlayModel::fetch(const QString &folder) {
    if (!rootVisible() || !within(folder, m_syncDir) || m_pending.contains(folder)) return;
    m_pending.insert(folder, Pending{});
    m_queue.push_back(folder);
    startQueued();
}

void OverlayModel::startQueued() {
    while (m_running < kMaxRequests && !m_queue.empty()) {
        const QString folder = m_queue.front();
        m_queue.pop_front();
        Pending &pending = m_pending[folder];
        pending.started = true;
        pending.generation = m_generation;
        ++m_running;
        m_client->get(statesQuery(folder), [self = QPointer<OverlayModel>(this), folder](std::optional<QJsonDocument> body, int status) {
            if (self) self->onStates(folder, body, status);
        });
    }
}

void OverlayModel::onStates(const QString &folder, const std::optional<QJsonDocument> &body, int status) {
    --m_running;
    const Pending pending = m_pending.take(folder);
    QList<Emit> emits;
    if (pending.generation != m_generation) {
        // A reset came while it was out: the answer may be older than it, so the folder is fetched again
        if (m_tracked.contains(folder)) fetch(folder);
    } else if (!body || status != 200 || !body->isObject()) {
        // The daemon couldn't say: no emblem rather than an old one
        qCDebug(overlayLog) << "No states for" << folder << "(status" << status << ")";
        m_cache.remove(folder);
        apply(folder, {}, pending.waiting, emits);
    } else {
        QHash<QString, QString> emblems;
        const QJsonObject children = body->object().value(QStringLiteral("children")).toObject();
        for (auto it = children.begin(); it != children.end(); ++it) {
            const QString emblem = emblemFor(it.value());
            if (!emblem.isEmpty()) emblems.insert(it.key(), emblem);
        }
        // An answer a change may have overtaken is shown, but not kept as fresh: the folder is fetched again
        store(folder, emblems, !pending.outdated);
        if (pending.outdated) fetch(folder);
        apply(folder, emblems, pending.waiting, emits);
    }
    startQueued();
    // Last, with everything in place: Dolphin asks for the item's overlays again from inside the signal
    for (const Emit &e : std::as_const(emits)) Q_EMIT overlaysChanged(e.path, e.overlays);
}

void OverlayModel::store(const QString &folder, const QHash<QString, QString> &emblems, bool fresh) {
    Folder &entry = m_cache[folder];
    entry.emblems = emblems;
    entry.fetchedAt.start();
    entry.fresh = fresh;
    entry.used = ++m_tick;
    if (m_cache.size() <= kCacheFolders) return;
    auto oldest = m_cache.begin();
    for (auto it = m_cache.begin(); it != m_cache.end(); ++it)
        if (it->used < oldest->used) oldest = it;
    m_cache.erase(oldest);
}

// The emits for the folder's items whose emblem isn't what Dolphin was last given: the followed ones, and those that
// waited for this answer without being followed
void OverlayModel::apply(const QString &folder, const QHash<QString, QString> &emblems, const QHash<QString, QString> &waiting, QList<Emit> &emits) {
    const auto items = m_tracked.find(folder);
    if (items != m_tracked.end()) {
        for (auto item = items->begin(); item != items->end(); ++item) {
            const QString emblem = emblems.value(item.key());
            if (emblem == *item) continue;
            *item = emblem;
            emits << Emit{pathOf(folder, item.key()), listOf(emblem)};
        }
    }
    for (auto item = waiting.cbegin(); item != waiting.cend(); ++item) {
        if (items != m_tracked.end() && items->contains(item.key())) continue;  // emitted above
        const QString emblem = emblems.value(item.key());
        if (emblem != *item) emits << Emit{pathOf(folder, item.key()), listOf(emblem)};
    }
}

// --- live updates ---

void OverlayModel::onChanged(const QStringList &paths, const QStringList &subtrees) {
    QSet<QString> folders;  // whose states may be different now
    for (const QString &path : paths) {
        if (!QDir::isAbsolutePath(path)) continue;
        const QString clean = QDir::cleanPath(path);
        folders << clean << parentOf(clean);
    }
    for (const QString &top : subtrees) {
        if (!QDir::isAbsolutePath(top)) continue;
        const QString clean = QDir::cleanPath(top);
        folders << parentOf(clean);
        addWithin(folders, m_cache, clean);
        addWithin(folders, m_tracked, clean);
        addWithin(folders, m_pending, clean);
    }
    for (const QString &folder : std::as_const(folders)) {
        m_cache.remove(folder);
        const auto pending = m_pending.find(folder);
        if (pending != m_pending.end() && pending->started) pending->outdated = true;  // fetched again when it answers
    }
    for (const QString &folder : std::as_const(folders))
        if (m_tracked.contains(folder)) fetch(folder);
}

void OverlayModel::onReset() {
    ++m_generation;
    m_rootKnown = false;
    m_hidden = false;
    m_syncDir.clear();
    m_rootRetry.stop();
    m_cache.clear();
    for (const QString &folder : m_queue) m_pending.remove(folder);
    m_queue.clear();
    if (!m_tracked.isEmpty()) askRoot();  // then the items are fetched again
}
