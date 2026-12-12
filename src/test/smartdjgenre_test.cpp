// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjgenre.h"

using smartdj::foldBpmIntoGenre;
using smartdj::Genre;
using smartdj::genreFromTag;
using smartdj::genreProfile;

TEST(SmartDjGenreTest, MapsTags) {
    EXPECT_EQ(genreFromTag("Kuthu"), Genre::Kuthu);
    EXPECT_EQ(genreFromTag("koothu"), Genre::Kuthu);
    EXPECT_EQ(genreFromTag("Tamil Kuthu / Dance"), Genre::Kuthu);
    EXPECT_EQ(genreFromTag("Gaana"), Genre::Gaana);
    EXPECT_EQ(genreFromTag("Folk"), Genre::Folk);
    EXPECT_EQ(genreFromTag("Melody"), Genre::Melody);
    EXPECT_EQ(genreFromTag("Retro"), Genre::Retro);
    EXPECT_EQ(genreFromTag("Club Remix"), Genre::Remix);
    EXPECT_EQ(genreFromTag("EDM"), Genre::Remix);
    EXPECT_EQ(genreFromTag("Hip-Hop"), Genre::Rap);
    EXPECT_EQ(genreFromTag("Rap"), Genre::Rap);
    EXPECT_EQ(genreFromTag("Devotional"), Genre::Devotional);
    EXPECT_EQ(genreFromTag("Mass Beat"), Genre::TamilBeat);
    EXPECT_EQ(genreFromTag("Tamil"), Genre::TamilBeat);
}

TEST(SmartDjGenreTest, SpecificBeatsGeneric) {
    // "Tamil" alone is a beat song, but "Tamil Remix" is a remix.
    EXPECT_EQ(genreFromTag("Tamil Remix"), Genre::Remix);
    EXPECT_EQ(genreFromTag("Tamil Melody"), Genre::Melody);
}

TEST(SmartDjGenreTest, UnknownAndEmpty) {
    EXPECT_EQ(genreFromTag(""), Genre::Unknown);
    EXPECT_EQ(genreFromTag("   "), Genre::Unknown);
    EXPECT_EQ(genreFromTag("Jazz"), Genre::Unknown);
}

TEST(SmartDjGenreTest, DoesNotMatchInsideWords) {
    EXPECT_EQ(genreFromTag("Trap"), Genre::Unknown); // not "rap"
}

TEST(SmartDjGenreTest, ProfilesAreSane) {
    for (Genre g : {Genre::Kuthu,
                 Genre::TamilBeat,
                 Genre::Gaana,
                 Genre::Folk,
                 Genre::Melody,
                 Genre::Retro,
                 Genre::Remix,
                 Genre::Rap,
                 Genre::Devotional}) {
        const auto& p = genreProfile(g);
        EXPECT_EQ(p.genre, g);
        EXPECT_LT(p.minBpm, p.maxBpm);
        EXPECT_GE(p.energy, 0.0);
        EXPECT_LE(p.energy, 1.0);
    }
    EXPECT_GT(genreProfile(Genre::Kuthu).energy, genreProfile(Genre::Melody).energy);
}

TEST(SmartDjGenreTest, FoldsDoubleTimeIntoWindow) {
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(190.0, Genre::Kuthu), 95.0);
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(47.0, Genre::Kuthu), 94.0);
}

TEST(SmartDjGenreTest, KeepsReadingAlreadyInWindow) {
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(100.0, Genre::Kuthu), 100.0);
    // 96 is in the Kuthu window, its double 192 is not.
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(96.0, Genre::Kuthu), 96.0);
}

TEST(SmartDjGenreTest, UnknownGenreOrBadBpmUnchanged) {
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(190.0, Genre::Unknown), 190.0);
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(0.0, Genre::Kuthu), 0.0);
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(-4.0, Genre::Kuthu), -4.0);
}

TEST(SmartDjGenreTest, PicksClosestWhenNothingFits) {
    // 300 halves to 150, which is the closest available reading to the window.
    EXPECT_DOUBLE_EQ(foldBpmIntoGenre(300.0, Genre::Kuthu), 150.0);
}
