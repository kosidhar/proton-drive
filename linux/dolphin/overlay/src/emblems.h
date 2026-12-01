#pragma once
#include <QJsonValue>
#include <QString>

// The emblem of an item's state from /fm/states, as the Files and Nemo extensions' emblem_for gives it
// (shared fixture: linux/emblem-rules.json). An empty string means no emblem.
QString emblemFor(const QJsonValue &state);
