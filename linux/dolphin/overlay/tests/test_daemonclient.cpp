// The daemon client against a fake daemon: GET requests and the event stream with its reconnects.
#include "failonwarning.h"
#include "daemonclient.h"
#include "fakedaemon.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonObject>
#include <QLocalServer>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
Timings quick() {
    Timings t;
    t.connectMs = 200;
    t.readMs = 200;
    t.eventsIdleMs = 300;
    t.backoffMs = {50, 200, 600};
    return t;
}

struct Got {
    bool called = false;
    std::optional<QJsonDocument> body;
    int status = -1;
};

void getAndWait(DaemonClient &c, const QByteArray &target, Got &g) {
    c.get(target, [&g](std::optional<QJsonDocument> b, int s) {
        g.called = true;
        g.body = std::move(b);
        g.status = s;
    });
    QTRY_VERIFY2_WITH_TIMEOUT(g.called, "no callback", 3000);
}
}  // namespace

class TestDaemonClient : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void init() { failOnAnyWarning(); }
    void cleanup() { checkNoWarnings(); }

    void getReturnsTheJsonBodyAndSendsTheExactRequest() {
        FakeDaemon d;
        QVERIFY(d.isListening());
        d.setReply("/fm/states?path=/home/u", R"({"a":1})");
        DaemonClient c(d.socketPath(), getuid(), quick());
        Got g;
        getAndWait(c, "/fm/states?path=/home/u", g);
        QVERIFY(g.body.has_value());
        QCOMPARE(g.body->object().value("a").toInt(), 1);
        QCOMPARE(g.status, 200);
        QCOMPARE(d.requests().size(), 1);
        QCOMPARE(d.requests().first(), QByteArray("GET /fm/states?path=/home/u HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"));
    }
    void getWithoutADaemonFolderFailsQuietly() {
        QTemporaryDir dir;
        DaemonClient c(dir.filePath("protondrive/control.sock"), getuid(), quick());
        Got g;
        getAndWait(c, "/x", g);
        QVERIFY(!g.body.has_value());
    }
    void getWithoutASocketFails() {
        QTemporaryDir dir;
        const QString f = dir.filePath("protondrive");
        QVERIFY(QDir().mkdir(f));
        QFile::setPermissions(f, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        DaemonClient c(f + "/control.sock", getuid(), quick());
        Got g;
        c.get("/x", [&g](std::optional<QJsonDocument> b, int s) {
            g.called = true;
            g.body = std::move(b);
            g.status = s;
        });
        QVERIFY2(!g.called, "called back inside get()");
        QTRY_VERIFY_WITH_TIMEOUT(g.called, 3000);
        QVERIFY(!g.body.has_value());
    }
    void aStaleSocketFileFailsAfterGetReturns() {
        QTemporaryDir dir;
        const QString f = dir.filePath("protondrive");
        QVERIFY(QDir().mkdir(f));
        QFile::setPermissions(f, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        const QByteArray path = QFile::encodeName(f + "/control.sock");
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);  // bound and never listened on, then closed: the file stays, nobody answers
        QVERIFY(fd >= 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, path.constData(), sizeof(addr.sun_path) - 1);
        QCOMPARE(::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)), 0);
        ::close(fd);
        QVERIFY(QFile::exists(f + "/control.sock"));
        DaemonClient c(f + "/control.sock", getuid(), quick());
        Got g;
        c.get("/x", [&g](std::optional<QJsonDocument> b, int s) {
            g.called = true;
            g.body = std::move(b);
            g.status = s;
        });
        QVERIFY2(!g.called, "called back inside get()");
        QTRY_VERIFY_WITH_TIMEOUT(g.called, 3000);
        QVERIFY(!g.body.has_value());
    }
    void getNeverCallsBackInsideGet() {
        QTemporaryDir dir;
        DaemonClient c(dir.filePath("protondrive/control.sock"), getuid(), quick());
        bool called = false;
        c.get("/x", [&](std::optional<QJsonDocument>, int) { called = true; });
        QVERIFY(!called);
        QTRY_VERIFY(called);
    }
    void aSilentDaemonTimesOutAfterReadMsAndGetReturnsAtOnce() {
        FakeDaemon d;
        d.setNoAnswer("/slow");
        Timings tm = quick();
        tm.readMs = 400;  // not the connect time, so it is the read timer that fires
        DaemonClient c(d.socketPath(), getuid(), tm);
        Got g;
        QElapsedTimer t;
        t.start();
        c.get("/slow", [&g](std::optional<QJsonDocument> b, int s) {
            g.called = true;
            g.body = std::move(b);
            g.status = s;
        });
        QVERIFY(t.elapsed() < 100);
        QVERIFY(!g.called);
        QTRY_VERIFY_WITH_TIMEOUT(g.called, 3000);
        QVERIFY(!g.body.has_value());
        QVERIFY2(t.elapsed() >= 390, qPrintable(QString::number(t.elapsed())));
    }
    void anUntrustedFolderMakesNoConnectionAndWarnsOnce() {
        FakeDaemon d;
        QVERIFY(QFile::setPermissions(d.folder(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                                      QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::ExeOther));
        d.setReply("/x", "{}");
        DaemonClient c(d.socketPath(), getuid(), quick());
        ignoreWarning(QRegularExpression(QStringLiteral("isn't private to you")));  // exactly one
        Got g;
        getAndWait(c, "/x", g);
        QVERIFY(!g.body.has_value());
        Got g2;
        getAndWait(c, "/x", g2);  // the second time says nothing (an unexpected warning would fail the test)
        QVERIFY(!g2.body.has_value());
        QCOMPARE(d.connections(), 0);
        QVERIFY(d.requests().isEmpty());
    }
    void invalidJsonGivesNullopt() {
        FakeDaemon d;
        d.setReply("/bad", "not json");
        DaemonClient c(d.socketPath(), getuid(), quick());
        Got g;
        getAndWait(c, "/bad", g);
        QVERIFY(!g.body.has_value());
        QCOMPARE(g.status, 200);
    }
    void aNon2xxJsonReplyKeepsItsStatus() {
        FakeDaemon d;
        d.setReply("/e", R"({"error":"x"})", 503);
        DaemonClient c(d.socketPath(), getuid(), quick());
        Got g;
        getAndWait(c, "/e", g);
        QVERIFY(g.body.has_value());
        QCOMPARE(g.status, 503);
    }
    void aTruncatedReplyGivesNullopt() {
        FakeDaemon d;
        d.setRawReply("/t", "HTTP/1.1 200 OK\r\nContent-Length: 50\r\nConnection: close\r\n\r\n{\"a\"");
        DaemonClient c(d.socketPath(), getuid(), quick());
        Got g;
        getAndWait(c, "/t", g);
        QVERIFY(!g.body.has_value());
    }

    // --- events ---
    void helloMakesTheStreamUpAndResets() {
        FakeDaemon d;
        DaemonClient c(d.socketPath(), getuid(), quick());
        QSignalSpy up(&c, &DaemonClient::streamUp);
        QSignalSpy rs(&c, &DaemonClient::reset);
        c.startEvents();
        QTRY_COMPARE(d.openStreams(), 1);
        QCOMPARE(d.requests().first(), QByteArray("GET /fm/events HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"));
        d.pushEvent(R"({"type":"hello","syncDir":"/home/u/Drive"})");
        QTRY_COMPARE(up.size(), 1);
        QCOMPARE(up.first().first().toBool(), true);
        QCOMPARE(rs.size(), 1);
    }
    void changedPingResetAndJunk() {
        FakeDaemon d;
        DaemonClient c(d.socketPath(), getuid(), quick());
        QSignalSpy ch(&c, &DaemonClient::changed);
        QSignalSpy rs(&c, &DaemonClient::reset);
        QSignalSpy up(&c, &DaemonClient::streamUp);
        c.startEvents();
        QTRY_COMPARE(d.openStreams(), 1);
        d.pushEvent(R"({"type":"hello"})");
        QTRY_COMPARE(rs.size(), 1);
        d.pushEvent("this is not json");
        d.pushEvent("[1,2]");
        d.pushEvent(R"({"type":"ping"})");
        d.pushEvent(R"({"type":"changed","paths":["/home/u/Drive/a"],"subtrees":["/home/u/Drive/dir","/x"]})");
        QTRY_COMPARE(ch.size(), 1);
        QCOMPARE(ch.first().at(0).toStringList(), QStringList{"/home/u/Drive/a"});
        QCOMPARE(ch.first().at(1).toStringList(), (QStringList{"/home/u/Drive/dir", "/x"}));
        QCOMPARE(rs.size(), 1);  // ping and junk emitted nothing
        d.pushEvent(R"({"type":"reset"})");
        QTRY_COMPARE(rs.size(), 2);
        QCOMPARE(up.size(), 1);
    }
    void silenceMakesTheStreamDownThenItReconnects() {
        FakeDaemon d;
        DaemonClient c(d.socketPath(), getuid(), quick());
        QSignalSpy up(&c, &DaemonClient::streamUp);
        c.startEvents();
        QTRY_COMPARE(d.openStreams(), 1);
        d.pushEvent(R"({"type":"hello"})");
        QTRY_COMPARE(up.size(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(up.size(), 2, 2000);
        QCOMPARE(up.at(1).first().toBool(), false);
        QTRY_COMPARE_WITH_TIMEOUT(d.streamConnectTimes().size(), 2, 2000);
    }
    void aPingKeepsTheStreamAlive() {
        FakeDaemon d;
        DaemonClient c(d.socketPath(), getuid(), quick());
        QSignalSpy up(&c, &DaemonClient::streamUp);
        c.startEvents();
        QTRY_COMPARE(d.openStreams(), 1);
        d.pushEvent(R"({"type":"hello"})");
        QTRY_COMPARE(up.size(), 1);
        for (int i = 0; i < 6; ++i) {  // 6 x 100 ms is well over the 300 ms idle limit
            QTest::qWait(100);
            d.pushEvent(R"({"type":"ping"})");
        }
        QCOMPARE(up.size(), 1);
    }
    void reconnectsFollowTheBackoffAndHelloRestartsIt() {
        FakeDaemon d;
        DaemonClient c(d.socketPath(), getuid(), quick());  // backoff 50, 200, 600, 600 ...
        c.startEvents();
        QTRY_COMPARE(d.streamConnectTimes().size(), 1);
        const int expected[] = {50, 200, 600, 600};
        for (int i = 0; i < 4; ++i) {
            QTRY_COMPARE(d.openStreams(), 1);
            d.dropStreams();
            QTRY_COMPARE_WITH_TIMEOUT(d.streamConnectTimes().size(), i + 2, 3000);
            const auto times = d.streamConnectTimes();
            const qint64 gap = times.at(i + 1) - times.at(i);
            QVERIFY2(gap >= expected[i] * 9 / 10 && gap < expected[i] + 120, qPrintable(QStringLiteral("gap %1 for %2").arg(gap).arg(expected[i])));
        }
        QTRY_COMPARE(d.openStreams(), 1);
        d.pushEvent(R"({"type":"hello"})");
        QTest::qWait(30);  // let it arrive
        d.dropStreams();
        QTRY_COMPARE_WITH_TIMEOUT(d.streamConnectTimes().size(), 6, 2000);
        const auto times = d.streamConnectTimes();
        const qint64 gap = times.at(5) - times.at(4);
        QVERIFY2(gap >= 44 && gap < 170, qPrintable(QStringLiteral("gap after hello %1").arg(gap)));  // the first delay again (50), not 200 or 600
    }
    void aStreamRefusedWithAnErrorStatusBacksOffAndRetries() {
        FakeDaemon d;
        d.setReply("/fm/events", R"({"error":"no"})", 503);
        DaemonClient c(d.socketPath(), getuid(), quick());
        QSignalSpy up(&c, &DaemonClient::streamUp);
        c.startEvents();
        QTRY_COMPARE_WITH_TIMEOUT(d.streamConnectTimes().size(), 3, 3000);
        const auto t = d.streamConnectTimes();
        QVERIFY2(t.at(1) - t.at(0) >= 44 && t.at(2) - t.at(1) >= 175, "no backoff between the retries");
        QCOMPARE(up.size(), 0);
    }
    void aStreamThatEndsCleanlyBacksOffAndReconnects() {
        FakeDaemon d;
        d.setRawReply("/fm/events", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n");
        DaemonClient c(d.socketPath(), getuid(), quick());
        c.startEvents();
        QTRY_COMPARE_WITH_TIMEOUT(d.streamConnectTimes().size(), 3, 3000);
        const auto t = d.streamConnectTimes();
        QVERIFY2(t.at(1) - t.at(0) >= 44 && t.at(2) - t.at(1) >= 175, qPrintable(QStringLiteral("gaps %1 %2").arg(t.at(1) - t.at(0)).arg(t.at(2) - t.at(1))));
    }
    void aMissingDaemonIsRetriedUntilItAppears() {
        QTemporaryDir dir;
        const QString sock = dir.filePath("protondrive/control.sock");
        DaemonClient c(sock, getuid(), quick());
        QSignalSpy up(&c, &DaemonClient::streamUp);
        c.startEvents();
        QTest::qWait(100);
        QCOMPARE(up.size(), 0);
        QVERIFY(QDir().mkdir(dir.filePath("protondrive")));
        QFile::setPermissions(dir.filePath("protondrive"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QLocalServer server;
        QVERIFY(server.listen(sock));
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);
    }
};

QTEST_GUILESS_MAIN(TestDaemonClient)
#include "test_daemonclient.moc"
