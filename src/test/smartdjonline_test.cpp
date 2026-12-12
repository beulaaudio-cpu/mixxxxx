// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <QEventLoop>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

#include "library/autodj/smartdjonline.h"
#include "test/mixxxtest.h"

namespace {

// Shaped like the real iTunes search answer: songs, plus an artist entry and a
// song without a title that must be skipped.
const char kSampleJson[] = R"({
 "resultCount": 4,
 "results": [
  {"wrapperType":"track","kind":"song","artistName":"Anirudh Ravichander","collectionName":"Master - Single",
   "trackName":"Vaathi Coming","trackViewUrl":"https://music.apple.com/in/album/x/1?i=2",
   "artworkUrl100":"https://example.com/art.jpg","trackTimeMillis":181000,"primaryGenreName":"Tamil"},
  {"wrapperType":"artist","artistName":"Anirudh Ravichander"},
  {"wrapperType":"track","kind":"song","artistName":"Someone","collectionName":"",
   "trackName":"Arabic Kuthu","trackTimeMillis":244567,"primaryGenreName":"Tamil Pop"},
  {"wrapperType":"track","kind":"song","artistName":"No Title"}
 ]})";

class FakeServer : public QObject {
  public:
    FakeServer() {
        EXPECT_TRUE(m_server.listen(QHostAddress::LocalHost, 0));
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket* socket = m_server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
                const QByteArray request = socket->readAll();
                lastRequest = request;
                ++requests;
                const QByteArray line = request.left(request.indexOf("\r\n"));
                if (line.contains("term=hold")) {
                    return; // never answer
                }
                QByteArray body;
                QByteArray status = "200 OK";
                if (line.contains("term=err")) {
                    status = "500 Internal Server Error";
                    body = "{}";
                } else if (line.contains("term=garbage")) {
                    body = "this is not json";
                } else if (line.contains("term=nolist")) {
                    body = R"({"hello":"world"})";
                } else if (line.contains("term=empty")) {
                    body = R"({"resultCount":0,"results":[]})";
                } else {
                    body = kSampleJson;
                }
                socket->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: " +
                        QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
    }
    QString baseUrl() const {
        return QStringLiteral("http://127.0.0.1:%1/search").arg(m_server.serverPort());
    }
    QByteArray lastRequest;
    int requests = 0;

  private:
    QTcpServer m_server;
};

// Waits until the spy has at least one signal or the time is up.
bool waitFor(QSignalSpy& spy, int ms = 3000) {
    if (!spy.isEmpty()) {
        return true;
    }
    return spy.wait(ms);
}

} // namespace

class SmartDjOnlineTest : public MixxxTest {};

TEST_F(SmartDjOnlineTest, ParsesSongsAndSkipsTheRest) {
    ITunesProvider p;
    QString error;
    const QList<OnlineResult> r = p.parse(kSampleJson, &error);
    EXPECT_TRUE(error.isEmpty());
    ASSERT_EQ(r.size(), 2);
    EXPECT_EQ(r[0].title, "Vaathi Coming");
    EXPECT_EQ(r[0].artist, "Anirudh Ravichander");
    EXPECT_EQ(r[0].album, "Master - Single");
    EXPECT_EQ(r[0].genre, "Tamil");
    EXPECT_EQ(r[0].durationSeconds, 181);
    EXPECT_EQ(r[0].link, "https://music.apple.com/in/album/x/1?i=2");
    EXPECT_EQ(r[0].provider, p.name());
    EXPECT_EQ(r[1].title, "Arabic Kuthu");
    EXPECT_EQ(r[1].durationSeconds, 245);
}

TEST_F(SmartDjOnlineTest, RejectsBadAnswers) {
    ITunesProvider p;
    QString error;
    EXPECT_TRUE(p.parse("this is not json", &error).isEmpty());
    EXPECT_FALSE(error.isEmpty());
    error.clear();
    EXPECT_TRUE(p.parse(R"({"hello":1})", &error).isEmpty());
    EXPECT_FALSE(error.isEmpty());
    error.clear();
    EXPECT_TRUE(p.parse("[1,2,3]", &error).isEmpty());
    EXPECT_FALSE(error.isEmpty());
    error.clear();
    EXPECT_TRUE(p.parse("", &error).isEmpty());
    EXPECT_FALSE(error.isEmpty());
    // an empty list is a valid answer, not an error
    error.clear();
    EXPECT_TRUE(p.parse(R"({"results":[]})", &error).isEmpty());
    EXPECT_TRUE(error.isEmpty());
}

