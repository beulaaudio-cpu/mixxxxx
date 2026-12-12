// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>

#include "analyzer/analyzersmartcues.h"
#include "library/autodj/smartdjlocalsource.h"
#include "test/mixxxtest.h"

namespace {

// The same table and column names Mixxx uses (see src/library/dao/trackdao.cpp
// and cuedao.cpp), reduced to the columns SmartDJ reads.
class SmartDjLocalSourceTest : public MixxxTest {
  protected:
    void SetUp() override {
        m_connectionName = QUuid::createUuid().toString();
        m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
        m_db.setDatabaseName(QStringLiteral(":memory:"));
        ASSERT_TRUE(m_db.open());
        exec("CREATE TABLE track_locations (id INTEGER PRIMARY KEY, location varchar(512), "
             "fs_deleted INTEGER)");
        exec("CREATE TABLE library (id INTEGER PRIMARY KEY, artist varchar(64), "
             "title varchar(64), genre varchar(64), key varchar(8), key_id INTEGER, "
             "bpm FLOAT, duration FLOAT, samplerate INTEGER, timesplayed INTEGER, "
             "last_played_at DATETIME, location INTEGER, mixxx_deleted INTEGER)");
        exec("CREATE TABLE cues (id INTEGER PRIMARY KEY, track_id INTEGER, type INTEGER, "
             "position INTEGER, length INTEGER, hotcue INTEGER, label TEXT, color INTEGER)");
    }

    void TearDown() override {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_connectionName);
    }

    void exec(const QString& sql) {
        QSqlQuery q(m_db);
        ASSERT_TRUE(q.exec(sql)) << sql.toStdString() << " : " << q.lastError().text().toStdString();
    }

    void addTrack(int id,
            const QString& artist,
            const QString& title,
            const QString& genre,
            int keyId,
            double bpm,
            double duration,
            int mixxxDeleted = 0,
            int fsDeleted = 0) {
        exec(QStringLiteral("INSERT INTO track_locations VALUES (%1, 'C:/m/%1.mp3', %2)")
                        .arg(id)
                        .arg(fsDeleted));
        exec(QStringLiteral("INSERT INTO library VALUES (%1, '%2', '%3', '%4', '', %5, %6, %7, "
                            "44100, 2, '2026-11-18 20:00:00', %1, %8)")
                        .arg(id)
                        .arg(artist, title, genre)
                        .arg(keyId)
                        .arg(bpm)
                        .arg(duration)
                        .arg(mixxxDeleted));
    }

    QSqlDatabase m_db;
    QString m_connectionName;
};

} // namespace

TEST_F(SmartDjLocalSourceTest, ReadsTracks) {
    addTrack(1, "Anirudh", "Arabic Kuthu", "Kuthu", 22, 98.0, 240.0);
    addTrack(2, "Sai", "Ooroda", "Tamil", 1, 154.0, 211.0);

    LocalLibraryTrackSource source(m_db, config());
    const auto tracks = source.loadTracks();
    ASSERT_EQ(tracks.size(), 2u);
    EXPECT_EQ(tracks[0].profile.id, 1);
    EXPECT_EQ(tracks[0].profile.artist, "Anirudh");
    EXPECT_EQ(tracks[0].profile.title, "Arabic Kuthu");
    EXPECT_EQ(tracks[0].profile.genre, smartdj::Genre::Kuthu);
    EXPECT_DOUBLE_EQ(tracks[0].profile.bpm, 98.0);
    EXPECT_EQ(tracks[0].profile.key, (smartdj::MusicalKey{9, true}));
    EXPECT_EQ(tracks[0].playCount, 2);
    EXPECT_EQ(tracks[0].location, "C:/m/1.mp3");
    EXPECT_EQ(tracks[0].source, "Local library");
    EXPECT_EQ(tracks[1].profile.genre, smartdj::Genre::TamilBeat);
    EXPECT_EQ(source.name(), "Local library");
}

TEST_F(SmartDjLocalSourceTest, SkipsDeletedMissingAndEmptyTracks) {
    addTrack(1, "A", "Keep", "Kuthu", 1, 98.0, 200.0);
    addTrack(2, "A", "Deleted in Mixxx", "Kuthu", 1, 98.0, 200.0, /*mixxxDeleted*/ 1);
    addTrack(3, "A", "File gone", "Kuthu", 1, 98.0, 200.0, 0, /*fsDeleted*/ 1);
    addTrack(4, "", "No duration", "", 0, 0.0, 0.0); // like the bogus empty row seen in the real library

    LocalLibraryTrackSource source(m_db, config());
    const auto tracks = source.loadTracks();
    ASSERT_EQ(tracks.size(), 1u);
    EXPECT_EQ(tracks[0].profile.title, "Keep");
}

