// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjkey.h"

using smartdj::keyCompatibility;
using smartdj::MusicalKey;
using smartdj::parseKey;
using smartdj::toCamelot;

TEST(SmartDjKeyTest, ParsesCamelot) {
    EXPECT_EQ(parseKey("8B"), (MusicalKey{0, false})); // C major
    EXPECT_EQ(parseKey("8A"), (MusicalKey{9, true}));  // A minor
    EXPECT_EQ(parseKey("9B"), (MusicalKey{7, false})); // G major
    EXPECT_EQ(parseKey("1B"), (MusicalKey{11, false})); // B major
    EXPECT_EQ(parseKey("12A"), (MusicalKey{1, true}));  // C# minor
}

TEST(SmartDjKeyTest, ParsesOpenKey) {
    EXPECT_EQ(parseKey("1d"), (MusicalKey{0, false})); // C major
    EXPECT_EQ(parseKey("1m"), (MusicalKey{9, true}));  // A minor
    EXPECT_EQ(parseKey("2d"), (MusicalKey{7, false})); // G major
}

TEST(SmartDjKeyTest, ParsesNames) {
    EXPECT_EQ(parseKey("Am"), (MusicalKey{9, true}));
    EXPECT_EQ(parseKey("F#m"), (MusicalKey{6, true}));
    EXPECT_EQ(parseKey("Bb"), (MusicalKey{10, false}));
    EXPECT_EQ(parseKey("C"), (MusicalKey{0, false}));
    EXPECT_EQ(parseKey("A minor"), (MusicalKey{9, true}));
    EXPECT_EQ(parseKey("Eb major"), (MusicalKey{3, false}));
    EXPECT_EQ(parseKey("  g  "), (MusicalKey{7, false}));
}

TEST(SmartDjKeyTest, NamesAndCamelotAgree) {
    // The same key written three ways must parse to the same value.
    EXPECT_EQ(parseKey("Am"), parseKey("8A"));
    EXPECT_EQ(parseKey("Am"), parseKey("1m"));
    EXPECT_EQ(parseKey("C"), parseKey("8B"));
    EXPECT_EQ(parseKey("F#m"), parseKey("11A"));
}

TEST(SmartDjKeyTest, RejectsGarbage) {
    EXPECT_FALSE(parseKey(""));
    EXPECT_FALSE(parseKey("   "));
    EXPECT_FALSE(parseKey("13A"));
    EXPECT_FALSE(parseKey("0B"));
    EXPECT_FALSE(parseKey("H"));
    EXPECT_FALSE(parseKey("hello"));
}

TEST(SmartDjKeyTest, CamelotRoundTrip) {
    for (int tonic = 0; tonic < 12; ++tonic) {
        for (bool minor : {false, true}) {
            const auto pos = toCamelot(MusicalKey{tonic, minor});
            const std::string text = std::to_string(pos.number) + pos.letter;
            EXPECT_EQ(parseKey(text), (MusicalKey{tonic, minor})) << text;
        }
    }
}

TEST(SmartDjKeyTest, CompatibilityScores) {
    const auto am = parseKey("8A");
    EXPECT_DOUBLE_EQ(keyCompatibility(am, parseKey("8A")), 1.0);   // same
    EXPECT_DOUBLE_EQ(keyCompatibility(am, parseKey("9A")), 0.9);   // +1
    EXPECT_DOUBLE_EQ(keyCompatibility(am, parseKey("7A")), 0.9);   // -1
    EXPECT_DOUBLE_EQ(keyCompatibility(am, parseKey("8B")), 0.9);   // relative major
    EXPECT_DOUBLE_EQ(keyCompatibility(am, parseKey("10A")), 0.6);  // +2
    EXPECT_DOUBLE_EQ(keyCompatibility(am, parseKey("2A")), 0.2);   // clash
    // wraps around the wheel: 12A is next to 1A
    EXPECT_DOUBLE_EQ(keyCompatibility(parseKey("12A"), parseKey("1A")), 0.9);
}

TEST(SmartDjKeyTest, UnknownKeyIsNeutral) {
    EXPECT_DOUBLE_EQ(keyCompatibility(std::nullopt, parseKey("8A")), 0.5);
    EXPECT_DOUBLE_EQ(keyCompatibility(parseKey("8A"), std::nullopt), 0.5);
    EXPECT_DOUBLE_EQ(keyCompatibility(std::nullopt, std::nullopt), 0.5);
}

TEST(SmartDjKeyTest, CompatibilityIsSymmetric) {
    for (int a = 1; a <= 12; ++a) {
        for (int b = 1; b <= 12; ++b) {
            for (char la : {'A', 'B'}) {
                for (char lb : {'A', 'B'}) {
                    const auto ka = parseKey(std::to_string(a) + la);
                    const auto kb = parseKey(std::to_string(b) + lb);
                    EXPECT_DOUBLE_EQ(keyCompatibility(ka, kb), keyCompatibility(kb, ka));
                }
            }
        }
    }
}
