// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include "library/autodj/smartdjfeatures.h"

using namespace smartdj;

namespace {

constexpr double kHop = 0.05;
constexpr double kBpm = 120.0;   // one bar = 2 s = 40 hops
constexpr int kHopsPerBar = 40;

struct Section {
    int bars;
    float level;
};

std::vector<HopFeatures> song(const std::vector<Section>& sections, float scale = 1.0f) {
    std::vector<HopFeatures> hops;
    for (const Section& s : sections) {
        for (int i = 0; i < s.bars * kHopsPerBar; ++i) {
            HopFeatures h;
            h.rms = s.level * scale;
            h.low = 0.6f * s.level * scale;
            h.mid = 0.3f * s.level * scale;
            h.high = 0.1f * s.level * scale;
            h.zeroCross = 0.1f;
            hops.push_back(h);
        }
    }
    return hops;
}

std::vector<Section> layout() {
    return {{16, 0.1f}, {16, 0.8f}, {8, 0.1f}, {16, 0.8f}, {8, 0.1f}};
}

float value(const BarFeatures& f, int bar, int channel) {
    return f.values[static_cast<size_t>(bar) * kAudioChannelCount + channel];
}

std::vector<float> sine(double freq, int sampleRate, int frames, int channels, float amp) {
    std::vector<float> x(static_cast<size_t>(frames) * channels);
    for (int i = 0; i < frames; ++i) {
        const float v = amp * static_cast<float>(std::sin(2.0 * 3.14159265358979 * freq * i / sampleRate));
        for (int c = 0; c < channels; ++c) {
            x[static_cast<size_t>(i) * channels + c] = v;
        }
    }
    return x;
}

} // namespace

// ----------------------------------------------------------------- collector

TEST(SmartDjFeaturesTest, CollectorSeparatesLowAndHighTones) {
    const int sr = 16000;
    HopFeatureCollector lowCollector(sr, 2, kHop);
    const auto lowTone = sine(80.0, sr, sr * 2, 2, 0.5f);
    lowCollector.process(lowTone.data(), sr * 2);
    lowCollector.finish();
    ASSERT_EQ(lowCollector.hops().size(), 40u);
    const HopFeatures lo = lowCollector.hops()[30]; // after the filters settled
    EXPECT_GT(lo.low, lo.mid);
    EXPECT_GT(lo.low, lo.high);

    HopFeatureCollector highCollector(sr, 2, kHop);
    const auto highTone = sine(5000.0, sr, sr * 2, 2, 0.5f);
    highCollector.process(highTone.data(), sr * 2);
    highCollector.finish();
    const HopFeatures hi = highCollector.hops()[30];
    EXPECT_GT(hi.high, hi.low);
    EXPECT_GT(hi.high, hi.mid);
    // brighter content crosses zero more often
    EXPECT_GT(hi.zeroCross, lo.zeroCross);
}

TEST(SmartDjFeaturesTest, CollectorRmsOfASine) {
    const int sr = 16000;
    HopFeatureCollector c(sr, 1, kHop);
    const auto x = sine(1000.0, sr, sr, 1, 0.5f);
    c.process(x.data(), sr);
    c.finish();
    // RMS of a sine is amplitude / sqrt(2); 1 kHz is a whole number of cycles per hop.
    EXPECT_NEAR(c.hops()[10].rms, 0.5f / std::sqrt(2.0f), 0.01f);
    // 1 kHz crosses zero twice per cycle: 2 * 1000 / 16000
    EXPECT_NEAR(c.hops()[10].zeroCross, 0.125f, 0.01f);
}

TEST(SmartDjFeaturesTest, CollectorChunkSizeDoesNotMatter) {
    const int sr = 8000;
    const auto x = sine(440.0, sr, sr * 3, 2, 0.4f);
    HopFeatureCollector whole(sr, 2, kHop);
    whole.process(x.data(), sr * 3);
    whole.finish();
    HopFeatureCollector chunked(sr, 2, kHop);
    for (int pos = 0; pos < sr * 3; pos += 77) {
        const int n = std::min(77, sr * 3 - pos);
        chunked.process(x.data() + static_cast<size_t>(pos) * 2, n);
    }
    chunked.finish();
    ASSERT_EQ(whole.hops().size(), chunked.hops().size());
    for (size_t i = 0; i < whole.hops().size(); ++i) {
        EXPECT_NEAR(whole.hops()[i].rms, chunked.hops()[i].rms, 1e-5f);
        EXPECT_NEAR(whole.hops()[i].low, chunked.hops()[i].low, 1e-5f);
        EXPECT_NEAR(whole.hops()[i].high, chunked.hops()[i].high, 1e-5f);
    }
}

