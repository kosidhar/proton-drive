// The built module must load the way Dolphin loads overlay plugins, never hold Dolphin up, and hand it the emblems.
// Every plugin here is made with XDG_RUNTIME_DIR set to a temporary folder first, so none aims at a real daemon.
#include "failonwarning.h"
#include "fakedaemon.h"

#include <KOverlayIconPlugin>
#include <KPluginMetaData>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QPluginLoader>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <memory>

namespace {
// As Dolphin's KFileItemModelRolesUpdater does: the library's root object, cast to the interface (a factory would be
// thrown away). Qt makes that object once per process, so all of Dolphin's views share it; each test deletes its own.
std::unique_ptr<KOverlayIconPlugin> loadPlugin(const QString &runtimeDir) {
    qputenv("XDG_RUNTIME_DIR", QFile::encodeName(runtimeDir));
    QPluginLoader loader(QStringLiteral(PLUGIN_PATH));
    QObject *instance = loader.instance();
    if (!instance) qInfo().noquote() << loader.errorString();
    auto *plugin = qobject_cast<KOverlayIconPlugin *>(instance);
    if (!plugin) delete instance;
    return std::unique_ptr<KOverlayIconPlugin>(plugin);
}

// The XDG_RUNTIME_DIR that makes the plugin talk to this fake daemon
QString runtimeDirOf(const FakeDaemon &d) { return QFileInfo(d.folder()).absolutePath(); }

int statesAsked(const FakeDaemon &d) {
    int n = 0;
    for (const QByteArray &r : d.requests())
        if (r.startsWith("GET /fm/states?")) ++n;
    return n;
}

const QByteArray kRoot = R"({"syncDir":"/home/u/ProtonDrive","mode":"plain","mounted":true})";
}  // namespace

class TestPluginLoads : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void init() { failOnAnyWarning(); }
    void cleanup() { checkNoWarnings(); }

    void loadsAsAnOverlayPlugin() {
        const KPluginMetaData md(QStringLiteral(PLUGIN_PATH));  // how Dolphin finds it in kf6/overlayicon
        QVERIFY(md.isValid());
        QCOMPARE(md.pluginId(), QStringLiteral("protondrive_overlay"));
        QTemporaryDir runtime;
        const auto plugin = loadPlugin(runtime.path());
        QVERIFY(plugin);
        QVERIFY(plugin->getOverlays(QUrl(QStringLiteral("https://example.com/x"))).isEmpty());
        QVERIFY(plugin->getOverlays(QUrl::fromLocalFile(QStringLiteral("/home/u/ProtonDrive/a.txt"))).isEmpty());
    }

    // Review Focus 1: a daemon that accepts and never answers
    void aDaemonThatNeverAnswersNeverHoldsDolphinUp() {
        FakeDaemon d;
        QVERIFY(d.isListening());
        d.setReply("/fm/root", kRoot);
        d.setNoAnswer("/fm/events");
        d.setNoAnswer("/fm/states?path=/home/u/ProtonDrive");
        const auto plugin = loadPlugin(runtimeDirOf(d));
        QVERIFY(plugin);
        const QUrl url = QUrl::fromLocalFile(QStringLiteral("/home/u/ProtonDrive/a.txt"));
        qint64 slowest = 0;
        auto ask = [&] {
            QElapsedTimer t;
            t.start();
            const bool empty = plugin->getOverlays(url).isEmpty();
            slowest = qMax(slowest, t.elapsed());
            return empty;
        };
        QVERIFY(ask());
        QTRY_COMPARE(statesAsked(d), 1);  // the root came; the folder's states never will
        QElapsedTimer sinceAsked;
        sinceAsked.start();
        QVERIFY(ask());
        QTest::qWait(500);
        QVERIFY(ask());
        QCOMPARE(statesAsked(d), 1);
        // It gives up after 2 s: the next ask sends a new request
        QTRY_VERIFY_WITH_TIMEOUT((ask(), statesAsked(d) == 2), 3000);
        QVERIFY2(sinceAsked.elapsed() >= 1800, qPrintable(QString::number(sinceAsked.elapsed())));
        QVERIFY2(slowest < 50, qPrintable(QStringLiteral("getOverlays took %1 ms").arg(slowest)));
    }

    void anAnswerReachesDolphinWithAFileUrl() {
        FakeDaemon d;
        QVERIFY(d.isListening());
        d.setReply("/fm/root", kRoot);
        d.setReply("/fm/states?path=/home/u/ProtonDrive",
                   R"({"path":"/home/u/ProtonDrive","self":null,"children":{"a b.txt":{"availability":"downloaded","transfer":null}}})");
        const auto plugin = loadPlugin(runtimeDirOf(d));
        QVERIFY(plugin);
        QSignalSpy spy(plugin.get(), &KOverlayIconPlugin::overlaysChanged);
        const QUrl url = QUrl::fromLocalFile(QStringLiteral("/home/u/ProtonDrive/a b.txt"));
        QVERIFY(plugin->getOverlays(url).isEmpty());
        QTRY_COMPARE(spy.size(), 1);
        const QUrl got = spy.first().at(0).toUrl();
        QCOMPARE(got.scheme(), QStringLiteral("file"));
        QCOMPARE(got, url);
        QCOMPARE(spy.first().at(1).toStringList(), QStringList{QStringLiteral("emblem-protondrive-local")});
        QCOMPARE(plugin->getOverlays(url), QStringList{QStringLiteral("emblem-protondrive-local")});
    }
};

QTEST_GUILESS_MAIN(TestPluginLoads)
#include "test_plugin_loads.moc"
