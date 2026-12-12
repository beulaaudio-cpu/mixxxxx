// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Tempo matching with pitch (rate) change, including half/double time. Qt-free.
#pragma once

namespace smartdj {

constexpr double kDefaultMaxPitchPercent = 6.0;

struct TempoMatch {
    // How the source BPM was read: -1 = half time, 0 = as is, +1 = double time.
    // E.g. an 87 BPM song matched to a 174 BPM target uses octave +1: its beats
    // are read as 174 BPM, so only a small pitch change is needed.
    int octave = 0;
    // Rate ratio to apply to the source deck (1.0 = no change).
    double rate = 1.0;
    // Pitch change in percent ((rate - 1) * 100).
    double pitchPercent = 0.0;
    // True if |pitchPercent| <= the allowed maximum and the inputs were valid.
    bool withinLimit = false;
};

// Finds the smallest pitch change that makes `sourceBpm` match `targetBpm`,
// also trying half-time and double-time readings of the source. Ties prefer
// the unchanged octave. Invalid (<= 0) inputs return rate 1 and withinLimit
// false.
TempoMatch matchTempo(double sourceBpm,
        double targetBpm,
        double maxPitchPercent = kDefaultMaxPitchPercent);

} // namespace smartdj
