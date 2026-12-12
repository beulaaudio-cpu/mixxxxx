// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <cmath>

#include "library/autodj/smartdjplanner.h"

using namespace smartdj;

namespace {

// 120 BPM: one beat 0.5 s, one bar 2.0 s.
OutgoingState outgoing(double position = 100.0, double first = 0.0) {
    OutgoingState o;
    o.positionSeconds = position;
    o.durationSeconds = 240.0;
    o.effectiveBpm = 120.0;
    o.firstBeatSeconds = first;
    o.outroStartSeconds = 200.0;
    return o;
}

IncomingTrack incoming(double bpm = 120.0) {
    IncomingTrack i;
    i.bpm = bpm;
    i.durationSeconds = 200.0;
    i.firstBeatSeconds = 0.0;
    i.introEndSeconds = 32.0;
    i.dropSeconds = 32.0;
    return i;
}

MixRequest request(MixLength len, MixTrigger trig = MixTrigger::Auto, MixEntry entry = MixEntry::Start) {
    MixRequest r;
    r.length = len;
    r.trigger = trig;
    r.entry = entry;
    return r;
}

bool onBar(double t, double first, double bar) {
    const double k = (t - first) / bar;
    return std::abs(k - std::round(k)) < 1e-6;
}

} // namespace

TEST(SmartDjPlannerTest, QuickBlendIsFourBarsAndSoon) {
    const auto p = planMix(outgoing(), incoming(), request(MixLength::Quick));
    ASSERT_TRUE(p.valid);
    EXPECT_EQ(p.blendBars, 4);
    EXPECT_DOUBLE_EQ(p.blendLengthSeconds, 8.0);
    EXPECT_GE(p.blendStartSeconds, 100.0 + 4.0);
    EXPECT_TRUE(onBar(p.blendStartSeconds, 0.0, 2.0));
    EXPECT_LE(p.blendStartSeconds + p.blendLengthSeconds - 100.0, 60.0);
}

TEST(SmartDjPlannerTest, MediumBlendIsEightBars) {
    const auto p = planMix(outgoing(), incoming(), request(MixLength::Medium));
    ASSERT_TRUE(p.valid);
    EXPECT_EQ(p.blendBars, 8);
    EXPECT_DOUBLE_EQ(p.blendLengthSeconds, 16.0);
    EXPECT_LE(p.blendStartSeconds + p.blendLengthSeconds - 100.0, 120.0);
}

TEST(SmartDjPlannerTest, StartsOnBarBoundaryWithOffsetBeatGrid) {
    // First beat at 0.3 s, position at an awkward time.
    const auto p = planMix(outgoing(101.1, 0.3), incoming(), request(MixLength::Quick));
    ASSERT_TRUE(p.valid);
    EXPECT_TRUE(onBar(p.blendStartSeconds, 0.3, 2.0));
    EXPECT_GE(p.blendStartSeconds, 101.1 + 4.0);
    EXPECT_LT(p.blendStartSeconds, 101.1 + 4.0 + 2.0 + 1e-9); // the next bar, not a later one
}

TEST(SmartDjPlannerTest, LastMinuteTrigger) {
    const auto p = planMix(outgoing(), incoming(), request(MixLength::Medium, MixTrigger::LastMinute));
    ASSERT_TRUE(p.valid);
    EXPECT_DOUBLE_EQ(p.blendStartSeconds, 180.0);
    EXPECT_LE(p.blendStartSeconds + p.blendLengthSeconds, 240.0);
}

TEST(SmartDjPlannerTest, HalfTrigger) {
    const auto p = planMix(outgoing(50.0), incoming(), request(MixLength::Quick, MixTrigger::Half));
    ASSERT_TRUE(p.valid);
    EXPECT_DOUBLE_EQ(p.blendStartSeconds, 120.0);
}

TEST(SmartDjPlannerTest, NeverSchedulesInThePast) {
    // Already past the half: the blend cannot start at 120 s any more.
    const auto p = planMix(outgoing(150.0), incoming(), request(MixLength::Quick, MixTrigger::Half));
    ASSERT_TRUE(p.valid);
    EXPECT_GE(p.blendStartSeconds, 150.0 + 4.0);
    EXPECT_TRUE(onBar(p.blendStartSeconds, 0.0, 2.0));
}

