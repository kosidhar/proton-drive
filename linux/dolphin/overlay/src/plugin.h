#pragma once

#include <KOverlayIconPlugin>

// Dolphin asks this for the emblems to draw over a file's icon.
class ProtonDriveOverlayPlugin : public KOverlayIconPlugin {
    Q_OBJECT
public:
    explicit ProtonDriveOverlayPlugin(QObject *parent = nullptr);
    QStringList getOverlays(const QUrl &item) override;
};
