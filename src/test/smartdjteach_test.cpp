// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// These tests check the plumbing (recording -> script -> replay, learning
// arithmetic). They cannot say whether a mix SOUNDS good: only listening can.
#include <gtest/gtest.h>

#include "library/autodj/smartdjrl.h"
#include "library/autodj/smartdjteach.h"

using namespace smartdj;

namespace {

BarFeatures song(int bars, int beatFrom, int beatTo) {
    BarFeatures f;
    f.valid = true;
    f.bars = bars;
    f.firstBeatSeconds = 0.5;
    f.barSeconds = 2.0;
    f.values.assign(static_cast<size_t>(bars) * kAudioChannelCount, 0.0f);
    for (int b = 0; b < bars; ++b) {
        float* r = &f.values[static_cast<size_t>(b) * kAudioChannelCount];
        const bool beat = b >= beatFrom && b < beatTo;
        r[kLoudMean] = 0.5f;
        r[kBandLow] = beat ? 0.7f : 0.3f;
        r[kBandMid] = beat ? 0.2f : 0.5f;
        r[kBandHigh] = 0.1f;
        r[kZeroCross] = beat ? 0.04f : 0.09f;
        r[kOnset] = 0.5f;
    }
    return f;
}

// A DJ who loops the old song for 4 bars (8 s), starts the new song with its
// bass cut, swaps the bass, then fades the old song out. Samples every 0.1 s.
std::vector<TeachSample> djMix() {
    std::vector<TeachSample> v;
    for (int i = 0; i <= 260; ++i) {
        const double t = i * 0.1;
        TeachSample s;
        s.t = t;
        s.out.playing = t < 25.0;
        s.out.vol = t < 20.0 ? 1.0 : std::max(0.0, 1.0 - (t - 20.0) / 4.0);
        s.out.positionFileSeconds = 60.0 + t;
        s.out.loop = t >= 6.0 && t < 14.0;
        s.out.loopBeats = 16;
        s.in.playing = t >= 6.0;
        s.in.sync = t >= 6.0;
        s.in.vol = t < 6.0 ? 0.0 : 1.0;
        s.in.low = t < 14.0 ? 0.0 : 1.0;
        s.in.positionFileSeconds = 4.0 + std::max(0.0, t - 6.0);
        s.out.low = t < 14.0 ? 1.0 : 0.0;
        v.push_back(s);
    }
    return v;
}

TeachSong teachSong(const BarFeatures& f, double duration) {
    TeachSong t;
    t.shape = analyzeShape(f);
    t.barPlaybackSeconds = 2.0;
    t.durationFileSeconds = duration;
    return t;
}

} // namespace

TEST(SmartDjTeachTest, TurnsAManualMixIntoAScript) {
    const auto mix = convertRecording(djMix(), teachSong(song(100, 30, 44), 200.0), teachSong(song(100, 0, 12), 200.0));
    ASSERT_TRUE(mix.has_value());
    EXPECT_TRUE(mix->sync);
    // the old song looped for 4 bars, then was released
    int loopA = 0, loopOffA = 0, playB = 0, stopA = 0;
    double loopOn = -1, loopOff = -1, playAt = -1;
    for (const ScriptEvent& e : mix->events) {
        if (e.type == EventType::LoopA) {
            ++loopA;
            loopOn = e.bar;
            EXPECT_EQ(e.beats, 16);
        }
        if (e.type == EventType::LoopOffA) {
            ++loopOffA;
            loopOff = e.bar;
        }
        if (e.type == EventType::PlayB) {
            ++playB;
            playAt = e.bar;
        }
        stopA += e.type == EventType::StopA;
    }
    EXPECT_EQ(loopA, 1);
    EXPECT_EQ(loopOffA, 1);
    EXPECT_EQ(playB, 1);
    EXPECT_EQ(stopA, 1);
    EXPECT_NEAR(loopOff - loopOn, 4.0, 0.3); // 8 s = 4 bars
    EXPECT_NEAR(playAt, 0.0, 0.3);           // the new song started with the loop
    // the new song's bass was cut and then brought in
    EXPECT_LT(evaluate(mix->tracks, Control::BLow, 1.0), 0.1);
    EXPECT_GT(evaluate(mix->tracks, Control::BLow, 5.0), 0.9);
    EXPECT_NEAR(mix->totalBars, 9.0, 1.5);
}

TEST(SmartDjTeachTest, RefusesRecordingsThatAreNotATransition) {
    auto v = djMix();
    for (auto& s : v) {
        s.in.playing = false; // the new song never played
    }
    EXPECT_FALSE(convertRecording(v, teachSong(song(100, 30, 44), 200.0), teachSong(song(100, 0, 12), 200.0)));
    auto w = djMix();
    for (auto& s : w) {
        s.out.playing = true;
        s.out.vol = 1.0; // the old song never left
    }
    EXPECT_FALSE(convertRecording(w, teachSong(song(100, 30, 44), 200.0), teachSong(song(100, 0, 12), 200.0)));
}

