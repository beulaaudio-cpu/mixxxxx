// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjbpm.h"

using smartdj::matchTempo;

TEST(SmartDjBpmTest, SameTempoNoChange) {
    const auto m = matchTempo(128.0, 128.0);
    EXPECT_EQ(m.octave, 0);
    EXPECT_DOUBLE_EQ(m.rate, 1.0);
    EXPECT_DOUBLE_EQ(m.pitchPercent, 0.0);
    EXPECT_TRUE(m.withinLimit);
}

TEST(SmartDjBpmTest, SmallPitchChange) {
    const auto m = matchTempo(100.0, 104.0);
    EXPECT_EQ(m.octave, 0);
    EXPECT_NEAR(m.rate, 1.04, 1e-12);
    EXPECT_NEAR(m.pitchPercent, 4.0, 1e-9);
    EXPECT_TRUE(m.withinLimit);
}

TEST(SmartDjBpmTest, SlowsDownToo) {
    const auto m = matchTempo(104.0, 100.0);
    EXPECT_LT(m.pitchPercent, 0.0);
    EXPECT_NEAR(m.rate, 100.0 / 104.0, 1e-12);
}

TEST(SmartDjBpmTest, OutsideLimit) {
    const auto m = matchTempo(100.0, 115.0);
    EXPECT_EQ(m.octave, 0);
    EXPECT_FALSE(m.withinLimit);
}

TEST(SmartDjBpmTest, LimitIsConfigurable) {
    EXPECT_FALSE(matchTempo(100.0, 108.0, 6.0).withinLimit);
    EXPECT_TRUE(matchTempo(100.0, 108.0, 10.0).withinLimit);
}

TEST(SmartDjBpmTest, DoubleTime) {
    // 87 BPM song into a 174 BPM mix: read as double time, no pitch change.
    const auto m = matchTempo(87.0, 174.0);
    EXPECT_EQ(m.octave, 1);
    EXPECT_NEAR(m.rate, 1.0, 1e-12);
    EXPECT_TRUE(m.withinLimit);
}

TEST(SmartDjBpmTest, DoubleTimeWithSmallPitch) {
    const auto m = matchTempo(90.0, 184.0);
    EXPECT_EQ(m.octave, 1);
    EXPECT_NEAR(m.pitchPercent, (184.0 / 180.0 - 1.0) * 100.0, 1e-9);
    EXPECT_TRUE(m.withinLimit);
}

TEST(SmartDjBpmTest, HalfTime) {
    const auto m = matchTempo(190.0, 95.0);
    EXPECT_EQ(m.octave, -1);
    EXPECT_NEAR(m.rate, 1.0, 1e-12);
    EXPECT_TRUE(m.withinLimit);
}

TEST(SmartDjBpmTest, PrefersUnchangedOctaveWhenClose) {
    // 100 -> 101: unchanged octave is best by far.
    EXPECT_EQ(matchTempo(100.0, 101.0).octave, 0);
}

TEST(SmartDjBpmTest, InvalidInputs) {
    for (double bad : {0.0, -5.0}) {
        const auto m = matchTempo(bad, 100.0);
        EXPECT_FALSE(m.withinLimit);
        EXPECT_DOUBLE_EQ(m.rate, 1.0);
        const auto n = matchTempo(100.0, bad);
        EXPECT_FALSE(n.withinLimit);
        EXPECT_DOUBLE_EQ(n.rate, 1.0);
    }
}
