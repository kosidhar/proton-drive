#include "plugin.h"

#include <KPluginFactory>

K_PLUGIN_CLASS_WITH_JSON(ProtonDriveOverlayPlugin, "protondrive_overlay.json")

ProtonDriveOverlayPlugin::ProtonDriveOverlayPlugin(QObject *parent)
    : KOverlayIconPlugin(parent) {}

QStringList ProtonDriveOverlayPlugin::getOverlays(const QUrl &) {
    return {};
}

#include "plugin.moc"
