#include "emblems.h"

#include <QJsonObject>

QString emblemFor(const QJsonValue &state) {
    if (!state.isObject()) return {};
    const QJsonObject obj = state.toObject();
    const QString transfer = obj.value(QStringLiteral("transfer")).toString();
    if (transfer == QLatin1String("conflict") || transfer == QLatin1String("error")) return QStringLiteral("emblem-important");
    if (transfer == QLatin1String("syncing")) return QStringLiteral("emblem-synchronizing");
    const QString availability = obj.value(QStringLiteral("availability")).toString();
    if (availability == QLatin1String("pinned")) return QStringLiteral("emblem-protondrive-pinned");
    if (availability == QLatin1String("downloaded")) return QStringLiteral("emblem-protondrive-local");
    if (availability == QLatin1String("partial")) return QStringLiteral("emblem-protondrive-partial");
    if (availability == QLatin1String("online-only")) return QStringLiteral("emblem-protondrive-cloud");
    return {};
}
