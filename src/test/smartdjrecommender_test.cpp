// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjrecommender.h"

using namespace smartdj;

namespace {

TrackProfile track(int id, double bpm, const char* key, Genre genre, double energy) {
    TrackProfile t;
    t.id = id;
    t.title = "Song " + std::to_string(id);
    t.bpm = bpm;
    t.key = parseKey(key);
    t.genre = genre;
    t.energy = energy;
    return t;
}

} // namespace

TEST(SmartDjRecommenderTest, BestMatchFirst) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    const std::vector<TrackProfile> lib = {
            track(2, 98.0, "8A", Genre::Kuthu, 0.9),    // perfect
            track(3, 100.0, "9A", Genre::Kuthu, 0.85),  // close
            track(4, 102.0, "2A", Genre::Kuthu, 0.5),   // key clash, low energy
    };
    RecommendOptions o;
    o.targetEnergy = 0.9;
    const auto s = recommend(current, lib, o);
    ASSERT_EQ(s.size(), 3u);
    EXPECT_EQ(s[0].trackId, 2);
    EXPECT_EQ(s[1].trackId, 3);
    EXPECT_EQ(s[2].trackId, 4);
    EXPECT_GT(s[0].score, s[1].score);
    EXPECT_GT(s[1].score, s[2].score);
    EXPECT_NEAR(s[0].score, 1.0, 1e-9);
}

TEST(SmartDjRecommenderTest, ExcludesCurrentAndRecent) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    const std::vector<TrackProfile> lib = {
            current,
            track(2, 98.0, "8A", Genre::Kuthu, 0.9),
            track(3, 99.0, "8A", Genre::Kuthu, 0.9),
    };
    RecommendOptions o;
    o.recentTrackIds = {2};
    const auto s = recommend(current, lib, o);
    ASSERT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0].trackId, 3);
}

TEST(SmartDjRecommenderTest, RespectsGenreFilter) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    const std::vector<TrackProfile> lib = {
            track(2, 98.0, "8A", Genre::Melody, 0.9),
            track(3, 99.0, "8A", Genre::Gaana, 0.9),
    };
    RecommendOptions o;
    o.allowedGenres = {Genre::Gaana};
    const auto s = recommend(current, lib, o);
    ASSERT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0].trackId, 3);
}

TEST(SmartDjRecommenderTest, ExcludesTemposOutsidePitchLimit) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Unknown, 0.5);
    const std::vector<TrackProfile> lib = {
            track(2, 120.0, "8A", Genre::Unknown, 0.5), // +22% away
            track(3, 100.0, "8A", Genre::Unknown, 0.5), // ok
    };
    RecommendOptions o;
    const auto s = recommend(current, lib, o);
    ASSERT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0].trackId, 3);
}

TEST(SmartDjRecommenderTest, FoldsDoubleTimeBpmForGenre) {
    // A Kuthu song detected at 192 BPM is really 96 and mixes fine at 98.
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    const std::vector<TrackProfile> lib = {track(2, 192.0, "8A", Genre::Kuthu, 0.9)};
    RecommendOptions o;
    o.targetEnergy = 0.9;
    const auto s = recommend(current, lib, o);
    ASSERT_EQ(s.size(), 1u);
    EXPECT_NEAR(s[0].tempo.pitchPercent, (98.0 / 96.0 - 1.0) * 100.0, 1e-9);
}

TEST(SmartDjRecommenderTest, EnergyTargetChangesRanking) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.6);
    const std::vector<TrackProfile> lib = {
            track(2, 98.0, "8A", Genre::Kuthu, 0.95), // hot
            track(3, 98.0, "8A", Genre::Kuthu, 0.35), // calm
    };
    RecommendOptions hot;
    hot.targetEnergy = 0.9;
    EXPECT_EQ(recommend(current, lib, hot)[0].trackId, 2);
    RecommendOptions calm;
    calm.targetEnergy = 0.3;
    EXPECT_EQ(recommend(current, lib, calm)[0].trackId, 3);
}

TEST(SmartDjRecommenderTest, UnknownEnergyUsesGenreDefault) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    const std::vector<TrackProfile> lib = {track(2, 98.0, "8A", Genre::Kuthu, -1.0)};
    RecommendOptions o;
    o.targetEnergy = 0.9; // Kuthu default energy is 0.9
    const auto s = recommend(current, lib, o);
    ASSERT_EQ(s.size(), 1u);
    EXPECT_NEAR(s[0].score, 1.0, 1e-9);
}

TEST(SmartDjRecommenderTest, ReturnsAtMostCount) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    std::vector<TrackProfile> lib;
    for (int i = 2; i < 12; ++i) {
        lib.push_back(track(i, 98.0 + i * 0.1, "8A", Genre::Kuthu, 0.9));
    }
    RecommendOptions o;
    EXPECT_EQ(recommend(current, lib, o, 5).size(), 5u);
    EXPECT_EQ(recommend(current, lib, o, 3).size(), 3u);
    EXPECT_TRUE(recommend(current, lib, o, 0).empty());
}

TEST(SmartDjRecommenderTest, ReasonMentionsPitchKeyEnergyGenre) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    const std::vector<TrackProfile> lib = {track(2, 100.0, "9A", Genre::Kuthu, 0.8)};
    RecommendOptions o;
    const auto s = recommend(current, lib, o);
    ASSERT_EQ(s.size(), 1u);
    EXPECT_NE(s[0].reason.find("pitch"), std::string::npos);
    EXPECT_NE(s[0].reason.find("8A -> 9A"), std::string::npos);
    EXPECT_NE(s[0].reason.find("energy 0.80"), std::string::npos);
    EXPECT_NE(s[0].reason.find("Kuthu"), std::string::npos);
    // 100 -> 98 means slowing down by about 2%
    EXPECT_NE(s[0].reason.find("-2.0% pitch"), std::string::npos);
}

TEST(SmartDjRecommenderTest, MissingBpmIsSkipped) {
    const TrackProfile current = track(1, 98.0, "8A", Genre::Kuthu, 0.9);
    const std::vector<TrackProfile> lib = {track(2, 0.0, "8A", Genre::Kuthu, 0.9)};
    RecommendOptions o;
    EXPECT_TRUE(recommend(current, lib, o).empty());
    // And a current track without BPM suggests nothing rather than crashing.
    const TrackProfile noBpm = track(3, 0.0, "8A", Genre::Kuthu, 0.9);
    EXPECT_TRUE(recommend(noBpm, {track(4, 98.0, "8A", Genre::Kuthu, 0.9)}, o).empty());
}
