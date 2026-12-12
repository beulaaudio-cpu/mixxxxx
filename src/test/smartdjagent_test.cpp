// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include <cstring>

#include "library/autodj/smartdjagent.h"

using namespace smartdj;

namespace {

std::vector<IntentType> types(const std::vector<Intent>& v) {
    std::vector<IntentType> out;
    for (const auto& i : v) {
        out.push_back(i.type);
    }
    return out;
}

} // namespace

TEST(SmartDjAgentTest, SourceFileKeepsTamilAsUtf8) {
    // If the compiler misread the source encoding the Tamil keywords would
    // silently stop working, so check the bytes: 6 code points x 3 bytes.
    EXPECT_EQ(std::strlen("குத்து"), 18u);
    EXPECT_EQ(static_cast<unsigned char>("குத்து"[0]), 0xE0);
}

TEST(SmartDjAgentTest, MoodsInEnglish) {
    EXPECT_EQ(parseAgentCommand("peak mood").mood, Mood::Peak);
    EXPECT_EQ(parseAgentCommand("peak mood").type, IntentType::SetMood);
    EXPECT_EQ(parseAgentCommand("warm up").mood, Mood::WarmUp);
    EXPECT_EQ(parseAgentCommand("warmup").mood, Mood::WarmUp);
    EXPECT_EQ(parseAgentCommand("cool down").mood, Mood::CoolDown);
    EXPECT_EQ(parseAgentCommand("calm").mood, Mood::CoolDown);
    EXPECT_EQ(parseAgentCommand("build").mood, Mood::Build);
    EXPECT_EQ(parseAgentCommand("PEAK").mood, Mood::Peak);
}

TEST(SmartDjAgentTest, MoodInTamilScriptAndReplyIsBilingual) {
    const Intent i = parseAgentCommand("உச்சம்");
    EXPECT_EQ(i.type, IntentType::SetMood);
    EXPECT_EQ(i.mood, Mood::Peak);
    EXPECT_NE(i.reply.find("Peak"), std::string::npos);
    EXPECT_NE(i.reply.find("உச்சம்"), std::string::npos);
}

TEST(SmartDjAgentTest, GenresInAnySpelling) {
    for (const char* t : {"kuthu", "koothu", "kuththu", "KUTHU", "குத்து"}) {
        const Intent i = parseAgentCommand(t);
        EXPECT_EQ(i.type, IntentType::ToggleGenre) << t;
        EXPECT_EQ(i.genre, Genre::Kuthu) << t;
    }
    EXPECT_EQ(parseAgentCommand("gaana").genre, Genre::Gaana);
    EXPECT_EQ(parseAgentCommand("கானா").genre, Genre::Gaana);
    EXPECT_EQ(parseAgentCommand("melody").genre, Genre::Melody);
    EXPECT_EQ(parseAgentCommand("retro").genre, Genre::Retro);
    EXPECT_EQ(parseAgentCommand("pazhaya paattu").genre, Genre::Retro);
    EXPECT_EQ(parseAgentCommand("old songs").genre, Genre::Retro);
    EXPECT_EQ(parseAgentCommand("remix").genre, Genre::Remix);
    EXPECT_EQ(parseAgentCommand("folk").genre, Genre::Folk);
    EXPECT_EQ(parseAgentCommand("rap").genre, Genre::Rap);
}

TEST(SmartDjAgentTest, SeveralThingsInOneRequest) {
    const auto v = parseAgentCommands("peak, kuthu, energy up");
    EXPECT_EQ(types(v), (std::vector<IntentType>{IntentType::SetMood, IntentType::ToggleGenre, IntentType::EnergyUp}));
    EXPECT_EQ(v[0].mood, Mood::Peak);
    EXPECT_EQ(v[1].genre, Genre::Kuthu);

    const auto two = parseAgentCommands("kuthu gaana");
    ASSERT_EQ(two.size(), 2u);
    EXPECT_EQ(two[0].genre, Genre::Kuthu);
    EXPECT_EQ(two[1].genre, Genre::Gaana);
}

TEST(SmartDjAgentTest, EnergyUpAndDownInTanglish) {
    EXPECT_EQ(parseAgentCommand("energy up").type, IntentType::EnergyUp);
    EXPECT_EQ(parseAgentCommand("energy down").type, IntentType::EnergyDown);
    EXPECT_EQ(parseAgentCommand("energy jasthi pannu").type, IntentType::EnergyUp);
    EXPECT_EQ(parseAgentCommand("jasthi pannu").type, IntentType::EnergyUp);
    EXPECT_EQ(parseAgentCommand("kammi pannu").type, IntentType::EnergyDown);
    EXPECT_EQ(parseAgentCommand("ஜாஸ்தி").type, IntentType::EnergyUp);
    EXPECT_EQ(parseAgentCommand("குறை").type, IntentType::EnergyDown);
}

TEST(SmartDjAgentTest, WarmUpIsNotEnergyUp) {
    // "up" belongs to "warm up" here.
    const auto v = parseAgentCommands("warm up");
    EXPECT_EQ(types(v), (std::vector<IntentType>{IntentType::SetMood}));
}

