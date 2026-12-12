// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include <gtest/gtest.h>

#include "library/autodj/smartdjtracksource.h"

using namespace smartdj;

namespace {

RawTrackRow row() {
    RawTrackRow r;
    r.id = 7;
    r.artist = "Anirudh";
    r.title = "Arabic Kuthu";
    r.genre = "Kuthu";
    r.keyId = 22; // A minor
    r.keyText = "Am";
    r.bpm = 98.0;
    r.durationSeconds = 240.0;
    r.sampleRate = 44100;
    r.timesPlayed = 3;
    r.lastPlayedAt = "2026-11-18 20:00:00";
    r.location = "C:/Music/arabic.mp3";
    return r;
}

// Engine samples: two per frame.
double samples(double seconds, int sampleRate = 44100) {
    return seconds * sampleRate * 2;
}

} // namespace

TEST(SmartDjTrackSourceTest, ConvertsTheBasics) {
    const auto t = makeLibraryTrack(row(), {}, 0.8, "Local library");
    EXPECT_EQ(t.profile.id, 7);
    EXPECT_EQ(t.profile.artist, "Anirudh");
    EXPECT_EQ(t.profile.title, "Arabic Kuthu");
    EXPECT_EQ(t.profile.genre, Genre::Kuthu);
    EXPECT_DOUBLE_EQ(t.profile.bpm, 98.0);
    EXPECT_DOUBLE_EQ(t.profile.durationSeconds, 240.0);
    EXPECT_DOUBLE_EQ(t.profile.energy, 0.8);
    EXPECT_EQ(t.playCount, 3);
    EXPECT_EQ(t.lastPlayedAt, "2026-11-18 20:00:00");
    EXPECT_EQ(t.location, "C:/Music/arabic.mp3");
    EXPECT_EQ(t.source, "Local library");
}

TEST(SmartDjTrackSourceTest, KeyFromChromaticId) {
    EXPECT_EQ(keyFromChromaticKeyId(1), (MusicalKey{0, false}));   // C major
    EXPECT_EQ(keyFromChromaticKeyId(12), (MusicalKey{11, false})); // B major
    EXPECT_EQ(keyFromChromaticKeyId(13), (MusicalKey{0, true}));   // C minor
    EXPECT_EQ(keyFromChromaticKeyId(22), (MusicalKey{9, true}));   // A minor
    EXPECT_EQ(keyFromChromaticKeyId(24), (MusicalKey{11, true}));  // B minor
    EXPECT_FALSE(keyFromChromaticKeyId(0));
    EXPECT_FALSE(keyFromChromaticKeyId(25));
    EXPECT_FALSE(keyFromChromaticKeyId(-3));
}

TEST(SmartDjTrackSourceTest, KeyIdWinsOverText) {
    auto r = row();
    r.keyId = 1;       // C major
    r.keyText = "Am";  // would be A minor
    EXPECT_EQ(makeLibraryTrack(r, {}, -1, "x").profile.key, (MusicalKey{0, false}));
}

TEST(SmartDjTrackSourceTest, KeyFallsBackToText) {
    auto r = row();
    r.keyId = 0;
    r.keyText = "8A"; // Camelot A minor
    EXPECT_EQ(makeLibraryTrack(r, {}, -1, "x").profile.key, (MusicalKey{9, true}));
    r.keyText = "";
    EXPECT_FALSE(makeLibraryTrack(r, {}, -1, "x").profile.key.has_value());
}

TEST(SmartDjTrackSourceTest, UnknownEnergyStaysUnknown) {
    EXPECT_LT(makeLibraryTrack(row(), {}, -1.0, "x").profile.energy, 0.0);
    EXPECT_DOUBLE_EQ(makeLibraryTrack(row(), {}, 5.0, "x").profile.energy, 1.0); // clamped
}

TEST(SmartDjTrackSourceTest, BadNumbersAreSanitised) {
    auto r = row();
    r.bpm = -3.0;
    r.durationSeconds = -1.0;
    r.timesPlayed = -5;
    const auto t = makeLibraryTrack(r, {}, -1, "x");
    EXPECT_DOUBLE_EQ(t.profile.bpm, 0.0);
    EXPECT_DOUBLE_EQ(t.profile.durationSeconds, 0.0);
    EXPECT_EQ(t.playCount, 0);
}

TEST(SmartDjTrackSourceTest, HotcuesBecomeSecondsWithOneBasedNumbers) {
    std::vector<RawCue> cues;
    cues.push_back({kRawCueHotCue, samples(0.5), 0, 0, "Start"});
    cues.push_back({kRawCueHotCue, samples(64.0), 0, 2, "Breakdown"});
    const auto t = makeLibraryTrack(row(), cues, -1, "x");
    ASSERT_EQ(t.hotcueSeconds.size(), 2u);
    EXPECT_NEAR(t.hotcueSeconds.at(1), 0.5, 1e-9);
    EXPECT_NEAR(t.hotcueSeconds.at(3), 64.0, 1e-9);
}

