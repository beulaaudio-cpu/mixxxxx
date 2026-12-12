// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjcues.h"
#include "library/autodj/smartdjmixprep.h"

using namespace smartdj;

namespace {

LibraryTrack song(int id, double bpm, double duration) {
    LibraryTrack t;
    t.profile.id = id;
    t.profile.bpm = bpm;
    t.profile.durationSeconds = duration;
    return t;
}

DeckSnapshot deck(double positionNorm, double fileDuration, double rate, double bpm) {
    DeckSnapshot d;
    d.positionNorm = positionNorm;
    d.fileDurationSeconds = fileDuration;
    d.rate = rate;
    d.libraryBpm = bpm;
    return d;
}

} // namespace

TEST(SmartDjMixPrepTest, PlansABlendAtNormalRate) {
    LibraryTrack cur = song(1, 120.0, 240.0);
    LibraryTrack next = song(2, 120.0, 200.0);
    const auto p = planBlend(deck(100.0 / 240.0, 240.0, 1.0, 120.0), cur, next, MixLength::Quick);
    ASSERT_TRUE(p.valid) << p.note;
    EXPECT_EQ(p.blendBars, 4);
    EXPECT_GE(p.blendStartSeconds, 100.0 + 4.0);
    EXPECT_NEAR(p.incomingRate, 1.0, 1e-9);
}

TEST(SmartDjMixPrepTest, UsesPlaybackSecondsWhenTheDeckIsPitched) {
    // At rate 1.05 a 240 s file lasts 228.57 s and the playhead at 100 s of the
    // file is at 95.24 s of playback. Bars are shorter too: tempo is 126 BPM.
    LibraryTrack cur = song(1, 120.0, 240.0);
    LibraryTrack next = song(2, 126.0, 200.0);
    const auto p = planBlend(deck(100.0 / 240.0, 240.0, 1.05, 120.0), cur, next, MixLength::Quick);
    ASSERT_TRUE(p.valid) << p.note;
    const double playbackNow = 100.0 / 1.05;
    EXPECT_GE(p.blendStartSeconds, playbackNow + 4.0);
    EXPECT_LT(p.blendStartSeconds, playbackNow + 4.0 + 60.0 / 126.0 * 4 + 1e-6); // within one bar of the lead time
    // bar length is 4 beats at the effective 126 BPM
    EXPECT_NEAR(p.blendLengthSeconds, 4 * 4 * 60.0 / 126.0, 1e-9);
    // the incoming song already runs at 126 BPM: no pitch change needed
    EXPECT_NEAR(p.incomingRate, 1.0, 1e-9);
    EXPECT_TRUE(p.syncWithinLimit);
}

TEST(SmartDjMixPrepTest, StaysInsideThePlaybackLengthOfTheSong) {
    LibraryTrack cur = song(1, 120.0, 240.0);
    LibraryTrack next = song(2, 120.0, 200.0);
    // near the end of a song that plays 10 % fast
    const auto p = planBlend(deck(0.97, 240.0, 1.10, 120.0), cur, next, MixLength::Medium);
    if (p.valid) {
        EXPECT_LE(p.blendStartSeconds + p.blendLengthSeconds, 240.0 / 1.10 + 1e-6);
    }
}

TEST(SmartDjMixPrepTest, OutroAndFirstBeatAreConvertedToPlaybackSeconds) {
    LibraryTrack cur = song(1, 120.0, 240.0);
    cur.outroStartSeconds = 210.0;
    cur.hotcueSeconds[kCueStart] = 0.0;
    LibraryTrack next = song(2, 120.0, 200.0);
    next.introEndSeconds = 32.0;
    const auto normal = planBlend(deck(0.1, 240.0, 1.0, 120.0), cur, next, MixLength::Full);
    const auto fast = planBlend(deck(0.1, 240.0, 1.2, 120.0), cur, next, MixLength::Full);
    ASSERT_TRUE(normal.valid) << normal.note;
    ASSERT_TRUE(fast.valid) << fast.note;
    // a 20 % faster deck reaches the outro (file second 210) sooner in playback time
    EXPECT_NEAR(normal.blendStartSeconds, 210.0, 2.0);
    EXPECT_NEAR(fast.blendStartSeconds, 210.0 / 1.2, 2.0);
}

TEST(SmartDjMixPrepTest, TempoGapSkipsSync) {
    const auto p = planBlend(deck(0.1, 240.0, 1.0, 120.0), song(1, 120.0, 240.0), song(2, 150.0, 200.0), MixLength::Quick);
    ASSERT_TRUE(p.valid);
    EXPECT_FALSE(p.syncWithinLimit);
    EXPECT_DOUBLE_EQ(p.incomingRate, 1.0);
}

TEST(SmartDjMixPrepTest, BadDeckOrSongData) {
    EXPECT_FALSE(planBlend(deck(0.1, 240.0, 1.0, 0.0), song(1, 0.0, 240.0), song(2, 120.0, 200.0), MixLength::Quick).valid);
    EXPECT_FALSE(planBlend(deck(0.1, 240.0, 1.0, 120.0), song(1, 120.0, 240.0), song(2, 0.0, 200.0), MixLength::Quick).valid);
    EXPECT_FALSE(planBlend(deck(1.0, 240.0, 1.0, 120.0), song(1, 120.0, 240.0), song(2, 120.0, 200.0), MixLength::Quick).valid);
    // a nonsense rate is treated as 1.0
    EXPECT_TRUE(planBlend(deck(0.1, 240.0, -3.0, 120.0), song(1, 120.0, 240.0), song(2, 120.0, 200.0), MixLength::Quick).valid);
}

TEST(SmartDjMixPrepTest, FirstBeatComesFromTheStartCue) {
    LibraryTrack t = song(1, 120.0, 240.0);
    EXPECT_DOUBLE_EQ(firstBeatSeconds(t), 0.0);
    t.hotcueSeconds[kCueStart] = 0.42;
    EXPECT_DOUBLE_EQ(firstBeatSeconds(t), 0.42);
}
