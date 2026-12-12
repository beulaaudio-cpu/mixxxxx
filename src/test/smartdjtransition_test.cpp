// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <QFile>

#include "library/autodj/smartdjtransition.h"
#include "test/mixxxtest.h"

using namespace smartdj;

namespace {

// A song of `bars` bars. Bars in [beatFrom, beatTo) are beat-only (bass and
// drums, no melody), all the others are full (strong mids).
BarFeatures makeSong(int bars, int beatFrom, int beatTo) {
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
        r[kLoudMax] = 0.7f;
        r[kBandLow] = beat ? 0.7f : 0.3f;
        r[kBandMid] = beat ? 0.2f : 0.5f;
        r[kBandHigh] = 0.1f;
        r[kZeroCross] = beat ? 0.04f : 0.09f;
        r[kOnset] = 0.5f;
        r[kTilt] = 0.1f;
    }
    return f;
}

TransitionInput makeInput(const BarFeatures& a, const BarFeatures& b) {
    TransitionInput in;
    in.outgoingFeatures = a;
    in.incomingFeatures = b;
    in.outgoing = analyzeShape(a);
    in.incoming = analyzeShape(b);
    in.outgoingBpm = 120.0; // 2 s per bar
    in.incomingBpm = 121.0;
    in.positionSeconds = 50.0;
    in.durationFileSeconds = a.bars * a.barSeconds;
    return in;
}

} // namespace

TEST(SmartDjTransitionTest, HearsTheBeatOnlyBars) {
    const SongShape s = analyzeShape(makeSong(64, 20, 32));
    ASSERT_TRUE(s.valid());
    EXPECT_GT(s.beatOnly[25], 0.7f);
    EXPECT_LT(s.beatOnly[10], 0.52f); // an ordinary bar sits at the song median
    const auto w = findBeatLoops(s, 4, 0, 64);
    ASSERT_FALSE(w.empty());
    EXPECT_GE(w.front().startBar, 20);
    EXPECT_LE(w.front().startBar, 28);
}

TEST(SmartDjTransitionTest, NoBeatOnlyBarsMeansNoLoops) {
    const SongShape s = analyzeShape(makeSong(64, 0, 0));
    EXPECT_TRUE(findBeatLoops(s, 4, 0, 64).empty());
}

TEST(SmartDjTransitionTest, EvaluatesCurvesLinearly) {
    std::vector<ControlTrack> t(1);
    t[0].control = Control::AVol;
    t[0].keys = {{0.0, 1.0}, {4.0, 0.0}};
    EXPECT_DOUBLE_EQ(evaluate(t, Control::AVol, -1.0), 1.0);
    EXPECT_DOUBLE_EQ(evaluate(t, Control::AVol, 2.0), 0.5);
    EXPECT_DOUBLE_EQ(evaluate(t, Control::AVol, 9.0), 0.0);
    EXPECT_DOUBLE_EQ(evaluate(t, Control::BVol, 1.0), 1.0);   // untouched: rest value
    EXPECT_DOUBLE_EQ(evaluate(t, Control::AFilter, 1.0), 0.5);
}

TEST(SmartDjTransitionTest, LoopsAreUsedWhereBothSongsHaveBeatSections) {
    auto in = makeInput(makeSong(80, 30, 44), makeSong(80, 0, 12));
    in.length = MixLength::Medium;
    in.force = Technique::DoubleLoop;
    const TransitionPlan p = planTransition(in);
    ASSERT_TRUE(p.valid) << p.note;
    EXPECT_EQ(p.technique, Technique::DoubleLoop);
    EXPECT_TRUE(p.sync);
    // the old song's loop starts inside its beat-only section, on a bar line
    const double startBar = (p.startPlaybackSeconds - 0.5) / 2.0;
    EXPECT_GE(startBar, 30.0 - 1e-6);
    EXPECT_NEAR(startBar, std::round(startBar), 1e-6);
    bool loopA = false, loopB = false, release = false;
    for (const ScriptEvent& e : p.events) {
        loopA |= e.type == EventType::LoopA;
        loopB |= e.type == EventType::LoopB;
        release |= e.type == EventType::LoopOffB;
    }
    EXPECT_TRUE(loopA && loopB && release);
    // bass is never on both songs at full level at the same time
    for (double b = 0.0; b <= p.totalBars; b += 0.25) {
        EXPECT_LE(evaluate(p.tracks, Control::ALow, b) + evaluate(p.tracks, Control::BLow, b), 1.3) << b;
    }
}