TEST(SmartDjFeaturesTest, CollectorSilenceAndNullInput) {
    HopFeatureCollector c(8000, 1, kHop);
    std::vector<float> silence(8000, 0.0f);
    c.process(silence.data(), 8000);
    c.process(nullptr, 100);
    c.finish();
    for (const auto& h : c.hops()) {
        EXPECT_FLOAT_EQ(h.rms, 0.0f);
        EXPECT_FLOAT_EQ(h.zeroCross, 0.0f);
    }
}

// ------------------------------------------------------------- bar features

TEST(SmartDjFeaturesTest, BarFeaturesOfASyntheticSong) {
    const auto f = computeBarFeatures(song(layout()), kHop, 0.0, kBpm);
    ASSERT_TRUE(f.valid) << f.note;
    EXPECT_EQ(f.bars, 64);
    EXPECT_NEAR(f.barSeconds, 2.0, 1e-9);
    ASSERT_EQ(f.values.size(), 64u * kAudioChannelCount);

    // loud sections are louder than quiet ones, relative to the song
    EXPECT_GT(value(f, 20, kLoudMean), 3.0f * value(f, 5, kLoudMean));
    // the drop (bar 16) is a big jump up; the breakdown (bar 32) a big drop
    EXPECT_GT(value(f, 16, kLoudDelta), 0.5f);
    EXPECT_LT(value(f, 32, kLoudDelta), -0.5f);
    EXPECT_NEAR(value(f, 20, kLoudDelta), 0.0f, 1e-5f);
    // the band shares we built in: low 60 %, high 10 %
    EXPECT_NEAR(value(f, 20, kTilt), 0.1f, 1e-3f);
    EXPECT_GT(value(f, 20, kBandLow), value(f, 20, kBandMid));
    EXPECT_GT(value(f, 20, kBandMid), value(f, 20, kBandHigh));
    // loudness is relative to the song: the loud bars are about 1
    EXPECT_NEAR(value(f, 20, kLoudMean), 1.0f, 0.05f);
}

TEST(SmartDjFeaturesTest, PositionChannels) {
    const auto f = computeBarFeatures(song(layout()), kHop, 0.0, kBpm);
    ASSERT_TRUE(f.valid);
    EXPECT_FLOAT_EQ(value(f, 0, kPosFrac), 0.0f);
    EXPECT_FLOAT_EQ(value(f, 63, kPosFrac), 1.0f);
    EXPECT_FLOAT_EQ(value(f, 63, kBarsToEnd), 0.0f);
    EXPECT_FLOAT_EQ(value(f, 0, kBarsFromStart), 0.0f);
    EXPECT_FLOAT_EQ(value(f, 10, kBarsFromStart), 10.0f / 64.0f);
    EXPECT_FLOAT_EQ(value(f, 0, kBarsToEnd), 63.0f / 64.0f);
    EXPECT_FLOAT_EQ(value(f, 40, kBarsFromStart), 40.0f / 64.0f);

    // In a longer song both distance channels cap at 64 bars.
    const auto longSong = computeBarFeatures(song({{40, 0.1f}, {80, 0.8f}}), kHop, 0.0, kBpm);
    ASSERT_TRUE(longSong.valid);
    EXPECT_FLOAT_EQ(value(longSong, 100, kBarsFromStart), 1.0f);
    EXPECT_FLOAT_EQ(value(longSong, 10, kBarsToEnd), 1.0f);
}

