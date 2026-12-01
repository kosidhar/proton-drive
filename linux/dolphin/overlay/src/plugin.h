#pragma once

#include <KOverlayIconPlugin>

class OverlayModel;

// Dolphin asks this for the emblems to draw over a file's icon. It answers from memory at once, and tells Dolphin
// through overlaysChanged when an item's emblems change.
//
// Dolphin takes the library's root object (QPluginLoader::instance) and casts it to KOverlayIconPlugin, so the plugin
// is that object (Q_PLUGIN_METADATA, as KOverlayIconPlugin's documentation shows), not a KPluginFactory. Qt makes it
// once per process: all of Dolphin's views share it.
class ProtonDriveOverlayPlugin : public KOverlayIconPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.kde.overlayicon.protondrive" FILE "protondrive_overlay.json")
public:
    explicit ProtonDriveOverlayPlugin(QObject *parent = nullptr);
    QStringList getOverlays(const QUrl &item) override;

private:
    OverlayModel *m_model;
};
