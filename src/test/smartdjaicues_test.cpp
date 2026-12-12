// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include <QFile>

#include "library/autodj/smartdjaicues.h"
#include "test/mixxxtest.h"

using namespace smartdj;

namespace {

constexpr double kHop = 0.05;
constexpr double kBpm = 120.0; // bar = 2 s
constexpr int kHopsPerBar = 40;

struct Section {
    int bars;
    float level;
};

std::vector<HopFeatures> hopsOf(const std::vector<Section>& sections) {
    std::vector<HopFeatures> hops;
    for (const Section& s : sections) {
        for (int i = 0; i < s.bars * kHopsPerBar; ++i) {
            HopFeatures h;
            h.rms = s.level;
            h.low = 0.6f * s.level;
            h.mid = 0.3f * s.level;
            h.high = 0.1f * s.level;
            h.zeroCross = 0.1f;
            hops.push_back(h);
        }
    }
    return hops;
}

// intro 16, drop 16, breakdown 8, drop 2 16, outro 8, 2 silent bars
std::vector<Section> layout() {
    return {{16, 0.10f}, {16, 0.80f}, {8, 0.10f}, {16, 0.80f}, {8, 0.10f}, {2, 0.0f}};
}

BarFeatures features() {
    // keep one loud-ish tail so the song is not "silent" at the end
    return computeBarFeatures(hopsOf(layout()), kHop, 0.0, kBpm);
}

// A hand-made model that reacts to the loudness jump channel and the position
// channel, so the pipeline can be tested without training anything.
nn::Model craftedModel(bool withBreakdown = true) {
    const int in = kModelInputChannelCount;
    nn::ConvLayer layer;
    layer.inChannels = in;
    layer.outChannels = kCueClassCount;
    layer.kernel = 1;
    layer.dilation = 1;
    layer.activation = nn::Activation::Sigmoid;
    layer.weights.assign(static_cast<size_t>(kCueClassCount) * in, 0.0f);
    layer.bias.assign(kCueClassCount, -10.0f);
    const auto w = [&](int cls, int channel) -> float& {
        return layer.weights[static_cast<size_t>(cls) * in + channel];
    };
    w(kClassDrop, kLoudDelta) = 20.0f;
    layer.bias[kClassDrop] = -10.0f;
    if (withBreakdown) {
        w(kClassBreakdown, kLoudDelta) = -20.0f;
        layer.bias[kClassBreakdown] = -10.0f;
    }
    w(kClassDrop2, kLoudDelta) = 20.0f;
    layer.bias[kClassDrop2] = -10.0f;
    w(kClassMixOut, kPosFrac) = 40.0f;
    layer.bias[kClassMixOut] = -36.0f;

    nn::Model m;
    EXPECT_TRUE(m.setInput(in));
    EXPECT_TRUE(m.addLayer(layer));
    return m;
}

const CueSuggestion* find(const CueAnalysis& a, int number) {
    for (const auto& c : a.cues) {
        if (c.hotcueNumber == number) {
            return &c;
        }
    }
    return nullptr;
}

} // namespace

TEST(SmartDjAiCuesTest, ModelFitCheck) {
    EXPECT_TRUE(modelFitsCues(craftedModel()));
    nn::Model wrong;
    ASSERT_TRUE(wrong.setInput(4));
    nn::ConvLayer l;
    l.inChannels = 4;
    l.outChannels = 2;
    l.weights.assign(8, 0.0f);
    l.bias.assign(2, 0.0f);
    ASSERT_TRUE(wrong.addLayer(l));
    EXPECT_FALSE(modelFitsCues(wrong));
    EXPECT_FALSE(modelFitsCues(nn::Model()));
}

TEST(SmartDjAiCuesTest, ProbabilitiesPerBarAndClass) {
    const auto f = features();
    ASSERT_TRUE(f.valid);
    const auto p = runCueModel(craftedModel(), f, Conditioning());
    ASSERT_EQ(p.size(), static_cast<size_t>(f.bars) * kCueClassCount);
    for (float v : p) {
        EXPECT_GE(v, 0.0f);
        EXPECT_LE(v, 1.0f);
    }
    // the drop class fires at the jump (bar 16) and not in a steady section
    EXPECT_GT(p[16 * kCueClassCount + kClassDrop], 0.9f);
    EXPECT_LT(p[20 * kCueClassCount + kClassDrop], 0.01f);
    EXPECT_GT(p[32 * kCueClassCount + kClassBreakdown], 0.9f);

    EXPECT_TRUE(runCueModel(nn::Model(), f, Conditioning()).empty());
    EXPECT_TRUE(runCueModel(craftedModel(), BarFeatures(), Conditioning()).empty());
}

