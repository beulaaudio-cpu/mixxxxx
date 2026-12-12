// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Teach mode: turns what the DJ did by hand on the two decks (volume, EQ,
// filter, loops, when each song started and stopped) into a TeachedMix, a
// script in bars that the planner can replay on other songs. Qt-free.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "library/autodj/smartdjtransition.h"

namespace smartdj {

struct TeachDeck {
    bool playing = false;
    bool sync = false;
    bool loop = false;
    int loopBeats = 16;
    double vol = 1.0, low = 1.0, mid = 1.0, high = 1.0, filter = 0.5;
    double positionFileSeconds = 0.0;
};
struct TeachSample {
    double t = 0.0;      // seconds
    TeachDeck out;       // the song that was playing
    TeachDeck in;        // the song the DJ brought in
};

struct TeachSong {
    SongShape shape;
    double barPlaybackSeconds = 0.0; // one bar in real time at the deck's tempo
    double durationFileSeconds = 0.0;
};

// Returns nothing when the recording is not a usable transition (too short or
// too long, the new song never played, the old one never left).
std::optional<TeachedMix> convertRecording(const std::vector<TeachSample>& samples,
        const TeachSong& outgoing,
        const TeachSong& incoming);

std::string serializeTeachedMix(const TeachedMix& mix);
std::optional<TeachedMix> parseTeachedMix(const std::string& text);

} // namespace smartdj