TEST(SmartDjTransitionTest, EveryTechniqueCanBePlanned) {
    for (int t = 0; t < static_cast<int>(Technique::Taught); ++t) { // Taught needs recorded mixes
        auto in = makeInput(makeSong(100, 30, 44), makeSong(100, 0, 12));
        in.force = static_cast<Technique>(t);
        const TransitionPlan p = planTransition(in);
        ASSERT_TRUE(p.valid) << techniqueName(in.force.value()) << ": " << p.note;
        EXPECT_GE(p.startPlaybackSeconds, in.positionSeconds + in.minLeadSeconds - 1e-6);
        EXPECT_GE(p.incomingStartSeconds, 0.0);
        bool stops = false;
        for (const ScriptEvent& e : p.events) {
            stops |= e.type == EventType::StopA;
            EXPECT_LE(e.bar, p.totalBars + 1e-9);
        }
        EXPECT_TRUE(stops);
    }
}

TEST(SmartDjTransitionTest, NoBeatSectionsFallsBackToOtherTechniques) {
    auto in = makeInput(makeSong(80, 0, 0), makeSong(80, 0, 0));
    const TransitionPlan p = planTransition(in);
    ASSERT_TRUE(p.valid) << p.note;
    EXPECT_NE(p.technique, Technique::DoubleLoop);
    EXPECT_NE(p.technique, Technique::LoopBridge);
}

TEST(SmartDjTransitionTest, FarApartTemposDoNotSyncAndAvoidBeatTechniques) {
    auto in = makeInput(makeSong(80, 30, 44), makeSong(80, 0, 12));
    in.incomingBpm = 160.0;
    const TransitionPlan p = planTransition(in);
    ASSERT_TRUE(p.valid) << p.note;
    EXPECT_FALSE(p.sync);
    EXPECT_TRUE(p.technique == Technique::SpectralFade || p.technique == Technique::EchoCut);
}

TEST(SmartDjTransitionTest, VarietyAvoidsTheLastTechnique) {
    auto in = makeInput(makeSong(100, 30, 44), makeSong(100, 0, 12));
    const TransitionPlan first = planTransition(in);
    ASSERT_TRUE(first.valid);
    in.avoid = first.technique;
    EXPECT_NE(planTransition(in).technique, first.technique);
}

TEST(SmartDjTransitionTest, ALearnedJudgeSteersTheEntryPoint) {
    auto in = makeInput(makeSong(100, 30, 44), makeSong(100, 0, 12));
    in.force = Technique::BassSwapBlend;
    in.pairScore = [](int, int bBar) { return bBar == 16 + 8 ? 1.0f : 0.0f; }; // join = entry + 8 bars
    const TransitionPlan p = planTransition(in);
    ASSERT_TRUE(p.valid);
    EXPECT_NEAR(p.incomingStartSeconds, 0.5 + 16 * 2.0, 1e-6);
}

TEST(SmartDjTransitionTest, ShortSongsAndMissingFeaturesAreRefused) {
    auto in = makeInput(makeSong(100, 30, 44), makeSong(100, 0, 12));
    in.incomingFeatures.valid = false;
    EXPECT_FALSE(planTransition(in).valid);
    EXPECT_FALSE(analyzeShape(makeSong(4, 0, 2)).valid());
}

// The trained TransitionNet. The sample song was one of its training songs, so
// this proves the chain (analyzer file -> Python model -> C++), not the quality.
class SmartDjTransitionModelTest : public MixxxTest {};

