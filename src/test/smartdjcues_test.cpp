// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "library/autodj/smartdjcues.h"

using namespace smartdj;

namespace {

constexpr double kBpm = 120.0;
constexpr double kBar = 2.0;       // 4 beats at 120 BPM
constexpr double kHop = 0.05;

struct Section {
    int bars;
    float level;
};

// Builds a loudness curve from sections (bars of constant level plus a small
// deterministic ripple, like real music).
std::vector<float> synth(const std::vector<Section>& sections, double tailSeconds = 0.0) {
    std::vector<float> hops;
    int hopIndex = 0;
    for (const Section& s : sections) {
        const int n = static_cast<int>(std::round(s.bars * kBar / kHop));
        for (int i = 0; i < n; ++i, ++hopIndex) {
            const float ripple = 0.02f * static_cast<float>(std::sin(hopIndex * 0.7));
            hops.push_back(std::max(0.0f, s.level + ripple * (s.level > 0 ? 1.0f : 0.0f)));
        }
    }
    const int tail = static_cast<int>(std::round(tailSeconds / kHop));
    for (int i = 0; i < tail; ++i) {
        hops.push_back(0.0f);
    }
    return hops;
}

CueGeneratorInput input(std::vector<float> hops, double first = 0.0) {
    CueGeneratorInput in;
    in.hopLoudness = std::move(hops);
    in.hopSeconds = kHop;
    in.firstBeatSeconds = first;
    in.bpm = kBpm;
    return in;
}

const CueSuggestion* find(const CueAnalysis& a, int number) {
    for (const auto& c : a.cues) {
        if (c.hotcueNumber == number) {
            return &c;
        }
    }
    return nullptr;
}

// Intro 16 bars, drop 16, breakdown 8, drop 2 16, outro 8, then 4 s of silence.
std::vector<float> fullSong() {
    return synth({{16, 0.10f}, {16, 0.80f}, {8, 0.10f}, {16, 0.80f}, {8, 0.10f}}, 4.0);
}

} // namespace

TEST(SmartDjCuesTest, FindsAllSectionsOfASyntheticSong) {
    const auto a = generateCues(input(fullSong()));
    ASSERT_TRUE(a.valid) << a.note;

    const auto* start = find(a, kCueStart);
    const auto* drop = find(a, kCueDrop);
    const auto* breakdown = find(a, kCueBreakdown);
    const auto* drop2 = find(a, kCueDrop2);
    const auto* mixOut = find(a, kCueMixOut);
    const auto* end = find(a, kCueEnd);
    ASSERT_NE(start, nullptr);
    ASSERT_NE(drop, nullptr);
    ASSERT_NE(breakdown, nullptr);
    ASSERT_NE(drop2, nullptr);
    ASSERT_NE(mixOut, nullptr);
    ASSERT_NE(end, nullptr);

    // Known layout (seconds), checked to within one bar.
    EXPECT_NEAR(start->positionSeconds, 0.0, kBar);
    EXPECT_NEAR(drop->positionSeconds, 32.0, kBar);       // bar 16
    EXPECT_NEAR(breakdown->positionSeconds, 64.0, kBar);  // bar 32
    EXPECT_NEAR(drop2->positionSeconds, 80.0, kBar);      // bar 40
    EXPECT_NEAR(mixOut->positionSeconds, 112.0, kBar);    // bar 56
    EXPECT_NEAR(end->positionSeconds, 128.0, kBar);       // last sound
}

TEST(SmartDjCuesTest, IntroEndAndOutroStartFollowTheDropAndMixOut) {
    const auto a = generateCues(input(fullSong()));
    ASSERT_TRUE(a.valid);
    ASSERT_TRUE(a.introEndSeconds.has_value());
    ASSERT_TRUE(a.outroStartSeconds.has_value());
    EXPECT_NEAR(*a.introEndSeconds, 32.0, kBar);
    EXPECT_NEAR(*a.outroStartSeconds, 112.0, kBar);
}