TEST(SmartDjAgentTest, NextSong) {
    EXPECT_EQ(parseAgentCommand("next song").type, IntentType::Suggest);
    EXPECT_EQ(parseAgentCommand("adutha paattu").type, IntentType::Suggest);
    EXPECT_EQ(parseAgentCommand("suggest").type, IntentType::Suggest);
    // a filter plus a request to play something
    const auto v = parseAgentCommands("next oru kuthu podu");
    EXPECT_EQ(types(v), (std::vector<IntentType>{IntentType::ToggleGenre, IntentType::Suggest}));
    EXPECT_EQ(v[0].genre, Genre::Kuthu);
}

TEST(SmartDjAgentTest, SearchRequests) {
    Intent i = parseAgentCommand("play vaathi coming");
    EXPECT_EQ(i.type, IntentType::Search);
    EXPECT_EQ(i.query, "vaathi coming");

    i = parseAgentCommand("search arabic kuthu");
    EXPECT_EQ(i.type, IntentType::Search);
    EXPECT_EQ(i.query, "arabic kuthu");

    i = parseAgentCommand("vaathi coming podu");
    EXPECT_EQ(i.type, IntentType::Search);
    EXPECT_EQ(i.query, "vaathi coming");

    i = parseAgentCommand("find ooroda oththa don");
    EXPECT_EQ(i.type, IntentType::Search);
    EXPECT_EQ(i.query, "ooroda oththa don");

    // a bare name that is not a keyword is treated as a song name
    i = parseAgentCommand("singari");
    EXPECT_EQ(i.type, IntentType::Search);
    EXPECT_EQ(i.query, "singari");
}

TEST(SmartDjAgentTest, PlayWithOnlyAKeywordIsAFilterNotASearch) {
    const Intent i = parseAgentCommand("play kuthu");
    EXPECT_EQ(i.type, IntentType::ToggleGenre);
    EXPECT_EQ(i.genre, Genre::Kuthu);
}

TEST(SmartDjAgentTest, PlayWithOneSongWordIsASearch) {
    const Intent i = parseAgentCommand("play bindaas");
    EXPECT_EQ(i.type, IntentType::Search);
    EXPECT_EQ(i.query, "bindaas");
}

TEST(SmartDjAgentTest, MixLengths) {
    EXPECT_EQ(parseAgentCommand("quick mix").type, IntentType::MixQuick);
    EXPECT_EQ(parseAgentCommand("medium mix").type, IntentType::MixMedium);
    EXPECT_EQ(parseAgentCommand("full mix").type, IntentType::MixFull);
    EXPECT_EQ(parseAgentCommand("quick").type, IntentType::MixQuick);
    EXPECT_EQ(parseAgentCommand("full").type, IntentType::MixFull);
    EXPECT_EQ(parseAgentCommand("seekiram mix").type, IntentType::MixQuick);
}

TEST(SmartDjAgentTest, Stages) {
    EXPECT_EQ(parseAgentCommand("wedding").stage, Stage::Wedding);
    EXPECT_EQ(parseAgentCommand("kalyanam").stage, Stage::Wedding);
    EXPECT_EQ(parseAgentCommand("procession").stage, Stage::Procession);
    EXPECT_EQ(parseAgentCommand("oorvalam").stage, Stage::Procession);
    EXPECT_EQ(parseAgentCommand("stage show").stage, Stage::StageShow);
    EXPECT_EQ(parseAgentCommand("dance floor").stage, Stage::DanceFloor);
    const auto v = parseAgentCommands("wedding peak");
    EXPECT_EQ(types(v), (std::vector<IntentType>{IntentType::SetStage, IntentType::SetMood}));
}

TEST(SmartDjAgentTest, ClearGenresAndHelp) {
    EXPECT_EQ(parseAgentCommand("all genres").type, IntentType::ClearGenres);
    EXPECT_EQ(parseAgentCommand("help").type, IntentType::Help);
    EXPECT_EQ(parseAgentCommand("what can you do?").type, IntentType::Help);
    EXPECT_NE(agentHelpText().find("kuthu"), std::string::npos);
}

TEST(SmartDjAgentTest, EmptyAndJunk) {
    EXPECT_TRUE(parseAgentCommands("").empty());
    EXPECT_TRUE(parseAgentCommands("   ,,, ...  ").empty());
    EXPECT_EQ(parseAgentCommand("").type, IntentType::Unknown);
    EXPECT_FALSE(parseAgentCommand("").reply.empty());
}

TEST(SmartDjAgentTest, EveryIntentHasAReply) {
    for (const char* t : {"peak", "kuthu", "energy up", "next", "quick mix", "wedding", "all genres", "singari"}) {
        for (const Intent& i : parseAgentCommands(t)) {
            EXPECT_FALSE(i.reply.empty()) << t;
        }
    }
}

TEST(SmartDjAgentTest, NamesForThePanel) {
    EXPECT_STREQ(moodName(Mood::WarmUp), "Warm-up");
    EXPECT_STREQ(stageName(Stage::Procession), "Procession");
}