TEST(SmartDjAiCuesTest, MakesTheHotCuesFromTheModelOutput) {
    const auto f = features();
    ASSERT_TRUE(f.valid);
    const auto a = aiCues(craftedModel(), f, Conditioning(), 128.0, 0.7);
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

    EXPECT_NEAR(start->positionSeconds, 0.0, 1e-9);        // no entry peak: first beat
    EXPECT_NEAR(drop->positionSeconds, 32.0, 2.0);          // bar 16
    EXPECT_NEAR(breakdown->positionSeconds, 64.0, 2.0);     // bar 32
    EXPECT_NEAR(drop2->positionSeconds, 80.0, 2.0);         // bar 40
    EXPECT_GE(mixOut->positionSeconds, 110.0);              // near the end
    EXPECT_NEAR(end->positionSeconds, 128.0, 1e-9);
    EXPECT_DOUBLE_EQ(a.energy, 0.7);

    // cues made by the model say so, and every pad has its own colour
    EXPECT_EQ(drop->label, "AI Drop");
    EXPECT_EQ(mixOut->label, "AI Mix out");
    ASSERT_TRUE(a.introEndSeconds.has_value());
    EXPECT_NEAR(*a.introEndSeconds, drop->positionSeconds, 1e-9);
    ASSERT_TRUE(a.outroStartSeconds.has_value());
    EXPECT_NEAR(*a.outroStartSeconds, mixOut->positionSeconds, 1e-9);
}

TEST(SmartDjAiCuesTest, CuesAreInPadOrderAndOnTheBarGrid) {
    const auto f = computeBarFeatures(hopsOf(layout()), kHop, 0.3, kBpm);
    ASSERT_TRUE(f.valid);
    const auto a = aiCues(craftedModel(), f, Conditioning(), 128.0, 0.5);
    ASSERT_TRUE(a.valid);
    int previous = 0;
    for (const auto& c : a.cues) {
        EXPECT_GT(c.hotcueNumber, previous);
        previous = c.hotcueNumber;
        if (c.hotcueNumber != kCueEnd) {
            const double k = (c.positionSeconds - 0.3) / 2.0;
            EXPECT_NEAR(k, std::round(k), 1e-6) << c.label;
        }
    }
}

TEST(SmartDjAiCuesTest, BreakdownComesAfterTheDropAndDrop2AfterThat) {
    // Without any breakdown output there can be no second drop.
    const auto a = aiCues(craftedModel(false), features(), Conditioning(), 128.0, 0.5);
    ASSERT_TRUE(a.valid);
    EXPECT_EQ(find(a, kCueBreakdown), nullptr);
    EXPECT_EQ(find(a, kCueDrop2), nullptr);
    EXPECT_NE(find(a, kCueDrop), nullptr);
}

TEST(SmartDjAiCuesTest, ThresholdControlsWhatIsMarked) {
    AiCueOptions strict;
    strict.threshold = 0.9999f;
    const auto a = aiCues(craftedModel(), features(), Conditioning(), 128.0, 0.5, strict);
    // nothing reaches 0.9999, so the model found no structure
    EXPECT_FALSE(a.valid);
    EXPECT_TRUE(a.cues.empty());
    EXPECT_FALSE(a.note.empty());
}

TEST(SmartDjAiCuesTest, FailsSafeOnBadInput) {
    EXPECT_FALSE(aiCues(nn::Model(), features(), Conditioning(), 128.0, 0.5).valid);
    EXPECT_FALSE(aiCues(craftedModel(), BarFeatures(), Conditioning(), 128.0, 0.5).valid);
}

TEST(SmartDjAiCuesTest, TheDjsChoicesAreInputsButThisModelIgnoresThem) {
    const auto f = features();
    Conditioning peak;
    peak.mood = Mood::Peak;
    peak.genre = Genre::Kuthu;
    peak.stage = Stage::Wedding;
    Conditioning cool;
    cool.mood = Mood::CoolDown;
    EXPECT_EQ(runCueModel(craftedModel(), f, peak), runCueModel(craftedModel(), f, cool));
}

TEST(SmartDjAiCuesTest, AgreesWithTheRuleGeneratorOnTheSyntheticSong) {
    // The same song through the rule generator (Step 2) and through the model
    // pipeline: both must find the drop within a bar.
    CueGeneratorInput in;
    for (const HopFeatures& h : hopsOf(layout())) {
        in.hopLoudness.push_back(h.rms);
    }
    in.hopSeconds = kHop;
    in.bpm = kBpm;
    const auto rules = generateCues(in);
    ASSERT_TRUE(rules.valid) << rules.note;
    const auto ai = aiCues(craftedModel(), features(), Conditioning(), 128.0, 0.5);
    ASSERT_TRUE(ai.valid);
    EXPECT_NEAR(find(ai, kCueDrop)->positionSeconds, find(rules, kCueDrop)->positionSeconds, 2.0);
    EXPECT_NEAR(find(ai, kCueBreakdown)->positionSeconds, find(rules, kCueBreakdown)->positionSeconds, 2.0);
}

