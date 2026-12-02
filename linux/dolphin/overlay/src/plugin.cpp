#include "plugin.h"

#include "daemonclient.h"
#include "overlaymodel.h"
#include "paths.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QIcon>
#include <QProcessEnvironment>
#include <QUrl>
#include <unistd.h>

namespace {
// Themes that only ship an emblem as "<name>-symbolic" (Breeze has no emblem-synchronizing) would show nothing for the
// plain name, so such a name is swapped for the symbolic one. It needs QIcon, so it only happens in a GUI application
// (the headless tests keep the names unchanged), and each name is looked up once.
QStringList themedNames(const QStringList &names) {
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance())) return names;
    static QHash<QString, QString> cache;
    QStringList out;
    for (const QString &name : names) {
        auto it = cache.find(name);
        if (it == cache.end()) {
            const QString symbolic = name + QStringLiteral("-symbolic");
            it = cache.insert(name, !QIcon::hasThemeIcon(name) && QIcon::hasThemeIcon(symbolic) ? symbolic : name);
        }
        out << it.value();
    }
    return out;
}
} // namespace

ProtonDriveOverlayPlugin::ProtonDriveOverlayPlugin(QObject *parent)
    : KOverlayIconPlugin(parent) {
    const Timings timings;
    auto *client = new DaemonClient(controlSocketPath(QProcessEnvironment::systemEnvironment(), getuid()), getuid(), timings, this);
    m_model = new OverlayModel(client, timings, this);
    connect(m_model, &OverlayModel::overlaysChanged, this, [this](const QString &path, const QStringList &overlays) {
        Q_EMIT overlaysChanged(QUrl::fromLocalFile(path), themedNames(overlays));
    });
    client->startEvents();
}

QStringList ProtonDriveOverlayPlugin::getOverlays(const QUrl &item) {
    return item.isLocalFile() ? themedNames(m_model->overlaysFor(item.toLocalFile())) : QStringList();
}
