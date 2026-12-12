// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "analyzer/analyzersmartcues.h"

#include <gtest/gtest.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cmath>
#include <vector>

#include "analyzer/analyzertrack.h"
#include "library/autodj/smartdjaicues.h"
#include "test/mixxxtest.h"
#include "track/beats.h"
#include "track/cue.h"
#include "track/track.h"

namespace {

constexpr int kSampleRate = 8000;
constexpr int kChannels = 2;
constexpr double kBpm = 120.0;
constexpr double kBarSeconds = 2.0;

struct Section {
    int bars;
    float level;
};

class AnalyzerSmartCuesTest : public MixxxTest {
  protected:
    void SetUp() override {
        pTrack = Track::newTemporary();
    }

    // Intro 16 bars, drop 16, breakdown 8, drop 2 16, outro 8, 4 s silence.
    void buildSong() {
        const std::vector<Section> sections = {
                {16, 0.10f}, {16, 0.80f}, {8, 0.10f}, {16, 0.80f}, {8, 0.10f}};
        samples.clear();
        for (const Section& s : sections) {
            const int frames = static_cast<int>(s.bars * kBarSeconds * kSampleRate);
            for (int i = 0; i < frames; ++i) {
                const float v = (i % 2 == 0) ? s.level : -s.level;
                for (int c = 0; c < kChannels; ++c) {
                    samples.push_back(v);
                }
            }
        }
        const int tailFrames = 4 * kSampleRate;
        for (int i = 0; i < tailFrames * kChannels; ++i) {
            samples.push_back(0.0f);
        }
        durationSeconds = samples.size() / kChannels / static_cast<double>(kSampleRate);
        pTrack->setAudioProperties(mixxx::audio::ChannelCount(kChannels),
                mixxx::audio::SampleRate(kSampleRate),
                mixxx::audio::Bitrate(),
                mixxx::Duration::fromSeconds(durationSeconds));
    }

    void setBeats() {
        pTrack->trySetBeats(mixxx::Beats::fromConstTempo(
                mixxx::audio::SampleRate(kSampleRate),
                mixxx::audio::FramePos(0),
                mixxx::Bpm(kBpm)));
    }

    // Runs the analyzer the way the analyzer thread does. Returns false if
    // the analyzer declined to run.
    bool analyze() {
        AnalyzerSmartCues analyzer(config());
        if (!analyzer.initialize(AnalyzerTrack(pTrack),
                    mixxx::audio::SampleRate(kSampleRate),
                    mixxx::audio::ChannelCount(kChannels),
                    static_cast<SINT>(samples.size() / kChannels))) {
            return false;
        }
        // Feed in chunks, like the real thread.
        constexpr size_t kChunk = 4096;
        for (size_t pos = 0; pos < samples.size(); pos += kChunk) {
            const size_t n = std::min(kChunk, samples.size() - pos);
            analyzer.processSamples(samples.data() + pos, static_cast<SINT>(n));
        }
        analyzer.storeResults(pTrack);
        analyzer.cleanup();
        return true;
    }

    CuePointer hotcue(int number) const {
        return pTrack->findHotcueByIndex(number - 1);
    }

    double seconds(const CuePointer& pCue) const {
        return pCue->getPosition().value() / kSampleRate;
    }

    int hotcueCount() const {
        int n = 0;
        for (const CuePointer& pCue : pTrack->getCuePoints()) {
            if (pCue->getType() == mixxx::CueType::HotCue) {
                ++n;
            }
        }
        return n;
    }

    TrackPointer pTrack;
    std::vector<CSAMPLE> samples;
    double durationSeconds = 0.0;
};

} // namespace

TEST_F(AnalyzerSmartCuesTest, CreatesTheSixCuesOfASyntheticSong) {
    buildSong();
    setBeats();
    ASSERT_TRUE(analyze());

    // Start, Drop, Breakdown, Drop 2, Mix out, End from the rules, plus the
    // waveform cue "Quiet" (the thinnest part of the song) on pad 5.
    EXPECT_EQ(hotcueCount(), 7);
    ASSERT_TRUE(hotcue(1));
    ASSERT_TRUE(hotcue(2));
    ASSERT_TRUE(hotcue(3));
    ASSERT_TRUE(hotcue(4));
    ASSERT_TRUE(hotcue(5));
    EXPECT_EQ(hotcue(5)->getLabel(), "Quiet");
    ASSERT_TRUE(hotcue(6));
    ASSERT_TRUE(hotcue(7));

    EXPECT_NEAR(seconds(hotcue(1)), 0.0, kBarSeconds);
    EXPECT_NEAR(seconds(hotcue(2)), 32.0, kBarSeconds);
    EXPECT_NEAR(seconds(hotcue(3)), 64.0, kBarSeconds);
    EXPECT_NEAR(seconds(hotcue(4)), 80.0, kBarSeconds);
    EXPECT_NEAR(seconds(hotcue(6)), 112.0, kBarSeconds);
    EXPECT_NEAR(seconds(hotcue(7)), 128.0, kBarSeconds);

    EXPECT_EQ(hotcue(2)->getLabel(), "Drop");
    EXPECT_EQ(hotcue(6)->getLabel(), "Mix out");
    EXPECT_EQ(hotcue(2)->getColor(), mixxx::RgbColor(0xE5282E));
}

