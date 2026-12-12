// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjmixprep.h"

#include <cmath>

#include "library/autodj/smartdjcues.h"

namespace smartdj {

double firstBeatSeconds(const LibraryTrack& track) {
    const auto it = track.hotcueSeconds.find(kCueStart);
    return it != track.hotcueSeconds.end() ? it->second : 0.0;
}

MixPlan planBlend(const DeckSnapshot& playing,
        const LibraryTrack& current,
        const LibraryTrack& next,
        MixLength length,
        double maxPitchPercent) {
    const double rate = (playing.rate > 0.0 && std::isfinite(playing.rate)) ? playing.rate : 1.0;

    OutgoingState out;
    out.durationSeconds = playing.fileDurationSeconds / rate;
    out.positionSeconds = playing.positionNorm * out.durationSeconds;
    out.effectiveBpm = playing.libraryBpm * rate;
    out.firstBeatSeconds = firstBeatSeconds(current) / rate;
    if (current.outroStartSeconds) {
        out.outroStartSeconds = *current.outroStartSeconds / rate;
    }

    IncomingTrack in;
    in.bpm = next.profile.bpm;
    in.durationSeconds = next.profile.durationSeconds;
    in.firstBeatSeconds = firstBeatSeconds(next);
    in.introEndSeconds = next.introEndSeconds;
    in.dropSeconds = next.dropSeconds;

    MixRequest request;
    request.length = length;
    request.trigger = MixTrigger::Auto;
    request.entry = length == MixLength::Full ? MixEntry::Start : MixEntry::Drop;
    request.maxPitchPercent = maxPitchPercent;
    return planMix(out, in, request);
}

} // namespace smartdj
