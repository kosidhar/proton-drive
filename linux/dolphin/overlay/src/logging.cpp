#include "logging.h"

// Debug messages (the only ones that name files) are off unless QT_LOGGING_RULES turns them on
Q_LOGGING_CATEGORY(overlayLog, "protondrive.overlay", QtInfoMsg)
