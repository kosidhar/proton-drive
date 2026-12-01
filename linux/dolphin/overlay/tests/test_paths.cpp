// The control socket's path and trust, the sync folder split, and the /fm/states request target.
#include "paths.h"

#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <unistd.h>

class TestPaths : public QObject {
    Q_OBJECT

    static QProcessEnvironment env(std::initializer_list<std::pair<QString, QString>> vars) {
        QProcessEnvironment e;
        for (const auto &v : vars) e.insert(v.first, v.second);
        return e;
    }

private Q_SLOTS:
    // --- controlSocketPath: the same cases as the tray's and Nemo's tests ---
    void controlSocketFollowsTheRuntimeDir() {
        QCOMPARE(controlSocketPath(env({{"XDG_RUNTIME_DIR", "/run/user/1000"}}), 1000),
                 QStringLiteral("/run/user/1000/protondrive/control.sock"));
    }
    void controlSocketFallsBackToTmp() {
        QCOMPARE(controlSocketPath(env({}), 1000), QStringLiteral("/tmp/protondrive-1000/control.sock"));
        QCOMPARE(controlSocketPath(env({{"XDG_RUNTIME_DIR", ""}}), 7), QStringLiteral("/tmp/protondrive-7/control.sock"));
    }
    void controlSocketTmpFallbackOrderAndTrailingSlash() {
        QCOMPARE(controlSocketPath(env({{"TMPDIR", "/var/tmp/me/"}}), 7), QStringLiteral("/var/tmp/me/protondrive-7/control.sock"));
        QCOMPARE(controlSocketPath(env({{"TMP", "/scratch"}}), 7), QStringLiteral("/scratch/protondrive-7/control.sock"));
        QCOMPARE(controlSocketPath(env({{"TEMP", "/t"}}), 7), QStringLiteral("/t/protondrive-7/control.sock"));
        QCOMPARE(controlSocketPath(env({{"TMPDIR", "/a"}, {"TMP", "/b"}, {"TEMP", "/c"}}), 7), QStringLiteral("/a/protondrive-7/control.sock"));
        QCOMPARE(controlSocketPath(env({{"TMP", "/b"}, {"TEMP", "/c"}}), 7), QStringLiteral("/b/protondrive-7/control.sock"));
        QCOMPARE(controlSocketPath(env({{"TMPDIR", ""}, {"TMP", "/b"}}), 7), QStringLiteral("/b/protondrive-7/control.sock"));
    }
    void controlSocketRuntimeDirTrailingSlashMakesNoDoubleSlash() {
        QCOMPARE(controlSocketPath(env({{"XDG_RUNTIME_DIR", "/run/user/1000/"}}), 1000),
                 QStringLiteral("/run/user/1000/protondrive/control.sock"));
        QCOMPARE(controlSocketPath(env({{"XDG_RUNTIME_DIR", "/"}}), 1000), QStringLiteral("/protondrive/control.sock"));
    }
    void controlSocketKeepsRootAlone() {
        QCOMPARE(controlSocketPath(env({{"TMPDIR", "/"}}), 7), QStringLiteral("/protondrive-7/control.sock"));
    }