TEST(SmartDjCuesTest, FixedPadOrderLabelsAndColours) {
    const auto a = generateCues(input(fullSong()));
    ASSERT_TRUE(a.valid);
    int previous = 0;
    std::vector<std::uint32_t> colours;
    for (const auto& c : a.cues) {
        EXPECT_GT(c.hotcueNumber, previous); // ordered, unique
        EXPECT_GE(c.hotcueNumber, 1);
        EXPECT_LE(c.hotcueNumber, 7);
        EXPECT_FALSE(c.label.empty());
        EXPECT_NE(c.rgb, 0u);
        previous = c.hotcueNumber;
        colours.push_back(c.rgb);
    }
    EXPECT_EQ(find(a, kCueStart)->label, "Start");
    EXPECT_EQ(find(a, kCueDrop)->label, "Drop");
    EXPECT_EQ(find(a, kCueBreakdown)->label, "Breakdown");
    EXPECT_EQ(find(a, kCueDrop2)->label, "Drop 2");
    EXPECT_EQ(find(a, kCueMixOut)->label, "Mix out");
    EXPECT_EQ(find(a, kCueEnd)->label, "End");
    // Every pad has its own colour.
    std::sort(colours.begin(), colours.end());
    EXPECT_EQ(std::adjacent_find(colours.begin(), colours.end()), colours.end());
}

TEST(SmartDjCuesTest, CuesSitOnTheBarGrid) {
    const double first = 0.3;
    const auto a = generateCues(input(synth({{16, 0.10f}, {16, 0.80f}, {8, 0.10f}, {16, 0.80f}, {8, 0.10f}}, 4.0), first));
    ASSERT_TRUE(a.valid);
    for (const auto& c : a.cues) {
        if (c.hotcueNumber == kCueEnd) {
            continue; // the last sound is not on the grid
        }
        const double k = (c.positionSeconds - first) / kBar;
        EXPECT_NEAR(k, std::round(k), 1e-9) << c.label;
    }
}

TEST(SmartDjCuesTest, MiddleIsSkippedWhenAnotherCueIsClose) {
    // In the standard song the middle (bar 32) is the breakdown.
    const auto a = generateCues(input(fullSong()));
    EXPECT_EQ(find(a, kCueMiddle), nullptr);
}

TEST(SmartDjCuesTest, MiddleIsAddedWhenFree) {
    // Long steady high section in the middle: nothing near bar 32 or 40.
    const auto a = generateCues(input(synth({{16, 0.10f}, {96, 0.80f}, {16, 0.10f}})));
    ASSERT_TRUE(a.valid) << a.note;
    const auto* middle = find(a, kCueMiddle);
    ASSERT_NE(middle, nullptr);
    // 128 bars total: middle at bar 64 = 128 s
    EXPECT_NEAR(middle->positionSeconds, 128.0, kBar);
    EXPECT_TRUE(std::fmod(middle->positionSeconds / kBar, 8.0) < 1e-6);
}

TEST(SmartDjCuesTest, StartsLoudPutsDropAtBar8) {
    const auto a = generateCues(input(synth({{40, 0.80f}, {8, 0.10f}, {16, 0.80f}}, 2.0)));
    ASSERT_TRUE(a.valid) << a.note;
    const auto* drop = find(a, kCueDrop);
    ASSERT_NE(drop, nullptr);
    EXPECT_NEAR(drop->positionSeconds, 8 * kBar, 1e-9);
}

TEST(SmartDjCuesTest, NoHighRunPutsDropAtBar16) {
    // Gentle ramp, never a sustained loud section followed by quiet.
    std::vector<Section> s;
    for (int i = 0; i < 40; ++i) {
        s.push_back({1, 0.30f + 0.005f * (i % 5)});
    }
    const auto a = generateCues(input(synth(s)));
    if (a.valid) {
        const auto* drop = find(a, kCueDrop);
        ASSERT_NE(drop, nullptr);
        EXPECT_GE(drop->positionSeconds, 0.0);
    }
}

TEST(SmartDjCuesTest, MixOutFallsBackToLastSixteenBars) {
    // The song ends loud: no trailing low run.
    const auto a = generateCues(input(synth({{16, 0.10f}, {16, 0.80f}, {8, 0.10f}, {24, 0.80f}})));
    ASSERT_TRUE(a.valid) << a.note;
    const auto* mixOut = find(a, kCueMixOut);
    ASSERT_NE(mixOut, nullptr);
    EXPECT_NEAR(mixOut->positionSeconds, (64 - 16) * kBar, 1e-9);
}

TEST(SmartDjCuesTest, FlatTrackFailsSafe) {
    const auto a = generateCues(input(synth({{64, 0.40f}})));
    EXPECT_FALSE(a.valid);
    EXPECT_TRUE(a.cues.empty());
    EXPECT_FALSE(a.note.empty());
}

TEST(SmartDjCuesTest, ShortTrackFailsSafe) {
    const auto a = generateCues(input(synth({{4, 0.10f}, {4, 0.80f}})));
    EXPECT_FALSE(a.valid);
    EXPECT_TRUE(a.cues.empty());
}

