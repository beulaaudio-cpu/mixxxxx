// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Mix planner: decides when the blend starts, how long it is, where the
// incoming song starts and at what rate. Qt-free, pure function.
//
// All outgoing times are playback seconds (already divided by deck rate), as
// used by Auto DJ. Incoming times are positions in the incoming file.
#pragma once

#include <optional>
#include <string>

#include "library/autodj/smartdjbpm.h"

namespace smartdj {

enum class MixLength {
    Quick,   // 4 bars, finishes within 60 s
    Medium,  // 8 bars, finishes within 120 s
    Full,    // natural position, from the overlap of outro and intro
};

enum class MixTrigger {
    Auto,        // Quick/Medium: as soon as possible. Full: at the outro.
    LastMinute,  // when the last minute of the outgoing song starts
    Half,        // at half of the outgoing song
};

enum class MixEntry {
    Start,   // incoming song starts at its beginning (intro)
    Middle,  // incoming song starts in its middle
    Drop,    // incoming song is cued so its first drop lands as the blend ends
};

struct OutgoingState {
    double positionSeconds = 0.0;    // current playback position
    double durationSeconds = 0.0;
    double effectiveBpm = 0.0;       // BPM after the deck rate is applied
    double firstBeatSeconds = 0.0;   // playback seconds of the first beat
    std::optional<double> outroStartSeconds;
};

struct IncomingTrack {
    double bpm = 0.0;                // detected BPM of the file
    double durationSeconds = 0.0;
    double firstBeatSeconds = 0.0;   // position in the file
    std::optional<double> introEndSeconds;
    std::optional<double> dropSeconds;
};

struct MixRequest {
    MixLength length = MixLength::Medium;
    MixTrigger trigger = MixTrigger::Auto;
    MixEntry entry = MixEntry::Start;
    double maxPitchPercent = kDefaultMaxPitchPercent;
    // The blend never starts sooner than this after "now" (time to load,
    // sync and start the incoming deck).
    double minLeadSeconds = 4.0;
};

struct MixPlan {
    bool valid = false;
    double blendStartSeconds = 0.0;     // outgoing playback seconds
    double blendLengthSeconds = 0.0;
    int blendBars = 0;                  // length in bars (0 if not whole bars)
    double incomingStartSeconds = 0.0;  // position in the incoming file
    double incomingRate = 1.0;          // rate ratio for the incoming deck
    bool syncWithinLimit = false;       // false: do not sync, rate stays 1.0
    std::string note;                   // why invalid / what was adjusted
};

MixPlan planMix(const OutgoingState& outgoing,
        const IncomingTrack& incoming,
        const MixRequest& request);

} // namespace smartdj