TEST_F(SmartDjLocalSourceTest, ReadsCues) {
    addTrack(1, "A", "Song", "Kuthu", 1, 98.0, 200.0);
    // Engine samples: two per frame at 44.1 kHz.
    const double perSecond = 44100.0 * 2;
    exec(QStringLiteral("INSERT INTO cues (track_id, type, position, length, hotcue, label) "
                        "VALUES (1, 1, %1, 0, 1, 'Drop')")
                    .arg(32.0 * perSecond));
    exec(QStringLiteral("INSERT INTO cues (track_id, type, position, length, hotcue, label) "
                        "VALUES (1, 7, %1, %2, -1, '')")
                    .arg(180.0 * perSecond)
                    .arg(20.0 * perSecond));
    exec(QStringLiteral("INSERT INTO cues (track_id, type, position, length, hotcue, label) "
                        "VALUES (1, 6, %1, %2, -1, '')")
                    .arg(0.5 * perSecond)
                    .arg(31.5 * perSecond));

    LocalLibraryTrackSource source(m_db, config());
    const auto tracks = source.loadTracks();
    ASSERT_EQ(tracks.size(), 1u);
    const auto& t = tracks[0];
    ASSERT_TRUE(t.dropSeconds.has_value());
    EXPECT_NEAR(*t.dropSeconds, 32.0, 1e-6);
    ASSERT_TRUE(t.outroStartSeconds.has_value());
    EXPECT_NEAR(*t.outroStartSeconds, 180.0, 1e-6);
    ASSERT_TRUE(t.introEndSeconds.has_value());
    EXPECT_NEAR(*t.introEndSeconds, 32.0, 1e-6);
    EXPECT_NEAR(t.hotcueSeconds.at(2), 32.0, 1e-6); // index 1 = pad 2
}

TEST_F(SmartDjLocalSourceTest, ReadsStoredEnergy) {
    addTrack(1, "A", "Hot", "Kuthu", 1, 98.0, 200.0);
    addTrack(2, "A", "Not analyzed", "Kuthu", 1, 98.0, 200.0);
    config()->setValue(AnalyzerSmartCues::energyConfigKey(TrackId(QVariant(1))), 0.85);

    LocalLibraryTrackSource source(m_db, config());
    const auto tracks = source.loadTracks();
    ASSERT_EQ(tracks.size(), 2u);
    EXPECT_DOUBLE_EQ(tracks[0].profile.energy, 0.85);
    EXPECT_LT(tracks[1].profile.energy, 0.0);
}

TEST_F(SmartDjLocalSourceTest, TracksWithoutCuesAreFine) {
    addTrack(1, "A", "Plain", "Kuthu", 1, 98.0, 200.0);
    LocalLibraryTrackSource source(m_db, config());
    const auto tracks = source.loadTracks();
    ASSERT_EQ(tracks.size(), 1u);
    EXPECT_FALSE(tracks[0].dropSeconds.has_value());
    EXPECT_TRUE(tracks[0].hotcueSeconds.empty());
}

TEST_F(SmartDjLocalSourceTest, EmptyLibraryGivesEmptyList) {
    LocalLibraryTrackSource source(m_db, config());
    EXPECT_TRUE(source.loadTracks().empty());
}

TEST_F(SmartDjLocalSourceTest, ClosedDatabaseGivesEmptyList) {
    addTrack(1, "A", "Song", "Kuthu", 1, 98.0, 200.0);
    m_db.close();
    LocalLibraryTrackSource source(m_db, config());
    EXPECT_TRUE(source.loadTracks().empty());
}

TEST_F(SmartDjLocalSourceTest, FeedsTheRecommender) {
    addTrack(1, "A", "Now playing", "Kuthu", 22, 98.0, 200.0);
    addTrack(2, "B", "Good next", "Kuthu", 22, 99.0, 200.0);
    addTrack(3, "C", "Too fast", "Kuthu", 22, 140.0, 200.0);
    LocalLibraryTrackSource source(m_db, config());
    const auto tracks = source.loadTracks();

    std::vector<smartdj::TrackProfile> profiles;
    for (const auto& t : tracks) {
        profiles.push_back(t.profile);
    }
    smartdj::RecommendOptions options;
    const auto suggestions = smartdj::recommend(profiles[0], profiles, options);
    ASSERT_EQ(suggestions.size(), 1u);
    EXPECT_EQ(suggestions[0].trackId, 2);
}
