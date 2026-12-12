// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <QFile>

#include "library/autodj/smartdjneuralintent.h"
#include "test/mixxxtest.h"

using namespace smartdj;

namespace {

bool has(const std::vector<Intent>& v, IntentType t) {
    for (const auto& i : v) {
        if (i.type == t) {
            return true;
        }
    }
    return false;
}

const Intent* find(const std::vector<Intent>& v, IntentType t) {
    for (const auto& i : v) {
        if (i.type == t) {
            return &i;
        }
    }
    return nullptr;
}

} // namespace

TEST(SmartDjNeuralIntentTest, EncodesCharactersAsOneHot) {
    int steps = 0;
    const auto x = encodeIntentText("Ab 1", &steps);
    ASSERT_EQ(steps, 4);
    ASSERT_EQ(x.size(), static_cast<size_t>(kIntentMaxLen) * kIntentVocab); // padded
    EXPECT_FLOAT_EQ(x[0 * kIntentVocab + ('A' - 32)], 1.0f);
    EXPECT_FLOAT_EQ(x[1 * kIntentVocab + ('b' - 32)], 1.0f);
    EXPECT_FLOAT_EQ(x[2 * kIntentVocab + 0], 1.0f); // space
    for (int t = 0; t < 5; ++t) {
        const float expected = t < 4 ? 1.0f : 0.0f; // the rest is padding
        float sum = 0;
        for (int c = 0; c < kIntentVocab; ++c) {
            sum += x[static_cast<size_t>(t) * kIntentVocab + c];
        }
        EXPECT_FLOAT_EQ(sum, expected);
    }
}

TEST(SmartDjNeuralIntentTest, TamilAndOtherCharactersHaveTheirOwnBuckets) {
    int steps = 0;
    const auto x = encodeIntentText("க\xC3\xA9", &steps); // Tamil KA, then e-acute
    ASSERT_EQ(steps, 2);
    EXPECT_FLOAT_EQ(x[0 * kIntentVocab + 95 + (0x0B95 - 0x0B80)], 1.0f);
    EXPECT_FLOAT_EQ(x[1 * kIntentVocab + 95 + 128], 1.0f);
}

TEST(SmartDjNeuralIntentTest, LongTextIsCutAndBadUtf8IsSafe) {
    int steps = 0;
    encodeIntentText(std::string(500, 'a'), &steps);
    EXPECT_EQ(steps, kIntentMaxLen);
    encodeIntentText(std::string("\xFF\xFE\xE0"), &steps);
    EXPECT_EQ(steps, 3);
    encodeIntentText("", &steps);
    EXPECT_EQ(steps, 0);
}

TEST(SmartDjNeuralIntentTest, WrongModelShapeFindsNothing) {
    nn::Model m;
    ASSERT_TRUE(m.setInput(3));
    nn::ConvLayer l;
    l.inChannels = 3;
    l.outChannels = 2;
    l.weights.assign(6, 0.0f);
    l.bias.assign(2, 0.0f);
    ASSERT_TRUE(m.addLayer(l));
    EXPECT_FALSE(modelFitsIntent(m));
    EXPECT_TRUE(neuralIntents(m, "peak").empty());
    EXPECT_TRUE(neuralIntents(nn::Model(), "peak").empty());
}

// The model trained by tools/smartdj/train_intent.py and shipped in res/smartdj/.
class SmartDjNeuralIntentModelTest : public MixxxTest {
  protected:
    void SetUp() override {
        QFile f(config()->getResourcePath() + QStringLiteral("smartdj/intent.sdjm"));
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << "res/smartdj/intent.sdjm is missing";
        const QByteArray bytes = f.readAll();
        std::string error;
        auto parsed = nn::Model::parse(
                reinterpret_cast<const std::uint8_t*>(bytes.constData()), bytes.size(), &error);
        ASSERT_TRUE(parsed.has_value()) << error;
        model = std::move(*parsed);
        ASSERT_TRUE(modelFitsIntent(model));
    }
    nn::Model model;
};

TEST_F(SmartDjNeuralIntentModelTest, IsSmall) {
    EXPECT_LT(model.parameterCount(), 100000u);
}

TEST_F(SmartDjNeuralIntentModelTest, UnderstandsSeveralThingsInOneRequest) {
    const auto v = neuralIntents(model, "peak mood, kuthu, energy up");
    const Intent* mood = find(v, IntentType::SetMood);
    const Intent* genre = find(v, IntentType::ToggleGenre);
    ASSERT_NE(mood, nullptr);
    ASSERT_NE(genre, nullptr);
    EXPECT_EQ(mood->mood, Mood::Peak);
    EXPECT_EQ(genre->genre, Genre::Kuthu);
    EXPECT_TRUE(has(v, IntentType::EnergyUp));
    EXPECT_FALSE(mood->reply.empty());
}

TEST_F(SmartDjNeuralIntentModelTest, TanglishAndTypos) {
    EXPECT_TRUE(has(neuralIntents(model, "kammi pannu"), IntentType::EnergyDown));
    EXPECT_TRUE(has(neuralIntents(model, "energy jasthi pannu"), IntentType::EnergyUp));
    // a typo: "pekk" for "peak"
    const auto v = neuralIntents(model, "pekk kuthu");
    const Intent* mood = find(v, IntentType::SetMood);
    ASSERT_NE(mood, nullptr);
    EXPECT_EQ(mood->mood, Mood::Peak);
    EXPECT_NE(find(v, IntentType::ToggleGenre), nullptr);
}

TEST_F(SmartDjNeuralIntentModelTest, NextSongWithAGenre) {
    const auto v = neuralIntents(model, "next oru kuthu podu");
    EXPECT_TRUE(has(v, IntentType::Suggest));
    const Intent* g = find(v, IntentType::ToggleGenre);
    ASSERT_NE(g, nullptr);
    EXPECT_EQ(g->genre, Genre::Kuthu);
    // the stray "search" the network also guesses is dropped when other things were found
    EXPECT_FALSE(has(v, IntentType::Search));
}

TEST_F(SmartDjNeuralIntentModelTest, SongRequestsAreSearches) {
    const auto v = neuralIntents(model, "play vaathi coming");
    ASSERT_TRUE(has(v, IntentType::Search));
    EXPECT_EQ(find(v, IntentType::Search)->query, "play vaathi coming"); // the rules cut the name out later
}

TEST_F(SmartDjNeuralIntentModelTest, MixLengthsAndHelp) {
    EXPECT_TRUE(has(neuralIntents(model, "quick mix"), IntentType::MixQuick));
    EXPECT_TRUE(has(neuralIntents(model, "full mix"), IntentType::MixFull));
    EXPECT_TRUE(has(neuralIntents(model, "help"), IntentType::Help));
}

TEST_F(SmartDjNeuralIntentModelTest, TamilScript) {
    const auto v = neuralIntents(model, "குத்து");
    const Intent* g = find(v, IntentType::ToggleGenre);
    ASSERT_NE(g, nullptr);
    EXPECT_EQ(g->genre, Genre::Kuthu);
}

TEST_F(SmartDjNeuralIntentModelTest, EmptyTextGivesNothing) {
    EXPECT_TRUE(neuralIntents(model, "").empty());
}
