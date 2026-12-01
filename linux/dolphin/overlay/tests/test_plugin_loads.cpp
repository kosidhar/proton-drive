// The built module must load the way Dolphin loads overlay plugins.
#include <KOverlayIconPlugin>
#include <KPluginFactory>
#include <KPluginMetaData>
#include <QTest>
#include <QUrl>

class TestPluginLoads : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void loadsAsAnOverlayPlugin() {
        const KPluginMetaData md(QStringLiteral(PLUGIN_PATH));
        QVERIFY(md.isValid());
        QCOMPARE(md.pluginId(), QStringLiteral("protondrive_overlay"));

        const auto result = KPluginFactory::instantiatePlugin<KOverlayIconPlugin>(md);
        QVERIFY2(result.plugin != nullptr, qPrintable(result.errorString));
        std::unique_ptr<KOverlayIconPlugin> plugin(result.plugin);

        QVERIFY(plugin->getOverlays(QUrl(QStringLiteral("https://example.com/x"))).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPluginLoads)
#include "test_plugin_loads.moc"
