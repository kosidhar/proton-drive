// The HTTP reply parsers: a whole reply (Content-Length, chunked, until close) and the line stream, bounded.
#include "httpreply.h"

#include <QElapsedTimer>
#include <QTest>

using S = HttpState;
Q_DECLARE_METATYPE(HttpState)

namespace {
struct Result {
    S state;
    int status;
    QByteArray body;
};

// Feeds a reply in one piece or a byte at a time (then the peer closes if it isn't done), and returns what came out
Result run(const QByteArray &wire, bool byteByByte, qsizetype maxBody = 1024, bool closeAfter = true) {
    HttpReply r(maxBody);
    S s = S::Incomplete;
    if (byteByByte) {
        for (char c : wire) {
            s = r.feed(QByteArrayView(&c, 1));
            if (s != S::Incomplete) break;
        }
    } else {
        s = r.feed(wire);
    }
    if (s == S::Incomplete && closeAfter) s = r.finish();
    return {s, r.status(), r.body()};
}
} // namespace

class TestHttpReply : public QObject {
    Q_OBJECT

    void both(const QByteArray &wire, S state, int status, const QByteArray &body, qsizetype maxBody = 1024) {
        for (bool bytewise : {false, true}) {
            const Result r = run(wire, bytewise, maxBody);
            QCOMPARE(r.state, state);
            QCOMPARE(r.status, status);
            QCOMPARE(r.body, body);
        }
    }

private Q_SLOTS:
    void contentLength() {
        both("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 5\r\n\r\nhello", S::Done, 200, "hello");
    }
    void contentLengthWithAnEmptyBody() { both("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", S::Done, 200, ""); }
    void headerNamesAreCaseInsensitive() {
        both("HTTP/1.1 200 OK\r\ncOnTeNt-LeNgTh: 2\r\n\r\nhi", S::Done, 200, "hi");
        both("HTTP/1.1 200 OK\r\nTRANSFER-ENCODING: Chunked\r\n\r\n2\r\nhi\r\n0\r\n\r\n", S::Done, 200, "hi");
    }
    void chunkedWithExtensionsAndATrailer() {
        both("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
             "5;name=value\r\nhello\r\n6\r\n world\r\nA\r\n0123456789\r\n0\r\nX-Trailer: ignored\r\nX-Other: 1\r\n\r\n",
             S::Done, 200, "hello world0123456789");
    }
    void noLengthEndsWhenThePeerCloses() {
        const QByteArray wire = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nabc";
        for (bool bytewise : {false, true}) {
            QCOMPARE(run(wire, bytewise, 1024, /*closeAfter*/ false).state, S::Incomplete);
            const Result r = run(wire, bytewise);
            QCOMPARE(r.state, S::Done);
            QCOMPARE(r.body, QByteArray("abc"));
        }
    }
    void aNotFoundIsDoneWithItsStatus() {
        both("HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nnot found", S::Done, 404, "not found");
    }
    void noBodyFor204And304() {
        both("HTTP/1.1 204 No Content\r\n\r\n", S::Done, 204, "");
        both("HTTP/1.1 304 Not Modified\r\nETag: x\r\n\r\n", S::Done, 304, "");
    }
    void informationalRepliesAreAnError() {
        both("HTTP/1.1 100 Continue\r\n\r\n", S::Error, 100, "");
    }
    void aMalformedStatusLineIsAnError() {
        for (const char *bad : {"garbage\r\n\r\n", "HTTP/1.1 20 OK\r\n\r\n", "HTTP/1.1 abc OK\r\n\r\n", "HTTP/2 200 OK\r\n\r\n",
                                "HTTP/1.1 200OK\r\n\r\n", "\r\n\r\n"}) {
            for (bool bytewise : {false, true}) QCOMPARE(run(bad, bytewise).state, S::Error);
        }
    }
    void aBadContentLengthIsAnError() {
        for (const char *bad : {"abc", "-1", "1 2", "", "0x10"}) {
            const QByteArray wire = QByteArray("HTTP/1.1 200 OK\r\nContent-Length: ") + bad + "\r\n\r\nxx";
            QCOMPARE(run(wire, false).state, S::Error);
        }
        QCOMPARE(run("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nabc", false).state, S::Error);
    }
    void aBodyOverTheLimitIsRefusedBeforeItIsAllBuffered() {
        // Declared length: refused as soon as the headers are in
        HttpReply r(10);
        QCOMPARE(r.feed("HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n"), S::Error);
        QVERIFY(!r.error().isEmpty());
        QVERIFY(r.body().isEmpty());

        // Chunked: refused when the chunk that crosses the limit arrives, with nothing of it kept
        HttpReply c(10);
        QCOMPARE(c.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n6\r\nabcdef\r\n"), S::Incomplete);
        QCOMPARE(c.feed("5\r\nghijk"), S::Error);
        QCOMPARE(c.body(), QByteArray("abcdef"));

        // Until close: the same
        HttpReply u(4);
        QCOMPARE(u.feed("HTTP/1.1 200 OK\r\n\r\nabcde"), S::Error);

        // Exactly at the limit is fine
        both("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nabcd", S::Done, 200, "abcd", 4);
    }
    void aBadChunkSizeIsAnError() {
        for (const char *bad : {"zz", "", "-1", "0x5", "1 2", "FFFFFFFFFFFFFFFFFFFF"}) {
            const QByteArray wire = QByteArray("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n") + bad + "\r\nhello\r\n0\r\n\r\n";
            for (bool bytewise : {false, true}) QCOMPARE(run(wire, bytewise).state, S::Error);
        }
        // A chunk not followed by CRLF
        QCOMPARE(run("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nhiXX0\r\n\r\n", false).state, S::Error);
    }
    void eofBeforeTheBodyEndsIsAnError() {
        both("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc", S::Error, 200, "abc");
        both("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel", S::Error, 200, "hel");
        both("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n", S::Error, 200, "abc");
        both("HTTP/1.1 200 OK\r\nContent-Le", S::Error, 0, "");
    }
    void aRunawayHeaderBlockIsAnError() {
        HttpReply r(1024);
        QCOMPARE(r.feed("HTTP/1.1 200 OK\r\n"), S::Incomplete);
        S s = S::Incomplete;
        for (int i = 0; i < 70 && s == S::Incomplete; ++i) s = r.feed(QByteArray("X-Pad: ") + QByteArray(1000, 'a') + "\r\n");
        QCOMPARE(s, S::Error);
    }
    void bytesAfterTheEndAreIgnoredAndTheResultIsSticky() {
        HttpReply r(1024);
        QCOMPARE(r.feed("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhiEXTRA"), S::Done);
        QCOMPARE(r.body(), QByteArray("hi"));
        QCOMPARE(r.feed("more"), S::Done);
        QCOMPARE(r.finish(), S::Done);

        HttpReply e(1024);
        QCOMPARE(e.feed("nope\r\n\r\n"), S::Error);
        QCOMPARE(e.feed("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n"), S::Error);
        QCOMPARE(e.finish(), S::Error);
    }

    // --- HttpLineStream ---
    void streamReportsTheStatusAndSplitsLinesAcrossChunks() {
        HttpLineStream s(1024);
        QCOMPARE(s.status(), 0);
        QCOMPARE(s.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"), S::Incomplete);
        QCOMPARE(s.status(), 200);
        QVERIFY(s.takeLines().isEmpty());
        QCOMPARE(s.feed("4\r\n{\"a\"\r\n"), S::Incomplete);
        QVERIFY(s.takeLines().isEmpty());
        QCOMPARE(s.feed("5\r\n:1}\n{\r\n"), S::Incomplete);
        QCOMPARE(s.takeLines(), QList<QByteArray>{"{\"a\":1}"});
        QCOMPARE(s.feed("4\r\n\"b\"}\r\n"), S::Incomplete);
        QVERIFY(s.takeLines().isEmpty());
        QCOMPARE(s.feed("1\r\n\n\r\n"), S::Incomplete);
        QCOMPARE(s.takeLines(), QList<QByteArray>{"{\"b\"}"});
        QCOMPARE(s.feed("0\r\n\r\n"), S::Done);
    }
    void streamTakesSeveralLinesFromOneChunkAndDropsBlankOnes() {
        HttpLineStream s(1024);
        s.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
        QCOMPARE(s.feed("F\r\none\ntwo\n\nthree\n\r\n"), S::Incomplete);
        QCOMPARE(s.takeLines(), (QList<QByteArray>{"one", "two", "three"}));
        QVERIFY(s.takeLines().isEmpty());
    }
    void streamHandlesCrlfLineEndings() {
        HttpLineStream s(1024);
        s.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
        QCOMPARE(s.feed("A\r\none\r\ntwo\r\n\r\n"), S::Incomplete);
        QCOMPARE(s.takeLines(), (QList<QByteArray>{"one", "two"}));
    }
    void streamWorksByteByByteAndUntilClose() {
        const QByteArray wire = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n6\r\nab\ncd\n\r\n0\r\n\r\n";
        HttpLineStream s(1024);
        S st = S::Incomplete;
        QList<QByteArray> all;
        for (char c : wire) {
            st = s.feed(QByteArrayView(&c, 1));
            all += s.takeLines();
        }
        QCOMPARE(st, S::Done);
        QCOMPARE(all, (QList<QByteArray>{"ab", "cd"}));

        HttpLineStream u(1024);
        QCOMPARE(u.feed("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nx\ny"), S::Incomplete);
        QCOMPARE(u.takeLines(), QList<QByteArray>{"x"});
    }
    void streamKeepsANon200StatusAndItsBody() {
        HttpLineStream s(1024);
        QCOMPARE(s.feed("HTTP/1.1 503 Unavailable\r\nContent-Length: 4\r\n\r\nno\n\n"), S::Done);
        QCOMPARE(s.status(), 503);
    }
    void streamRefusesAnOverlongLine() {
        HttpLineStream s(8);
        s.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
        QCOMPARE(s.feed("8\r\n12345678\r\n"), S::Incomplete); // 8 bytes pending, within the limit
        QCOMPARE(s.feed("2\r\n9\n\r\n"), S::Error);           // 9 bytes before the newline
        QVERIFY(!s.error().isEmpty());

        HttpLineStream t(8);
        t.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
        QCOMPARE(t.feed("9\r\n123456789\r\n"), S::Error); // no newline at all
    }
    void streamRefusesBadFraming() {
        HttpLineStream s(1024);
        QCOMPARE(s.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n"), S::Error);
        HttpLineStream t(1024);
        QCOMPARE(t.feed("junk\r\n\r\n"), S::Error);
    }
    void headersSplitAcrossFeedsDoNotBreakTheTrailerSearch() {
        // The second feed completes the headers and also holds the zero chunk and the empty trailer
        HttpReply r(1024);
        QCOMPARE(r.feed("HTTP/1.1 200 OK\r\nTransfer-Enc"), S::Incomplete);
        QCOMPARE(r.feed("oding: chunked\r\n\r\n1\r\nx\r\n0\r\n\r\n"), S::Done);
        QCOMPARE(r.body(), QByteArray("x"));

        // The same with a trailer line, and for the line stream
        HttpReply t(1024);
        QCOMPARE(t.feed("HTTP/1.1 200 OK\r\nTransfer-Enc"), S::Incomplete);
        QCOMPARE(t.feed("oding: chunked\r\n\r\n1\r\nx\r\n0\r\nX-T: 1\r\n\r\n"), S::Done);

        HttpLineStream s(1024);
        QCOMPARE(s.feed("HTTP/1.1 200 OK\r\nTransfer-Enc"), S::Incomplete);
        QCOMPARE(s.feed("oding: chunked\r\n\r\n2\r\nx\n\r\n0\r\n\r\n"), S::Done);
        QCOMPARE(s.takeLines(), QList<QByteArray>{"x"});
    }
    void aHugeFeedOfTinyChunksTakesLinearTime() {
        constexpr int n = 100000;
        QByteArray chunks;
        chunks.reserve(n * 6);
        for (int i = 0; i < n; ++i) chunks += "1\r\nx\r\n";
        chunks += "0\r\n\r\n";
        const QByteArray head = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";

        QElapsedTimer timer;
        timer.start();
        HttpReply r(kMaxStatesBody);
        QCOMPARE(r.feed(head + chunks), S::Done);
        QCOMPARE(r.body(), QByteArray(n, 'x'));
        QVERIFY2(timer.elapsed() < 2000, "a feed of many tiny chunks took too long");

        timer.restart();
        HttpLineStream s(1024);
        QByteArray lines = head;
        for (int i = 0; i < n; ++i) lines += "2\r\nx\n\r\n";
        lines += "0\r\n\r\n";
        QCOMPARE(s.feed(lines), S::Done);
        QCOMPARE(s.takeLines().size(), qsizetype(n));
        QVERIFY2(timer.elapsed() < 2000, "a line stream feed of many tiny chunks took too long");

        // A long line arriving a byte at a time must not rescan or move what it already has
        timer.restart();
        HttpLineStream l(kMaxEventLine);
        l.feed(head);
        for (int i = 0; i < 200000; ++i) QCOMPARE(l.feed("1\r\nx\r\n"), S::Incomplete);
        QCOMPARE(l.feed("1\r\n\n\r\n"), S::Incomplete);
        QCOMPARE(l.takeLines().value(0).size(), qsizetype(200000));
        QVERIFY2(timer.elapsed() < 3000, "a long line fed in tiny pieces took too long");
    }
    void theLimitsAreTheDocumentedOnes() {
        QCOMPARE(kMaxStatesBody, qsizetype(64 * 1024 * 1024));
        QCOMPARE(kMaxEventLine, qsizetype(8 * 1024 * 1024));
    }
};

QTEST_APPLESS_MAIN(TestHttpReply)
#include "test_httpreply.moc"