TEST_F(AnalyzerSmartCuesTest, NeverOverwritesUserCues) {
    buildSong();
    setBeats();
    // The DJ already uses pad 2 (index 1) with their own cue.
    CuePointer pMine = pTrack->createAndAddCue(mixxx::CueType::HotCue,
            1,
            mixxx::audio::FramePos(10.0 * kSampleRate),
            mixxx::audio::kInvalidFramePos);
    pMine->setLabel("Mine");

    ASSERT_TRUE(analyze());

    CuePointer pStill = hotcue(2);
    ASSERT_TRUE(pStill);
    EXPECT_EQ(pStill->getLabel(), "Mine");
    EXPECT_NEAR(seconds(pStill), 10.0, 1e-6);
    // The other slots were still filled.
    EXPECT_TRUE(hotcue(1));
    EXPECT_TRUE(hotcue(3));
    EXPECT_TRUE(hotcue(7));
    EXPECT_EQ(hotcueCount(), 7);
}

TEST_F(AnalyzerSmartCuesTest, RunningTwiceIsSafe) {
    buildSong();
    setBeats();
    ASSERT_TRUE(analyze());
    const int first = hotcueCount();
    const double drop = seconds(hotcue(2));

    ASSERT_TRUE(analyze());
    EXPECT_EQ(hotcueCount(), first);
    EXPECT_DOUBLE_EQ(seconds(hotcue(2)), drop);
}

TEST_F(AnalyzerSmartCuesTest, MovedCuesStayWhereTheUserPutThem) {
    buildSong();
    setBeats();
    ASSERT_TRUE(analyze());
    hotcue(2)->setStartPosition(mixxx::audio::FramePos(50.0 * kSampleRate));
    ASSERT_TRUE(analyze());
    EXPECT_NEAR(seconds(hotcue(2)), 50.0, 1e-6);
}

TEST_F(AnalyzerSmartCuesTest, FillsUnsetIntroEndAndOutroStart) {
    buildSong();
    setBeats();
    CuePointer pIntro = pTrack->createAndAddCue(mixxx::CueType::Intro,
            Cue::kNoHotCue,
            mixxx::audio::FramePos(0.0),
            mixxx::audio::kInvalidFramePos);
    CuePointer pOutro = pTrack->createAndAddCue(mixxx::CueType::Outro,
            Cue::kNoHotCue,
            mixxx::audio::kInvalidFramePos,
            mixxx::audio::FramePos(128.0 * kSampleRate));

    ASSERT_TRUE(analyze());

    ASSERT_TRUE(pIntro->getEndPosition().isValid());
    EXPECT_NEAR(pIntro->getEndPosition().value() / kSampleRate, 32.0, kBarSeconds);
    ASSERT_TRUE(pOutro->getPosition().isValid());
    EXPECT_NEAR(pOutro->getPosition().value() / kSampleRate, 112.0, kBarSeconds);
}

TEST_F(AnalyzerSmartCuesTest, KeepsIntroEndTheUserAlreadySet) {
    buildSong();
    setBeats();
    CuePointer pIntro = pTrack->createAndAddCue(mixxx::CueType::Intro,
            Cue::kNoHotCue,
            mixxx::audio::FramePos(0.0),
            mixxx::audio::FramePos(20.0 * kSampleRate));
    ASSERT_TRUE(analyze());
    EXPECT_NEAR(pIntro->getEndPosition().value() / kSampleRate, 20.0, 1e-6);
}

TEST_F(AnalyzerSmartCuesTest, DisabledSettingDoesNothing) {
    buildSong();
    setBeats();
    config()->setValue(ConfigKey(AnalyzerSmartCues::kConfigGroup, AnalyzerSmartCues::kEnabledKey), false);
    EXPECT_FALSE(analyze());
    EXPECT_EQ(hotcueCount(), 0);
}