TEST_F(SmartDjTransitionModelTest, RealContinuationScoresHigherThanAMismatchedJoin) {
    QFile mf(config()->getResourcePath() + QStringLiteral("smartdj/transition.sdjm"));
    ASSERT_TRUE(mf.open(QIODevice::ReadOnly)) << "res/smartdj/transition.sdjm is missing";
    const QByteArray mb = mf.readAll();
    std::string error;
    auto model = nn::Model::parse(reinterpret_cast<const std::uint8_t*>(mb.constData()), mb.size(), &error);
    ASSERT_TRUE(model.has_value()) << error;
    ASSERT_TRUE(modelFitsTransition(*model));
    EXPECT_LT(model->parameterCount(), 5000u); // tiny: runs on a very low-end PC

    QFile ff(getTestDir().filePath(QStringLiteral("smartdj-test-data/sample_song.sdjf")));
    ASSERT_TRUE(ff.open(QIODevice::ReadOnly));
    const QByteArray fb = ff.readAll();
    FeatureFile file;
    ASSERT_TRUE(parseFeatureFile(reinterpret_cast<const std::uint8_t*>(fb.constData()), fb.size(), &file, &error));
    const BarFeatures& f = file.features;
    ASSERT_GT(f.bars, 60);
    float real = 0.0f, mismatch = 0.0f;
    int n = 0;
    for (int t = 8; t + 4 <= f.bars - 40; t += 4, ++n) {
        real += transitionFit(*model, f, t, f, t);         
        mismatch += transitionFit(*model, f, t, f, t + 36);      // a join from mismatch away
    }
    ASSERT_GT(n, 4);
    EXPECT_GT(real / n, mismatch / n);
}

TEST(SmartDjTransitionTest, WithoutAModelTheFitIsNeutral) {
    const BarFeatures f = makeSong(40, 0, 0);
    EXPECT_FLOAT_EQ(transitionFit(nn::Model(), f, 10, f, 10), 0.5f);
}

TEST(SmartDjTransitionTest, WaveformCuesMarkTheBeatSectionsNotAStructure) {
    CueAnalysis rules;
    rules.valid = true;
    rules.cues = {{kCueStart, "Start", 0.5, 0}, {kCueDrop, "Drop", 40.0, 0}, {kCueEnd, "End", 190.0, 0}};
    const CueAnalysis a = waveformCues(rules, makeSong(100, 30, 44));
    const auto find = [&](int n) -> const CueSuggestion* {
        for (const auto& c : a.cues) {
            if (c.hotcueNumber == n) {
                return &c;
            }
        }
        return nullptr;
    };
    ASSERT_NE(find(kCueDrop), nullptr);
    EXPECT_EQ(find(kCueDrop)->label, "Beat in");
    EXPECT_GE(find(kCueDrop)->positionSeconds, 0.5 + 30 * 2.0 - 1e-6); // inside the beat-only section
    EXPECT_EQ(find(kCueStart)->label, "Start");                          // rules' cues stay
    EXPECT_EQ(find(kCueEnd)->label, "End");
    for (size_t i = 1; i < a.cues.size(); ++i) {
        EXPECT_LT(a.cues[i - 1].hotcueNumber, a.cues[i].hotcueNumber);
    }
    // a song the waveform cannot read keeps the rules' cues
    const CueAnalysis same = waveformCues(rules, BarFeatures());
    EXPECT_EQ(same.cues.size(), rules.cues.size());
}