TEST(SmartDjPlannerTest, FullBlendUsesOutroIntroOverlap) {
    const auto p = planMix(outgoing(), incoming(), request(MixLength::Full));
    ASSERT_TRUE(p.valid);
    // Outro is 40 s (20 bars), intro 32 s (16 bars): overlap 16 bars.
    EXPECT_EQ(p.blendBars, 16);
    EXPECT_DOUBLE_EQ(p.blendStartSeconds, 200.0);
    EXPECT_LE(p.blendStartSeconds + p.blendLengthSeconds, 240.0);
}

TEST(SmartDjPlannerTest, FullBlendIsClampedBetween8And32Bars) {
    auto longIn = incoming();
    longIn.introEndSeconds = 190.0;
    auto longOut = outgoing(50.0);
    longOut.outroStartSeconds = 100.0; // 70 bars of outro
    const auto longMix = planMix(longOut, longIn, request(MixLength::Full));
    ASSERT_TRUE(longMix.valid);
    EXPECT_EQ(longMix.blendBars, 32);

    auto shortIn = incoming();
    shortIn.introEndSeconds = 4.0; // 2 bars of intro
    const auto shortMix = planMix(outgoing(), shortIn, request(MixLength::Full));
    ASSERT_TRUE(shortMix.valid);
    EXPECT_EQ(shortMix.blendBars, 8);
}

TEST(SmartDjPlannerTest, FullBlendIsInWholeFourBarSteps) {
    auto in = incoming();
    in.introEndSeconds = 26.0; // 13 bars of intro -> 12 bars
    const auto p = planMix(outgoing(), in, request(MixLength::Full));
    ASSERT_TRUE(p.valid);
    EXPECT_EQ(p.blendBars % 4, 0);
    EXPECT_EQ(p.blendBars, 12);
}

TEST(SmartDjPlannerTest, NeverRunsPastTheEnd) {
    // 15 s left: a medium blend (16 s) cannot fit, so it is shortened.
    const auto p = planMix(outgoing(225.0), incoming(), request(MixLength::Medium));
    ASSERT_TRUE(p.valid);
    EXPECT_LE(p.blendStartSeconds + p.blendLengthSeconds, 240.0 + 1e-9);
    EXPECT_GE(p.blendStartSeconds, 225.0 + 4.0);
    EXPECT_LT(p.blendBars, 8);
    EXPECT_FALSE(p.note.empty());
}

TEST(SmartDjPlannerTest, TooLateIsInvalid) {
    // 2 s left: no room for the 4 s lead time.
    const auto p = planMix(outgoing(238.0), incoming(), request(MixLength::Quick));
    EXPECT_FALSE(p.valid);
    EXPECT_FALSE(p.note.empty());
}

TEST(SmartDjPlannerTest, IncomingStartsAtFirstBeatByDefault) {
    auto in = incoming();
    in.firstBeatSeconds = 0.4;
    const auto p = planMix(outgoing(), in, request(MixLength::Quick));
    ASSERT_TRUE(p.valid);
    EXPECT_DOUBLE_EQ(p.incomingStartSeconds, 0.4);
}

TEST(SmartDjPlannerTest, DropEntryLandsDropAtBlendEnd) {
    auto in = incoming();
    in.dropSeconds = 64.0;
    const auto p = planMix(outgoing(), in, request(MixLength::Quick, MixTrigger::Auto, MixEntry::Drop));
    ASSERT_TRUE(p.valid);
    // 8 s blend at rate 1: start 8 s before the drop, on the file's bar grid.
    EXPECT_DOUBLE_EQ(p.incomingStartSeconds, 56.0);
    EXPECT_TRUE(onBar(p.incomingStartSeconds, 0.0, 2.0));
}

TEST(SmartDjPlannerTest, DropEntryAccountsForRate) {
    auto in = incoming(120.0);
    in.dropSeconds = 64.0;
    auto out = outgoing();
    out.effectiveBpm = 126.0; // incoming plays at rate 1.05
    const auto p = planMix(out, in, request(MixLength::Medium, MixTrigger::Auto, MixEntry::Drop));
    ASSERT_TRUE(p.valid);
    EXPECT_NEAR(p.incomingRate, 1.05, 1e-12);
    const double lengthFile = p.blendLengthSeconds * p.incomingRate;
    // Within half a bar (the grid snap) of "drop minus blend length".
    EXPECT_NEAR(p.incomingStartSeconds, 64.0 - lengthFile, 1.0);
    EXPECT_TRUE(onBar(p.incomingStartSeconds, 0.0, 2.0));
}