TEST(SmartDjFeaturesTest, VolumeOfTheSongDoesNotMatter) {
    const auto a = computeBarFeatures(song(layout(), 1.0f), kHop, 0.0, kBpm);
    const auto b = computeBarFeatures(song(layout(), 0.1f), kHop, 0.0, kBpm);
    ASSERT_TRUE(a.valid);
    ASSERT_TRUE(b.valid);
    ASSERT_EQ(a.values.size(), b.values.size());
    for (size_t i = 0; i < a.values.size(); ++i) {
        // onset is an absolute log measure and shrinks with volume; the rest is relative
        const int channel = static_cast<int>(i % kAudioChannelCount);
        if (channel == kOnset) {
            continue;
        }
        EXPECT_NEAR(a.values[i], b.values[i], 1e-4f) << "value " << i;
    }
}

TEST(SmartDjFeaturesTest, OffsetBeatGridMovesBars) {
    const auto a = computeBarFeatures(song(layout()), kHop, 0.0, kBpm);
    const auto b = computeBarFeatures(song(layout()), kHop, 1.0, kBpm); // half a bar later
    ASSERT_TRUE(a.valid);
    ASSERT_TRUE(b.valid);
    EXPECT_NEAR(b.firstBeatSeconds, 1.0, 1e-9);
    EXPECT_LE(b.bars, a.bars);
}

TEST(SmartDjFeaturesTest, LyricLineStartsAreMarked) {
    const auto none = computeBarFeatures(song(layout()), kHop, 0.0, kBpm);
    EXPECT_FLOAT_EQ(value(none, 5, kLyricKnown), 0.0f);
    EXPECT_FLOAT_EQ(value(none, 5, kLyricStart), 0.0f);

    // lines start at 4.5 s (bar 2), 33 s (bar 16) and 500 s (past the end)
    const auto f = computeBarFeatures(song(layout()), kHop, 0.0, kBpm, {4.5, 33.0, 500.0});
    ASSERT_TRUE(f.valid);
    EXPECT_FLOAT_EQ(value(f, 0, kLyricKnown), 1.0f);
    EXPECT_FLOAT_EQ(value(f, 63, kLyricKnown), 1.0f);
    EXPECT_FLOAT_EQ(value(f, 2, kLyricStart), 1.0f);
    EXPECT_FLOAT_EQ(value(f, 16, kLyricStart), 1.0f);
    EXPECT_FLOAT_EQ(value(f, 3, kLyricStart), 0.0f);
}

TEST(SmartDjFeaturesTest, InvalidInputsAreRejected) {
    EXPECT_FALSE(computeBarFeatures({}, kHop, 0.0, kBpm).valid);
    EXPECT_FALSE(computeBarFeatures(song(layout()), 0.0, 0.0, kBpm).valid);
    EXPECT_FALSE(computeBarFeatures(song(layout()), kHop, 0.0, 0.0).valid);
    EXPECT_FALSE(computeBarFeatures(song(layout()), kHop, 0.0, NAN).valid);
    // 8 bars is too short
    const auto shortSong = computeBarFeatures(song({{4, 0.1f}, {4, 0.8f}}), kHop, 0.0, kBpm);
    EXPECT_FALSE(shortSong.valid);
    EXPECT_FALSE(shortSong.note.empty());
    // a silent file
    const auto silent = computeBarFeatures(song({{64, 0.0f}}), kHop, 0.0, kBpm);
    EXPECT_FALSE(silent.valid);
}

// ------------------------------------------------------------- model input

