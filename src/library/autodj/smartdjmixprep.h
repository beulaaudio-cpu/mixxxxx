// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Turns "what is playing on a deck" plus two library songs into the planner's
// inputs and plans the blend. The one thing it gets right so the controller
// does not have to: Auto DJ works in PLAYBACK seconds (file seconds divided by
// the deck's rate), while the library stores FILE seconds. Qt-free.
#pragma once

#include "library/autodj/smartdjplanner.h"
#include "library/autodj/smartdjtracksource.h"

namespace smartdj {

struct DeckSnapshot {
    double positionNorm = 0.0;        // playposition control, 0..1
    double fileDurationSeconds = 0.0; // length of the file
    double rate = 1.0;                // rate ratio (1.0 = own tempo)
    double libraryBpm = 0.0;          // BPM stored in the library (file tempo)
};

// Plans the blend from the playing song into `next`. All times in the result
// that refer to the playing song are playback seconds; incomingStartSeconds
// is a position in the incoming file.
MixPlan planBlend(const DeckSnapshot& playing,
        const LibraryTrack& current,
        const LibraryTrack& next,
        MixLength length,
        double maxPitchPercent = kDefaultMaxPitchPercent);

// Hotcue 1 ("Start") is the first beat of the song, or 0 if it has none.
double firstBeatSeconds(const LibraryTrack& track);

} // namespace smartdj
