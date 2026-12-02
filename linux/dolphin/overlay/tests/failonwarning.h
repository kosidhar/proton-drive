// Any warning or critical message fails the test. Qt 6.3+ does this itself (QTest::failOnWarning). Qt 5 (#617) has no
// such thing, so there the messages are collected from failOnAnyWarning() (init) and checked in checkNoWarnings()
// (cleanup). A test that expects a warning says so with ignoreWarning(), which works on both.
#pragma once

#include <QRegularExpression>
#include <QStringList>
#include <QTest>
#include <QtGlobal>

#if QT_VERSION >= QT_VERSION_CHECK(6, 3, 0)
inline void failOnAnyWarning() { QTest::failOnWarning(QRegularExpression(QStringLiteral(".*"))); }
inline void checkNoWarnings() {}
inline void ignoreWarning(const QRegularExpression &pattern) { QTest::ignoreMessage(QtWarningMsg, pattern); }
#else
#include <QList>
#include <utility>

namespace failonwarning {
inline QStringList &seen() {
    static QStringList messages;
    return messages;
}
inline QList<QRegularExpression> &expected() { // each one excuses one message, as QTest::ignoreMessage does
    static QList<QRegularExpression> patterns;
    return patterns;
}
inline QtMessageHandler &previous() {
    static QtMessageHandler handler = nullptr;
    return handler;
}
inline void handler(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    if (type == QtWarningMsg || type == QtCriticalMsg) {
        bool excused = false;
        for (int i = 0; i < expected().size() && !excused; ++i) {
            if (type == QtWarningMsg && expected().at(i).match(message).hasMatch()) {
                expected().removeAt(i);
                excused = true;
            }
        }
        if (!excused) seen().append(message);
    }
    if (previous()) previous()(type, context, message);
}
} // namespace failonwarning

inline void failOnAnyWarning() {
    failonwarning::seen().clear();
    failonwarning::expected().clear();
    failonwarning::previous() = qInstallMessageHandler(failonwarning::handler);
}
inline void checkNoWarnings() {
    qInstallMessageHandler(failonwarning::previous());
    const QStringList seen = std::exchange(failonwarning::seen(), {});
    QVERIFY2(seen.isEmpty(), qPrintable(QStringLiteral("unexpected warnings: ") + seen.join(QStringLiteral(" | "))));
}
inline void ignoreWarning(const QRegularExpression &pattern) {
    failonwarning::expected().append(pattern);
    QTest::ignoreMessage(QtWarningMsg, pattern);
}
#endif