TEST(SmartDjTransitionTest, FindsTheBarStartFromTheKickAccent) {
    // 120 BPM: a beat every 0.5 s, hops of 50 ms. The hardest kick is beat 2 of each 4.
    std::vector<HopFeatures> hops(2400);
    for (auto& h : hops) {
        h.low = 0.1f;
    }
    for (int i = 0; i < 230; ++i) {
        const size_t hop = static_cast<size_t>((0.2 + i * 0.5) / 0.05);
        hops[hop].low = (i % 4 == 2) ? 1.0f : 0.6f;
    }
    EXPECT_EQ(estimateDownbeatOffset(hops, 0.05, 0.2, 120.0), 2);
    // no accent at all: keep the first beat
    for (auto& h : hops) {
        h.low = 0.5f;
    }
    EXPECT_EQ(estimateDownbeatOffset(hops, 0.05, 0.2, 120.0), 0);
    EXPECT_EQ(estimateDownbeatOffset({}, 0.05, 0.0, 120.0), 0);
}

TEST(SmartDjTransitionTest, StemTechniquesNeedStemsOnBothSongs) {
    auto in = makeInput(makeSong(100, 30, 44), makeSong(100, 0, 12));
    in.force = Technique::StemBridge;
    EXPECT_FALSE(planTransition(in).valid); // plain files: no stems to mute
    in.outgoingStems = true;
    in.incomingStems = false;
    EXPECT_FALSE(planTransition(in).valid);
    in.incomingStems = true;
    const TransitionPlan p = planTransition(in);
    ASSERT_TRUE(p.valid) << p.note;
    EXPECT_EQ(p.technique, Technique::StemBridge);
    // the playing song loses its vocals and melody, but keeps the drums for the loop
    EXPECT_LT(evaluate(p.tracks, Control::AVocal, 1.0), 0.1);
    EXPECT_LT(evaluate(p.tracks, Control::AMelody, 1.5), 0.1);
    EXPECT_GT(evaluate(p.tracks, Control::ADrums, 1.0), 0.9);
    // the new song waits with every stem muted until the downbeat
    EXPECT_LT(evaluate(p.tracks, Control::BVocal, 1.0), 0.1);
    EXPECT_GT(evaluate(p.tracks, Control::BVocal, p.totalBars), 0.9);
}

TEST(SmartDjTransitionTest, AcapellaSwapPutsTheNewVocalsOverTheOldInstrumental) {
    BarFeatures a = makeSong(100, 30, 44), b = makeSong(100, 0, 12);
    auto in = makeInput(a, b);
    std::vector<float> vocal(100, 0.0f);
    for (int i = 10; i < 60; ++i) {
        vocal[i] = 0.9f; // the new song sings from bar 10 to 60
    }
    in.incoming = analyzeShape(b, &vocal);
    in.outgoingStems = in.incomingStems = true;
    in.force = Technique::AcapellaSwap;
    const TransitionPlan p = planTransition(in);
    ASSERT_TRUE(p.valid) << p.note;
    const double enterBar = (p.incomingStartSeconds - 0.5) / 2.0;
    EXPECT_GE(enterBar, 8.0); // starts where there is singing to bring in
    EXPECT_LT(evaluate(p.tracks, Control::AVocal, 2.0), 0.1);   // old vocals gone
    EXPECT_GT(evaluate(p.tracks, Control::BVocal, 2.0), 0.9);   // new vocals in
    EXPECT_LT(evaluate(p.tracks, Control::BDrums, 2.0), 0.1);   // new drums not yet
    EXPECT_GT(evaluate(p.tracks, Control::BDrums, p.totalBars), 0.9);
}

TEST(SmartDjTransitionTest, VocalStemKeepsSingingBarsOutOfLoops) {
    const BarFeatures f = makeSong(64, 20, 40);
    std::vector<float> vocal(64, 0.0f);
    for (int i = 20; i < 30; ++i) {
        vocal[i] = 1.0f; // someone sings over the first half of the beat section
    }
    const SongShape plain = analyzeShape(f);
    const SongShape withVocal = analyzeShape(f, &vocal);
    EXPECT_GT(plain.beatOnly[25], 0.7f);
    EXPECT_LT(withVocal.beatOnly[25], 0.3f);
    const auto w = findBeatLoops(withVocal, 4, 0, 64);
    ASSERT_FALSE(w.empty());
    EXPECT_GE(w.front().startBar, 30); // the loop is taken from the vocal-free half
}