TEST(SmartDjPlannerTest, DropEntryFallsBackWhenDropMissingOrTooEarly) {
    auto none = incoming();
    none.dropSeconds.reset();
    const auto a = planMix(outgoing(), none, request(MixLength::Quick, MixTrigger::Auto, MixEntry::Drop));
    ASSERT_TRUE(a.valid);
    EXPECT_DOUBLE_EQ(a.incomingStartSeconds, 0.0);
    EXPECT_FALSE(a.note.empty());

    auto early = incoming();
    early.dropSeconds = 2.0; // before the blend could even start
    const auto b = planMix(outgoing(), early, request(MixLength::Quick, MixTrigger::Auto, MixEntry::Drop));
    ASSERT_TRUE(b.valid);
    EXPECT_GE(b.incomingStartSeconds, 0.0);
    EXPECT_FALSE(b.note.empty());
}

TEST(SmartDjPlannerTest, MiddleEntry) {
    const auto p = planMix(outgoing(), incoming(), request(MixLength::Quick, MixTrigger::Auto, MixEntry::Middle));
    ASSERT_TRUE(p.valid);
    EXPECT_NEAR(p.incomingStartSeconds, 100.0, 2.0);
    EXPECT_TRUE(onBar(p.incomingStartSeconds, 0.0, 2.0));
}

TEST(SmartDjPlannerTest, IncomingIsNotStartedTooCloseToItsEnd) {
    auto in = incoming();
    in.durationSeconds = 120.0;
    auto out = outgoing(50.0);
    // Middle of a 120 s file is 60 s; a 16 s blend still fits, so no move...
    const auto fits = planMix(out, in, request(MixLength::Medium, MixTrigger::Auto, MixEntry::Middle));
    ASSERT_TRUE(fits.valid);
    EXPECT_LE(fits.incomingStartSeconds + fits.blendLengthSeconds, 120.0 + 1e-9);
    // ...but a very short incoming song must be moved earlier to fit.
    in.durationSeconds = 10.0;
    const auto tiny = planMix(out, in, request(MixLength::Medium, MixTrigger::Auto, MixEntry::Middle));
    ASSERT_TRUE(tiny.valid);
    EXPECT_GE(tiny.incomingStartSeconds, 0.0);
}

TEST(SmartDjPlannerTest, RateFromTempoMatch) {
    const auto p = planMix(outgoing(), incoming(114.0), request(MixLength::Quick));
    ASSERT_TRUE(p.valid);
    EXPECT_TRUE(p.syncWithinLimit);
    EXPECT_NEAR(p.incomingRate, 120.0 / 114.0, 1e-12);
}

TEST(SmartDjPlannerTest, TempoGapTooLargeSkipsSync) {
    const auto p = planMix(outgoing(), incoming(140.0), request(MixLength::Quick));
    ASSERT_TRUE(p.valid);
    EXPECT_FALSE(p.syncWithinLimit);
    EXPECT_DOUBLE_EQ(p.incomingRate, 1.0);
    EXPECT_FALSE(p.note.empty());
}

TEST(SmartDjPlannerTest, DoubleTimeIncomingKeepsSmallRate) {
    // 60 BPM file into a 120 BPM mix: read as double time, rate 1.0.
    const auto p = planMix(outgoing(), incoming(60.0), request(MixLength::Quick));
    ASSERT_TRUE(p.valid);
    EXPECT_TRUE(p.syncWithinLimit);
    EXPECT_NEAR(p.incomingRate, 1.0, 1e-12);
}

TEST(SmartDjPlannerTest, InvalidInputs) {
    auto badOut = outgoing();
    badOut.effectiveBpm = 0.0;
    EXPECT_FALSE(planMix(badOut, incoming(), request(MixLength::Quick)).valid);

    auto badIn = incoming();
    badIn.bpm = 0.0;
    EXPECT_FALSE(planMix(outgoing(), badIn, request(MixLength::Quick)).valid);

    EXPECT_FALSE(planMix(outgoing(-1.0), incoming(), request(MixLength::Quick)).valid);
    EXPECT_FALSE(planMix(outgoing(240.0), incoming(), request(MixLength::Quick)).valid);
}
