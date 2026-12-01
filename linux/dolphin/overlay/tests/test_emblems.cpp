// The emblem rule, from the fixture the Files and Nemo tests also run.
#include "emblems.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

class TestEmblems : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void everyCaseOfTheSharedFixture() {
        QFile file(QStringLiteral(FIXTURES_DIR "/emblem-rules.json"));
        QVERIFY2(file.open(QIODevice::ReadOnly), "the fixture can't be opened");
        QJsonParseError error;
        const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
        QCOMPARE(error.error, QJsonParseError::NoError);
        const QJsonArray cases = doc.array();
        QVERIFY(cases.size() > 20);
        for (const QJsonValue &item : cases) {
            const QJsonObject c = item.toObject();
            const QJsonValue emblem = c.value(QStringLiteral("emblem"));
            const QString expected = emblem.isNull() ? QString() : emblem.toString();
            const QString got = emblemFor(c.value(QStringLiteral("state")));
            QVERIFY2(got == expected,
                     qPrintable(QStringLiteral("state %1: expected '%2', got '%3'")
                                    .arg(QString::fromUtf8(QJsonDocument(QJsonArray{c.value(QStringLiteral("state"))}).toJson(QJsonDocument::Compact)),
                                         expected, got)));
        }
    }

    void anAbsentValueIsNoEmblem() { QCOMPARE(emblemFor(QJsonValue(QJsonValue::Undefined)), QString()); }
};

QTEST_APPLESS_MAIN(TestEmblems)
#include "test_emblems.moc"