TEST(SmartDjAiCuesTest, TeacherBarsFromTheRuleCues) {
    const auto f = features();
    CueAnalysis rules;
    rules.valid = true;
    const auto add = [&](int number, double seconds) {
        CueSuggestion c;
        c.hotcueNumber = number;
        c.positionSeconds = seconds;
        rules.cues.push_back(c);
    };
    add(kCueStart, 0.0);
    add(kCueDrop, 32.0);
    add(kCueBreakdown, 64.0);
    add(kCueDrop2, 80.0);
    add(kCueMixOut, 112.0);
    add(kCueEnd, 128.0); // not a class
    const auto bars = teacherBarsFromCues(rules, f);
    ASSERT_EQ(bars.size(), static_cast<size_t>(kCueClassCount));
    EXPECT_EQ(bars[kClassMixIn], 0);
    EXPECT_EQ(bars[kClassDrop], 16);
    EXPECT_EQ(bars[kClassBreakdown], 32);
    EXPECT_EQ(bars[kClassDrop2], 40);
    EXPECT_EQ(bars[kClassMixOut], 56);
    EXPECT_EQ(bars[kClassMiddle], -1);

    // invalid rules or features give no labels
    EXPECT_EQ(teacherBarsFromCues(CueAnalysis(), f), std::vector<int>(kCueClassCount, -1));
    EXPECT_EQ(teacherBarsFromCues(rules, BarFeatures()), std::vector<int>(kCueClassCount, -1));
}

// The whole chain on real files: features dumped by the Mixxx analyzer for one
// of the DJ's songs, and a model trained by tools/smartdj/train_mixnet.py on
// the 6 songs that were available. The model saw this song while training, so
// this only proves the chain (analyzer file -> Python model -> C++ cues) works,
// NOT that the model is any good on new songs.
class SmartDjRealFilesTest : public MixxxTest {};

TEST_F(SmartDjRealFilesTest, TrainedModelMakesCuesFromAnalyzerFeatures) {
    const auto readAll = [&](const char* name) {
        QFile f(getTestDir().filePath(QStringLiteral("smartdj-test-data/") + QString::fromUtf8(name)));
        EXPECT_TRUE(f.open(QIODevice::ReadOnly)) << name;
        return f.readAll();
    };
    const QByteArray modelBytes = readAll("trained_sample.sdjm");
    const QByteArray featureBytes = readAll("sample_song.sdjf");
    ASSERT_FALSE(modelBytes.isEmpty());
    ASSERT_FALSE(featureBytes.isEmpty());

    std::string error;
    const auto model = nn::Model::parse(
            reinterpret_cast<const std::uint8_t*>(modelBytes.constData()), modelBytes.size(), &error);
    ASSERT_TRUE(model.has_value()) << error;
    EXPECT_TRUE(modelFitsCues(*model));
    EXPECT_EQ(model->inputChannels(), kModelInputChannelCount);
    EXPECT_EQ(model->outputChannels(), kCueClassCount);
    EXPECT_LT(modelBytes.size(), 4 * 1024 * 1024); // the low-end budget

    FeatureFile file;
    ASSERT_TRUE(parseFeatureFile(reinterpret_cast<const std::uint8_t*>(featureBytes.constData()),
            featureBytes.size(), &file, &error))
            << error;
    ASSERT_TRUE(file.features.valid);

    const auto ai = aiCues(*model, file.features, Conditioning(), 0.0, 0.5);
    ASSERT_TRUE(ai.valid) << ai.note;

    // the song is one the model trained on, so its cues land on the teacher's bars
    const auto expectBar = [&](int hotcue, int teacherBar) {
        const CueSuggestion* c = find(ai, hotcue);
        ASSERT_NE(c, nullptr) << "pad " << hotcue;
        const double bar = (c->positionSeconds - file.features.firstBeatSeconds) / file.features.barSeconds;
        EXPECT_NEAR(bar, teacherBar, 1.0) << c->label;
    };
    expectBar(kCueDrop, file.teacherBar[kClassDrop]);
    expectBar(kCueBreakdown, file.teacherBar[kClassBreakdown]);
    expectBar(kCueMixOut, file.teacherBar[kClassMixOut]);
}