TEST(SmartDjTrackSourceTest, DropComesFromTheLabelledHotcue) {
    std::vector<RawCue> cues;
    cues.push_back({kRawCueHotCue, samples(31.0), 0, 5, "drop"}); // any pad, any case
    cues.push_back({kRawCueIntro, samples(0.5), samples(20.0), -1, ""});
    const auto t = makeLibraryTrack(row(), cues, -1, "x");
    ASSERT_TRUE(t.dropSeconds.has_value());
    EXPECT_NEAR(*t.dropSeconds, 31.0, 1e-9);
}

TEST(SmartDjTrackSourceTest, DropFallsBackToIntroEnd) {
    std::vector<RawCue> cues;
    cues.push_back({kRawCueIntro, samples(0.5), samples(31.5), -1, ""});
    const auto t = makeLibraryTrack(row(), cues, -1, "x");
    ASSERT_TRUE(t.introEndSeconds.has_value());
    EXPECT_NEAR(*t.introEndSeconds, 32.0, 1e-9);
    ASSERT_TRUE(t.dropSeconds.has_value());
    EXPECT_NEAR(*t.dropSeconds, 32.0, 1e-9);
}

TEST(SmartDjTrackSourceTest, IntroWithoutLengthHasNoEnd) {
    std::vector<RawCue> cues;
    cues.push_back({kRawCueIntro, samples(0.5), 0.0, -1, ""});
    const auto t = makeLibraryTrack(row(), cues, -1, "x");
    EXPECT_FALSE(t.introEndSeconds.has_value());
    EXPECT_FALSE(t.dropSeconds.has_value());
}

TEST(SmartDjTrackSourceTest, OutroStart) {
    std::vector<RawCue> cues;
    cues.push_back({kRawCueOutro, samples(200.0), samples(30.0), -1, ""});
    const auto t = makeLibraryTrack(row(), cues, -1, "x");
    ASSERT_TRUE(t.outroStartSeconds.has_value());
    EXPECT_NEAR(*t.outroStartSeconds, 200.0, 1e-9);

    // An outro with no start position set is ignored.
    std::vector<RawCue> unset;
    unset.push_back({kRawCueOutro, -1.0, samples(30.0), -1, ""});
    EXPECT_FALSE(makeLibraryTrack(row(), unset, -1, "x").outroStartSeconds.has_value());
}

TEST(SmartDjTrackSourceTest, UsesTheTracksSampleRate) {
    auto r = row();
    r.sampleRate = 48000;
    std::vector<RawCue> cues;
    cues.push_back({kRawCueHotCue, samples(10.0, 48000), 0, 0, ""});
    EXPECT_NEAR(makeLibraryTrack(r, cues, -1, "x").hotcueSeconds.at(1), 10.0, 1e-9);

    r.sampleRate = 0; // unknown: falls back to 44.1 kHz
    EXPECT_NEAR(makeLibraryTrack(r, cues, -1, "x").hotcueSeconds.at(1), 10.0 * 48000 / 44100, 1e-9);
}

TEST(SmartDjTrackSourceTest, IgnoresOtherCueTypesAndUnsetHotcues) {
    std::vector<RawCue> cues;
    cues.push_back({2, samples(5.0), 0, -1, ""});                    // main cue
    cues.push_back({4, samples(6.0), samples(2.0), -1, "loop"});     // loop
    cues.push_back({kRawCueHotCue, -1.0, 0, 1, "unset"});            // not placed
    cues.push_back({kRawCueHotCue, samples(7.0), 0, -1, "nopad"});   // no pad index
    const auto t = makeLibraryTrack(row(), cues, -1, "x");
    EXPECT_TRUE(t.hotcueSeconds.empty());
    EXPECT_FALSE(t.introEndSeconds.has_value());
    EXPECT_FALSE(t.outroStartSeconds.has_value());
}

TEST(SmartDjTrackSourceTest, GenreFromTagFeedsTheProfile) {
    auto r = row();
    r.genre = "Tamil";
    EXPECT_EQ(makeLibraryTrack(r, {}, -1, "x").profile.genre, Genre::TamilBeat);
    r.genre = "";
    EXPECT_EQ(makeLibraryTrack(r, {}, -1, "x").profile.genre, Genre::Unknown);
}

TEST(SmartDjTrackSourceTest, InterfaceCanBeImplemented) {
    struct Fake : ITrackSource {
        std::string name() const override {
            return "Fake";
        }
        std::vector<LibraryTrack> loadTracks() override {
            return {makeLibraryTrack(row(), {}, 0.5, name())};
        }
    } fake;
    const ITrackSource& source = fake;
    EXPECT_EQ(source.name(), "Fake");
    EXPECT_EQ(const_cast<ITrackSource&>(source).loadTracks().size(), 1u);
}
