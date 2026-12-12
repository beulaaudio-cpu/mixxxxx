// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// AI hot cues: runs the MixNet-Tiny model over the bars of a song and turns
// its per-bar probabilities into the seven DJ cues. Qt-free.
#pragma once

#include <vector>

#include "library/autodj/smartdjcues.h"
#include "library/autodj/smartdjfeatures.h"
#include "library/autodj/smartdjnn.h"

namespace smartdj {

struct AiCueOptions {
    float threshold = 0.5f;          // a bar needs at least this probability
    int startSearchBars = 32;        // the entry ("Start") is looked for in the first bars
    std::string labelPrefix = "AI "; // marks cues made by the model, e.g. "AI Drop"
};

// True if the model has the shape this code needs.
bool modelFitsCues(const nn::Model& model);

// Per-bar probabilities of every class: bars x kCueClassCount, row-major.
// Empty if the model does not fit or the features are not valid.
std::vector<float> runCueModel(const nn::Model& model,
        const BarFeatures& features,
        const Conditioning& conditioning);

// The model's cues. `endSeconds` is the last audible sound (not predicted by
// the model); `energy` is the 0..1 estimate to pass through. valid is false
// when the model does not fit or finds nothing at all.
CueAnalysis aiCues(const nn::Model& model,
        const BarFeatures& features,
        const Conditioning& conditioning,
        double endSeconds,
        double energy,
        const AiCueOptions& options = {});

// The bars the rule-based generator picked, per class, as weak training
// labels for the first model (-1 = none). Only classes the rules produce are
// filled; the mix-in class gets the Start cue.
std::vector<int> teacherBarsFromCues(const CueAnalysis& rules, const BarFeatures& features);

} // namespace smartdj
