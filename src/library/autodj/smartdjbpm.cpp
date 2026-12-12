// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjbpm.h"

#include <cmath>

namespace smartdj {

TempoMatch matchTempo(double sourceBpm, double targetBpm, double maxPitchPercent) {
    TempoMatch result;
    if (!(sourceBpm > 0.0) || !(targetBpm > 0.0) || !std::isfinite(sourceBpm) ||
            !std::isfinite(targetBpm)) {
        return result;
    }

    struct Candidate {
        int octave;
        double factor;
    };
    // Order matters: the unchanged reading wins ties.
    static constexpr Candidate kCandidates[] = {{0, 1.0}, {1, 2.0}, {-1, 0.5}};

    double bestError = 0.0;
    bool haveBest = false;
    for (const Candidate& c : kCandidates) {
        const double rate = targetBpm / (sourceBpm * c.factor);
        const double error = std::abs(rate - 1.0);
        // A later candidate must be clearly better (more than 0.01 percent)
        // to replace an earlier one.
        if (!haveBest || error < bestError - 1e-4) {
            haveBest = true;
            bestError = error;
            result.octave = c.octave;
            result.rate = rate;
        }
    }
    result.pitchPercent = (result.rate - 1.0) * 100.0;
    result.withinLimit = std::abs(result.pitchPercent) <= maxPitchPercent + 1e-9;
    return result;
}

} // namespace smartdj