TEST_F(AnalyzerSmartCuesTest, NoBeatGridNoCues) {
    buildSong();
    // no setBeats()
    analyze();
    EXPECT_EQ(hotcueCount(), 0);
}

TEST_F(AnalyzerSmartCuesTest, FlatTrackFailsSafe) {
    samples.assign(static_cast<size_t>(64 * kBarSeconds * kSampleRate) * kChannels, 0.0f);
    for (size_t i = 0; i < samples.size(); i += 2) {
        samples[i] = 0.4f;
        samples[i + 1] = -0.4f;
    }
    pTrack->setAudioProperties(mixxx::audio::ChannelCount(kChannels),
            mixxx::audio::SampleRate(kSampleRate),
            mixxx::audio::Bitrate(),
            mixxx::Duration::fromSeconds(64 * kBarSeconds));
    setBeats();
    analyze();
    EXPECT_EQ(hotcueCount(), 0);
}

TEST_F(AnalyzerSmartCuesTest, EnergyKeyUsesTrackId) {
    EXPECT_EQ(AnalyzerSmartCues::storedEnergy(config(), TrackId()), -1.0);
    config()->setValue(AnalyzerSmartCues::energyConfigKey(TrackId(QVariant(42))), 0.8);
    EXPECT_DOUBLE_EQ(AnalyzerSmartCues::storedEnergy(config(), TrackId(QVariant(42))), 0.8);
    EXPECT_EQ(AnalyzerSmartCues::storedEnergy(config(), TrackId(QVariant(43))), -1.0);
}

// ---------------------------------------------------------------------------
// DJSharky: AI cues and the feature dump for training.
// ---------------------------------------------------------------------------
namespace {

// A hand-made model: "drop" fires on a loudness jump, "breakdown" on a drop in
// loudness, "mix out" near the end of the song.
smartdj::nn::Model craftedCueModel() {
    using namespace smartdj;
    const int in = kModelInputChannelCount;
    nn::ConvLayer layer;
    layer.inChannels = in;
    layer.outChannels = kCueClassCount;
    layer.kernel = 1;
    layer.dilation = 1;
    layer.activation = nn::Activation::Sigmoid;
    layer.weights.assign(static_cast<size_t>(kCueClassCount) * in, 0.0f);
    layer.bias.assign(kCueClassCount, -10.0f);
    layer.weights[static_cast<size_t>(kClassDrop) * in + kLoudDelta] = 20.0f;
    layer.weights[static_cast<size_t>(kClassBreakdown) * in + kLoudDelta] = -20.0f;
    layer.weights[static_cast<size_t>(kClassDrop2) * in + kLoudDelta] = 20.0f;
    layer.weights[static_cast<size_t>(kClassMixOut) * in + kPosFrac] = 40.0f;
    layer.bias[kClassMixOut] = -36.0f;
    nn::Model m;
    EXPECT_TRUE(m.setInput(in));
    EXPECT_TRUE(m.addLayer(layer));
    return m;
}

} // namespace