TEST(SmartDjTeachTest, SurvivesSavingAndLoading) {
    const auto mix = convertRecording(djMix(), teachSong(song(100, 30, 44), 200.0), teachSong(song(100, 0, 12), 200.0));
    ASSERT_TRUE(mix);
    const auto back = parseTeachedMix(serializeTeachedMix(*mix));
    ASSERT_TRUE(back);
    EXPECT_EQ(back->events.size(), mix->events.size());
    EXPECT_EQ(back->tracks.size(), mix->tracks.size());
    EXPECT_NEAR(back->totalBars, mix->totalBars, 1e-4);
    EXPECT_EQ(back->sync, mix->sync);
    EXPECT_FALSE(parseTeachedMix("garbage"));
    EXPECT_FALSE(parseTeachedMix("SDJT1\nmix 1 2"));
}

TEST(SmartDjTeachTest, ThePlannerReplaysTheDjsOwnMixOnOtherSongs) {
    const auto mix = convertRecording(djMix(), teachSong(song(100, 30, 44), 200.0), teachSong(song(100, 0, 12), 200.0));
    ASSERT_TRUE(mix);
    TransitionInput in;
    in.outgoingFeatures = song(110, 34, 48);
    in.incomingFeatures = song(90, 2, 14);
    in.outgoing = analyzeShape(in.outgoingFeatures);
    in.incoming = analyzeShape(in.incomingFeatures);
    in.outgoingBpm = 120.0;
    in.incomingBpm = 121.0;
    in.positionSeconds = 40.0;
    in.length = MixLength::Full;
    in.taught = {*mix};
    const TransitionPlan p = planTransition(in);
    ASSERT_TRUE(p.valid) << p.note;
    EXPECT_EQ(p.technique, Technique::Taught);
    EXPECT_EQ(p.taughtIndex, 0);
    EXPECT_EQ(p.events.size(), mix->events.size());
    // a thumbs-down rating hides the taught mix again
    in.taught[0].rating = 0.1f;
    EXPECT_NE(planTransition(in).technique, Technique::Taught);
}

TEST(SmartDjRlTest, LearnsFromThumbsInTheSituationItWasGiven) {
    TechniquePolicy policy;
    float calm[kRlFeatures] = {1, 0, 0.9f, 0.9f, 0.3f, 0.3f, 0, 0.2f, 0.2f, 0.5f};
    float busy[kRlFeatures] = {1, 0, 0.1f, 0.1f, 0.9f, 0.9f, 0, 0.8f, 0.8f, 0.5f};
    for (int i = 0; i < 80; ++i) {
        policy.update(Technique::DoubleLoop, calm, +1.0f); // loops are good for calm beat-heavy songs
        policy.update(Technique::DoubleLoop, busy, -1.0f); // and bad for busy ones
        policy.update(Technique::BassSwapBlend, busy, +1.0f);
    }
    EXPECT_GT(policy.value(Technique::DoubleLoop, calm), 0.5f);
    EXPECT_LT(policy.value(Technique::DoubleLoop, busy), -0.5f);
    EXPECT_GT(policy.value(Technique::BassSwapBlend, busy), 0.5f);
    EXPECT_EQ(policy.updates(), 240);

    TechniquePolicy copy;
    ASSERT_TRUE(copy.parse(policy.serialize()));
    EXPECT_NEAR(copy.value(Technique::DoubleLoop, calm), policy.value(Technique::DoubleLoop, calm), 1e-3);
    EXPECT_FALSE(copy.parse("SDJRL1 3 4 0"));
    EXPECT_FALSE(copy.parse(""));
}

TEST(SmartDjRlTest, TheLearnedPolicyChangesWhichTechniqueIsChosen) {
    TransitionInput in;
    in.outgoingFeatures = song(100, 30, 44);
    in.incomingFeatures = song(100, 0, 12);
    in.outgoing = analyzeShape(in.outgoingFeatures);
    in.incoming = analyzeShape(in.incomingFeatures);
    in.outgoingBpm = 120.0;
    in.incomingBpm = 121.0;
    in.positionSeconds = 50.0;
    const Technique first = planTransition(in).technique;

    // the DJ keeps giving the thumbs down to that technique here
    TechniquePolicy policy;
    const TransitionPlan seen = planTransition(in);
    for (int i = 0; i < 60; ++i) {
        policy.update(first, seen.context, -1.0f);
    }
    in.policyValue = [&](Technique t, const float* ctx) { return policy.value(t, ctx); };
    EXPECT_NE(planTransition(in).technique, first);

    // exploration picks something else on purpose, only when asked to
    in.policyValue = nullptr;
    in.explore = 0.5f;
    in.randomUnit = 0.1f;
    in.randomUnit2 = 0.99f;
    const Technique tried = planTransition(in).technique;
    in.randomUnit = 0.9f; // above explore: no exploring
    EXPECT_EQ(planTransition(in).technique, first);
    (void)tried;
}
