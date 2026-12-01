#include "plugin.h"

#include "daemonclient.h"
#include "overlaymodel.h"
#include "paths.h"

#include <QProcessEnvironment>
#include <QUrl>
#include <unistd.h>

ProtonDriveOverlayPlugin::ProtonDriveOverlayPlugin(QObject *parent)
    : KOverlayIconPlugin(parent) {
    const Timings timings;
    auto *client = new DaemonClient(controlSocketPath(QProcessEnvironment::systemEnvironment(), getuid()), getuid(), timings, this);
    m_model = new OverlayModel(client, timings, this);
    connect(m_model, &OverlayModel::overlaysChanged, this, [this](const QString &path, const QStringList &overlays) {
        Q_EMIT overlaysChanged(QUrl::fromLocalFile(path), overlays);
    });
    client->startEvents();
}

QStringList ProtonDriveOverlayPlugin::getOverlays(const QUrl &item) {
    return item.isLocalFile() ? m_model->overlaysFor(item.toLocalFile()) : QStringList();
}