class AnalyzerAiCuesTest : public AnalyzerSmartCuesTest {
  protected:
    void writeModelFile(const std::vector<std::uint8_t>& bytes) {
        const QString path = AnalyzerSmartCues::modelPath(config());
        ASSERT_TRUE(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile f(path);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
    }

    void enableAi() {
        config()->setValue(ConfigKey(AnalyzerSmartCues::kConfigGroup, AnalyzerSmartCues::kAiCuesKey), true);
    }
};

TEST_F(AnalyzerAiCuesTest, OffByDefaultEvenWithAModelFile) {
    buildSong();
    setBeats();
    writeModelFile(craftedCueModel().serialize());
    ASSERT_TRUE(analyze());
    ASSERT_TRUE(hotcue(2));
    EXPECT_EQ(hotcue(2)->getLabel(), "Drop"); // the rule generator's cue, not "AI Drop"
}

TEST_F(AnalyzerAiCuesTest, UsesTheModelWhenSwitchedOn) {
    buildSong();
    setBeats();
    writeModelFile(craftedCueModel().serialize());
    enableAi();
    ASSERT_TRUE(analyze());

    ASSERT_TRUE(hotcue(2));
    EXPECT_EQ(hotcue(2)->getLabel(), "AI Drop");
    EXPECT_NEAR(seconds(hotcue(2)), 32.0, kBarSeconds);
    ASSERT_TRUE(hotcue(3));
    EXPECT_EQ(hotcue(3)->getLabel(), "AI Breakdown");
    EXPECT_NEAR(seconds(hotcue(3)), 64.0, kBarSeconds);
    ASSERT_TRUE(hotcue(7));
    EXPECT_EQ(hotcue(7)->getLabel(), "AI End");
}

TEST_F(AnalyzerAiCuesTest, ModelCuesNeverOverwriteTheDjsCues) {
    buildSong();
    setBeats();
    writeModelFile(craftedCueModel().serialize());
    enableAi();
    CuePointer pMine = pTrack->createAndAddCue(mixxx::CueType::HotCue,
            1,
            mixxx::audio::FramePos(10.0 * kSampleRate),
            mixxx::audio::kInvalidFramePos);
    pMine->setLabel("Mine");
    ASSERT_TRUE(analyze());
    EXPECT_EQ(hotcue(2)->getLabel(), "Mine");
    EXPECT_NEAR(seconds(hotcue(2)), 10.0, 1e-6);
    EXPECT_TRUE(hotcue(3));
}

TEST_F(AnalyzerAiCuesTest, ABrokenModelFileFallsBackToTheRules) {
    buildSong();
    setBeats();
    writeModelFile({'n', 'o', 't', ' ', 'a', ' ', 'm', 'o', 'd', 'e', 'l', '!', '!', '!', '!', '!'});
    enableAi();
    ASSERT_TRUE(analyze());
    ASSERT_TRUE(hotcue(2));
    EXPECT_EQ(hotcue(2)->getLabel(), "Drop");
}

TEST_F(AnalyzerAiCuesTest, AModelThatDoesNotFitFallsBackToTheRules) {
    buildSong();
    setBeats();
    smartdj::nn::Model wrong;
    ASSERT_TRUE(wrong.setInput(3));
    smartdj::nn::ConvLayer l;
    l.inChannels = 3;
    l.outChannels = 2;
    l.weights.assign(6, 0.0f);
    l.bias.assign(2, 0.0f);
    ASSERT_TRUE(wrong.addLayer(l));
    writeModelFile(wrong.serialize());
    enableAi();
    ASSERT_TRUE(analyze());
    ASSERT_TRUE(hotcue(2));
    EXPECT_EQ(hotcue(2)->getLabel(), "Drop");
}

TEST_F(AnalyzerAiCuesTest, MissingModelFileFallsBackToTheRules) {
    buildSong();
    setBeats();
    enableAi();
    ASSERT_TRUE(analyze());
    ASSERT_TRUE(hotcue(2));
    EXPECT_EQ(hotcue(2)->getLabel(), "Drop");
}

TEST_F(AnalyzerAiCuesTest, FeatureFileForTraining) {
    // Build the features of the synthetic song the way the analyzer does.
    smartdj::HopFeatureCollector collector(kSampleRate, kChannels);
    buildSong();
    collector.process(samples.data(), samples.size() / kChannels);
    collector.finish();
    smartdj::FeatureFile file;
    file.features = smartdj::computeBarFeatures(collector.hops(), collector.hopSeconds(), 0.0, kBpm);
    ASSERT_TRUE(file.features.valid);
    file.teacherBar = {16, 32, 40, 56, 0, -1};

    const TrackId id{QVariant(7)};
    const QString path = AnalyzerSmartCues::writeFeatureFile(config(), id, file);
    ASSERT_FALSE(path.isEmpty());
    EXPECT_EQ(path, AnalyzerSmartCues::featureFilePath(config(), id));
    EXPECT_TRUE(QFile::exists(path));

    QFile f(path);
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    smartdj::FeatureFile back;
    std::string error;
    ASSERT_TRUE(smartdj::parseFeatureFile(
            reinterpret_cast<const std::uint8_t*>(bytes.constData()), bytes.size(), &back, &error))
            << error;
    EXPECT_EQ(back.teacherBar, file.teacherBar);
    EXPECT_EQ(back.features.bars, file.features.bars);

    // no id, no file
    EXPECT_TRUE(AnalyzerSmartCues::writeFeatureFile(config(), TrackId(), file).isEmpty());
}

TEST_F(AnalyzerAiCuesTest, DumpAndAiAreSwitches) {
    EXPECT_TRUE(AnalyzerSmartCues::isDumpFeaturesEnabled(config()));  // on by default
    EXPECT_FALSE(AnalyzerSmartCues::isAiCuesEnabled(config()));       // off by default
    config()->setValue(ConfigKey(AnalyzerSmartCues::kConfigGroup, AnalyzerSmartCues::kDumpFeaturesKey), false);
    EXPECT_FALSE(AnalyzerSmartCues::isDumpFeaturesEnabled(config()));
}