TEST_F(SmartDjOnlineTest, BuildsTheSearchUrl) {
    ITunesProvider p;
    const QUrl url = p.searchUrl("  vaathi coming  ", 15);
    EXPECT_EQ(url.host(), "itunes.apple.com");
    const QUrlQuery q(url);
    EXPECT_EQ(q.queryItemValue("term", QUrl::FullyDecoded), "vaathi coming");
    EXPECT_EQ(q.queryItemValue("media"), "music");
    EXPECT_EQ(q.queryItemValue("entity"), "song");
    EXPECT_EQ(q.queryItemValue("country"), "IN");
    EXPECT_EQ(q.queryItemValue("limit"), "15");
    // the limit is kept in a sane range
    EXPECT_EQ(QUrlQuery(p.searchUrl("x", 1000)).queryItemValue("limit"), "50");
    EXPECT_EQ(QUrlQuery(p.searchUrl("x", 0)).queryItemValue("limit"), "1");
    // Tamil text and ampersands survive encoding
    const QUrl tamil = p.searchUrl("குத்து & gaana", 5);
    EXPECT_EQ(QUrlQuery(tamil).queryItemValue("term", QUrl::FullyDecoded), "குத்து & gaana");
    EXPECT_FALSE(p.needsKey());
}

TEST_F(SmartDjOnlineTest, SearchesAServerAndReturnsResults) {
    FakeServer server;
    auto provider = std::make_shared<ITunesProvider>(server.baseUrl());
    OnlineSearch search(provider);
    QSignalSpy ok(&search, &OnlineSearch::resultsReady);
    QSignalSpy bad(&search, &OnlineSearch::failed);

    search.search("vaathi coming");
    ASSERT_TRUE(waitFor(ok));
    ASSERT_EQ(ok.count(), 1);
    EXPECT_EQ(bad.count(), 0);
    EXPECT_EQ(ok.first().at(0).toString(), "vaathi coming");
    const auto results = ok.first().at(1).value<QList<OnlineResult>>();
    ASSERT_EQ(results.size(), 2);
    EXPECT_EQ(results[0].title, "Vaathi Coming");
    EXPECT_TRUE(server.lastRequest.contains("DJSharky")); // identifies itself, no personal data
    EXPECT_FALSE(search.isBusy());
}

TEST_F(SmartDjOnlineTest, ReportsServerErrorsAndBadAnswers) {
    FakeServer server;
    auto provider = std::make_shared<ITunesProvider>(server.baseUrl());
    for (const char* term : {"err", "garbage", "nolist"}) {
        OnlineSearch search(provider);
        QSignalSpy ok(&search, &OnlineSearch::resultsReady);
        QSignalSpy bad(&search, &OnlineSearch::failed);
        search.search(term);
        ASSERT_TRUE(waitFor(bad)) << term;
        EXPECT_EQ(bad.count(), 1) << term;
        EXPECT_EQ(ok.count(), 0) << term;
        EXPECT_FALSE(bad.first().at(1).toString().isEmpty());
    }
}

TEST_F(SmartDjOnlineTest, EmptyResultsAreNotAnError) {
    FakeServer server;
    OnlineSearch search(std::make_shared<ITunesProvider>(server.baseUrl()));
    QSignalSpy ok(&search, &OnlineSearch::resultsReady);
    QSignalSpy bad(&search, &OnlineSearch::failed);
    search.search("empty");
    ASSERT_TRUE(waitFor(ok));
    EXPECT_EQ(bad.count(), 0);
    EXPECT_TRUE(ok.first().at(1).value<QList<OnlineResult>>().isEmpty());
}

TEST_F(SmartDjOnlineTest, GivesUpWhenTheServiceDoesNotAnswer) {
    FakeServer server;
    OnlineSearch search(std::make_shared<ITunesProvider>(server.baseUrl()));
    search.setTimeoutMs(300);
    QSignalSpy bad(&search, &OnlineSearch::failed);
    search.search("hold");
    ASSERT_TRUE(waitFor(bad));
    EXPECT_EQ(bad.count(), 1);
    EXPECT_FALSE(search.isBusy());
}

TEST_F(SmartDjOnlineTest, ANewerSearchReplacesTheOldOne) {
    FakeServer server;
    OnlineSearch search(std::make_shared<ITunesProvider>(server.baseUrl()));
    search.setTimeoutMs(5000);
    QSignalSpy ok(&search, &OnlineSearch::resultsReady);
    QSignalSpy bad(&search, &OnlineSearch::failed);
    search.search("hold");   // never answered
    search.search("second"); // replaces it
    ASSERT_TRUE(waitFor(ok));
    EXPECT_EQ(ok.count(), 1);
    EXPECT_EQ(ok.first().at(0).toString(), "second");
    EXPECT_EQ(bad.count(), 0); // the replaced search says nothing
}

TEST_F(SmartDjOnlineTest, EmptyQueryFailsAtOnceWithoutAskingTheNetwork) {
    FakeServer server;
    OnlineSearch search(std::make_shared<ITunesProvider>(server.baseUrl()));
    QSignalSpy bad(&search, &OnlineSearch::failed);
    search.search("   ");
    EXPECT_EQ(bad.count(), 1);
    EXPECT_EQ(server.requests, 0);
}

TEST_F(SmartDjOnlineTest, UnreachableServerFails) {
    // nothing listens on port 1
    OnlineSearch search(std::make_shared<ITunesProvider>("http://127.0.0.1:1/search"));
    search.setTimeoutMs(2000);
    QSignalSpy bad(&search, &OnlineSearch::failed);
    search.search("anything");
    ASSERT_TRUE(waitFor(bad, 4000));
    EXPECT_EQ(bad.count(), 1);
}