    // --- socketFolderProblem ---
    void aPrivateFolderIsTrusted() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString f = dir.filePath(QStringLiteral("private"));
        QVERIFY(QDir().mkdir(f));
        QVERIFY(QFile::setPermissions(f, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QCOMPARE(socketFolderProblem(f, getuid()), QString());
    }
    void aFolderOthersCanEnterOrReadIsRefused_data() {
        QTest::addColumn<int>("perm");
        QTest::newRow("0750") << int(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
        QTest::newRow("0705") << int(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadOther | QFileDevice::ExeOther);
    }
    void aFolderOthersCanEnterOrReadIsRefused() {
        QFETCH(int, perm);
        QTemporaryDir dir;
        const QString f = dir.filePath(QStringLiteral("open"));
        QVERIFY(QDir().mkdir(f));
        QVERIFY(QFile::setPermissions(f, QFileDevice::Permissions(perm)));
        QVERIFY(!socketFolderProblem(f, getuid()).isEmpty());
    }
    void aFolderOfAnotherUserIsRefused() {
        QTemporaryDir dir;
        const QString f = dir.filePath(QStringLiteral("mine"));
        QVERIFY(QDir().mkdir(f));
        QVERIFY(QFile::setPermissions(f, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(!socketFolderProblem(f, getuid() + 1).isEmpty());
    }
    void aSymlinkToAPrivateFolderIsRefused() {
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("real"));
        QVERIFY(QDir().mkdir(target));
        QVERIFY(QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString link = dir.filePath(QStringLiteral("link"));
        QVERIFY(QFile::link(target, link));
        QVERIFY(!socketFolderProblem(link, getuid()).isEmpty());
    }
    void aRegularFileIsRefused() {
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("file"));
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QVERIFY(QFile::setPermissions(file, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(!socketFolderProblem(file, getuid()).isEmpty());
    }
    void aMissingPathIsRefused() {
        QTemporaryDir dir;
        QVERIFY(!socketFolderProblem(dir.filePath(QStringLiteral("nope")), getuid()).isEmpty());
    }

    // --- splitInDrive ---
    void splitsAFileInASubfolder() {
        const auto r = splitInDrive(QStringLiteral("/home/u/ProtonDrive"), QStringLiteral("/home/u/ProtonDrive/a/b.txt"));
        QVERIFY(r.has_value());
        QCOMPARE(r->parent, QStringLiteral("/home/u/ProtonDrive/a"));
        QCOMPARE(r->name, QStringLiteral("b.txt"));
    }
    void splitsAFileAtTheRoot() {
        const auto r = splitInDrive(QStringLiteral("/home/u/ProtonDrive"), QStringLiteral("/home/u/ProtonDrive/b.txt"));
        QVERIFY(r.has_value());
        QCOMPARE(r->parent, QStringLiteral("/home/u/ProtonDrive"));
        QCOMPARE(r->name, QStringLiteral("b.txt"));
    }
    void aTrailingSlashOnTheRootIsHandled() {
        const auto r = splitInDrive(QStringLiteral("/home/u/ProtonDrive/"), QStringLiteral("/home/u/ProtonDrive/a/b.txt"));
        QVERIFY(r.has_value());
        QCOMPARE(r->parent, QStringLiteral("/home/u/ProtonDrive/a"));
        QCOMPARE(r->name, QStringLiteral("b.txt"));
    }
    void outsideTheDriveIsNothing() {
        const QString root = QStringLiteral("/home/u/ProtonDrive");
        QVERIFY(!splitInDrive(root, root).has_value());
        QVERIFY(!splitInDrive(root + QLatin1Char('/'), root).has_value());
        QVERIFY(!splitInDrive(root, QStringLiteral("/home/u/ProtonDrive2/x")).has_value());
        QVERIFY(!splitInDrive(root, QStringLiteral("/home/u")).has_value());
        QVERIFY(!splitInDrive(root, QStringLiteral("ProtonDrive/a.txt")).has_value());
        QVERIFY(!splitInDrive(root, QString()).has_value());
        QVERIFY(!splitInDrive(QString(), QStringLiteral("/a/b")).has_value());
    }
    void dotDotIsNormalisedLexically() {
        const QString root = QStringLiteral("/home/u/ProtonDrive");
        QVERIFY(!splitInDrive(root, QStringLiteral("/home/u/ProtonDrive/../x")).has_value());
        const auto r = splitInDrive(root, QStringLiteral("/home/u/ProtonDrive/a/../b/./c.txt"));
        QVERIFY(r.has_value());
        QCOMPARE(r->parent, QStringLiteral("/home/u/ProtonDrive/b"));
        QCOMPARE(r->name, QStringLiteral("c.txt"));
    }

    // --- statesQuery ---
    void theStatesQueryEncodesEverythingButSlashAndUnreserved() {
        const QString folder = QString::fromUtf8("/home/u/P/a b%#?&+\xc3\xa9");
        const QByteArray q = statesQuery(folder);
        QCOMPARE(q, QByteArray("/fm/states?path=/home/u/P/a%20b%25%23%3F%26%2B%C3%A9"));
        QCOMPARE(QUrl::fromPercentEncoding(q.mid(QByteArray("/fm/states?path=").size())), folder);
    }
    void unreservedCharactersStayAsTheyAre() {
        QCOMPARE(statesQuery(QStringLiteral("/a-b_c.d~e/1")), QByteArray("/fm/states?path=/a-b_c.d~e/1"));
    }
};

QTEST_APPLESS_MAIN(TestPaths)
#include "test_paths.moc"