TEST(SmartDjFeaturesTest, ModelInputAppendsTheDjsChoices) {
    const auto f = computeBarFeatures(song(layout()), kHop, 0.0, kBpm);
    ASSERT_TRUE(f.valid);
    Conditioning c;
    c.mood = Mood::Peak;
    c.energyNudge = 0.15;
    c.genre = Genre::Kuthu;
    c.stage = Stage::Wedding;
    const auto x = buildModelInput(f, c);
    ASSERT_EQ(x.size(), static_cast<size_t>(f.bars) * kModelInputChannelCount);

    for (int bar : {0, 17, 63}) {
        const float* row = &x[static_cast<size_t>(bar) * kModelInputChannelCount];
        // audio channels are copied unchanged
        for (int ch = 0; ch < kAudioChannelCount; ++ch) {
            EXPECT_FLOAT_EQ(row[ch], value(f, bar, ch));
        }
        const float* cond = row + kAudioChannelCount;
        // mood one-hot: Peak = 2
        EXPECT_FLOAT_EQ(cond[0], 0.0f);
        EXPECT_FLOAT_EQ(cond[2], 1.0f);
        EXPECT_FLOAT_EQ(cond[kMoodCount], 0.15f);
        EXPECT_FLOAT_EQ(cond[kMoodCount + 1 + static_cast<int>(Genre::Kuthu)], 1.0f);
        EXPECT_FLOAT_EQ(cond[kMoodCount + 1 + kGenreCount + static_cast<int>(Stage::Wedding)], 1.0f);
        float sum = 0;
        for (int i = 0; i < kConditioningChannelCount; ++i) {
            sum += cond[i];
        }
        EXPECT_NEAR(sum, 1.0f + 0.15f + 1.0f + 1.0f, 1e-6f); // three one-hots + the nudge
    }
}

TEST(SmartDjFeaturesTest, ModelInputClampsAndRejectsInvalid) {
    const auto f = computeBarFeatures(song(layout()), kHop, 0.0, kBpm);
    Conditioning c;
    c.energyNudge = 9.0;
    const auto x = buildModelInput(f, c);
    EXPECT_FLOAT_EQ(x[kAudioChannelCount + kMoodCount], 1.0f);
    EXPECT_TRUE(buildModelInput(BarFeatures(), c).empty());
    EXPECT_EQ(kModelInputChannelCount, kAudioChannelCount + 19);
}

// ------------------------------------------------------------ feature file

TEST(SmartDjFeaturesTest, FeatureFileRoundTrip) {
    FeatureFile file;
    file.features = computeBarFeatures(song(layout()), kHop, 0.5, kBpm);
    ASSERT_TRUE(file.features.valid);
    file.teacherBar = {16, 32, 40, 56, 0, -1};
    const auto bytes = serializeFeatureFile(file);

    FeatureFile back;
    std::string error;
    ASSERT_TRUE(parseFeatureFile(bytes.data(), bytes.size(), &back, &error)) << error;
    EXPECT_EQ(back.features.bars, file.features.bars);
    EXPECT_NEAR(back.features.firstBeatSeconds, 0.5, 1e-6);
    EXPECT_NEAR(back.features.barSeconds, 2.0, 1e-6);
    EXPECT_EQ(back.teacherBar, file.teacherBar);
    EXPECT_EQ(back.features.values, file.features.values);
}

TEST(SmartDjFeaturesTest, FeatureFileRejectsDamage) {
    FeatureFile file;
    file.features = computeBarFeatures(song(layout()), kHop, 0.0, kBpm);
    file.teacherBar = {16, 32, 40, 56, 0, -1};
    const auto good = serializeFeatureFile(file);
    FeatureFile out;
    std::string error;

    for (size_t n : {size_t(0), size_t(10), size_t(27), good.size() - 1}) {
        EXPECT_FALSE(parseFeatureFile(good.data(), n, &out)) << "length " << n;
    }
    auto bad = good;
    bad.push_back(0);
    EXPECT_FALSE(parseFeatureFile(bad.data(), bad.size(), &out, &error));
    bad = good;
    bad[0] = 'X';
    EXPECT_FALSE(parseFeatureFile(bad.data(), bad.size(), &out, &error));
    EXPECT_EQ(error, "bad magic");
    // a label past the last bar
    FeatureFile wrong = file;
    wrong.teacherBar[0] = 500;
    const auto wrongBytes = serializeFeatureFile(wrong);
    EXPECT_FALSE(parseFeatureFile(wrongBytes.data(), wrongBytes.size(), &out, &error));
    EXPECT_EQ(error, "label out of range");
    // a NaN feature
    FeatureFile nan = file;
    nan.features.values[5] = NAN;
    const auto nanBytes = serializeFeatureFile(nan);
    EXPECT_FALSE(parseFeatureFile(nanBytes.data(), nanBytes.size(), &out, &error));
    EXPECT_FALSE(parseFeatureFile(nullptr, 100, &out));
}