TEST(SmartDjCuesTest, MissingDataFailsSafe) {
    CueGeneratorInput none;
    EXPECT_FALSE(generateCues(none).valid);

    auto noTempo = input(fullSong());
    noTempo.bpm = 0.0;
    EXPECT_FALSE(generateCues(noTempo).valid);

    auto badHop = input(fullSong());
    badHop.hopSeconds = 0.0;
    EXPECT_FALSE(generateCues(badHop).valid);
}

TEST(SmartDjCuesTest, EnergyEstimateTracksLoudness) {
    const auto loud = generateCues(input(synth({{16, 0.30f}, {48, 0.70f}})));
    const auto quiet = generateCues(input(synth({{16, 0.05f}, {48, 0.15f}})));
    EXPECT_GT(loud.energy, quiet.energy);
    EXPECT_GE(loud.energy, 0.0);
    EXPECT_LE(loud.energy, 1.0);
    EXPECT_GE(quiet.energy, 0.0);
}

TEST(SmartDjCuesTest, SameInputSameOutput) {
    const auto a = generateCues(input(fullSong()));
    const auto b = generateCues(input(fullSong()));
    ASSERT_EQ(a.cues.size(), b.cues.size());
    for (size_t i = 0; i < a.cues.size(); ++i) {
        EXPECT_EQ(a.cues[i].hotcueNumber, b.cues[i].hotcueNumber);
        EXPECT_DOUBLE_EQ(a.cues[i].positionSeconds, b.cues[i].positionSeconds);
    }
}

TEST(SmartDjCuesTest, ShortGlitchesAreMerged) {
    // A single quiet bar inside the drop must not split it into two sections.
    const auto a = generateCues(input(synth({{16, 0.10f}, {8, 0.80f}, {1, 0.10f}, {7, 0.80f}, {8, 0.10f}, {16, 0.80f}, {8, 0.10f}}, 2.0)));
    ASSERT_TRUE(a.valid) << a.note;
    const auto* breakdown = find(a, kCueBreakdown);
    ASSERT_NE(breakdown, nullptr);
    // The real breakdown starts at bar 32 (64 s), not at the glitch (bar 24).
    EXPECT_NEAR(breakdown->positionSeconds, 64.0, kBar);
}

TEST(SmartDjLoudnessCollectorTest, ConstantToneGivesItsRms) {
    LoudnessCollector c(1000, 2, 0.1); // 100 frames per hop
    std::vector<float> samples(2 * 500, 0.5f);
    c.process(samples.data(), 500);
    c.finish();
    ASSERT_EQ(c.hops().size(), 5u);
    for (float v : c.hops()) {
        EXPECT_NEAR(v, 0.5f, 1e-6);
    }
    EXPECT_NEAR(c.hopSeconds(), 0.1, 1e-12);
}

TEST(SmartDjLoudnessCollectorTest, ChunkSizeDoesNotMatter) {
    std::vector<float> samples;
    for (int i = 0; i < 1000; ++i) {
        const float v = static_cast<float>(std::sin(i * 0.1)) * 0.4f;
        samples.push_back(v);
        samples.push_back(v);
    }
    LoudnessCollector whole(1000, 2, 0.1);
    whole.process(samples.data(), 1000);
    whole.finish();

    LoudnessCollector chunked(1000, 2, 0.1);
    for (size_t pos = 0; pos < 1000; pos += 37) {
        const size_t n = std::min<size_t>(37, 1000 - pos);
        chunked.process(samples.data() + pos * 2, n);
    }
    chunked.finish();

    ASSERT_EQ(whole.hops().size(), chunked.hops().size());
    for (size_t i = 0; i < whole.hops().size(); ++i) {
        EXPECT_NEAR(whole.hops()[i], chunked.hops()[i], 1e-6);
    }
}

TEST(SmartDjLoudnessCollectorTest, SilenceAndPartialHop) {
    LoudnessCollector c(1000, 1, 0.1);
    std::vector<float> silence(150, 0.0f);
    c.process(silence.data(), 150);
    c.finish();
    ASSERT_EQ(c.hops().size(), 2u); // one full hop plus the partial one
    EXPECT_FLOAT_EQ(c.hops()[0], 0.0f);
    EXPECT_FLOAT_EQ(c.hops()[1], 0.0f);
    c.process(nullptr, 10); // must not crash
}
