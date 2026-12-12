// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjaicues.h"

#include <algorithm>
#include <cmath>

namespace smartdj {

bool modelFitsCues(const nn::Model& model) {
    return model.valid() && model.inputChannels() == kModelInputChannelCount &&
            model.outputChannels() == kCueClassCount;
}

std::vector<float> runCueModel(const nn::Model& model,
        const BarFeatures& features,
        const Conditioning& conditioning) {
    if (!modelFitsCues(model) || !features.valid) {
        return {};
    }
    const std::vector<float> input = buildModelInput(features, conditioning);
    return model.forward(input.data(), features.bars);
}

namespace {

// Bar index of the strongest value at or above the threshold within
// [from, to), or -1.
int strongestBar(const std::vector<float>& probs, int bars, int cls, int from, int to, float threshold) {
    int best = -1;
    float bestValue = threshold;
    for (int b = std::max(0, from); b < std::min(bars, to); ++b) {
        const float v = probs[static_cast<size_t>(b) * kCueClassCount + cls];
        if (v >= bestValue && (best < 0 || v > bestValue)) {
            best = b;
            bestValue = v;
        }
    }
    return best;
}

struct PadInfo {
    int number;
    const char* label;
    std::uint32_t rgb;
};

constexpr PadInfo kPads[] = {
        {kCueStart, "Start", 0x1FBF4B},
        {kCueDrop, "Drop", 0xE5282E},
        {kCueBreakdown, "Breakdown", 0x1F8FE0},
        {kCueDrop2, "Drop 2", 0xF28C28},
        {kCueMiddle, "Middle", 0xB14EE8},
        {kCueMixOut, "Mix out", 0xF5D90A},
        {kCueEnd, "End", 0x8A8A8A},
};

const PadInfo& pad(int number) {
    for (const PadInfo& p : kPads) {
        if (p.number == number) {
            return p;
        }
    }
    return kPads[0];
}

} // namespace

CueAnalysis aiCues(const nn::Model& model,
        const BarFeatures& features,
        const Conditioning& conditioning,
        double endSeconds,
        double energy,
        const AiCueOptions& options) {
    CueAnalysis result;
    result.energy = std::clamp(energy, 0.0, 1.0);

    const std::vector<float> probs = runCueModel(model, features, conditioning);
    if (probs.empty()) {
        result.note = "model does not fit or the song has no usable features";
        return result;
    }
    const int bars = features.bars;
    const float th = options.threshold;

    // Entry: the model's best entry bar in the first bars, else the first beat.
    int startBar = strongestBar(probs, bars, kClassMixIn, 0, options.startSearchBars, th);
    if (startBar < 0) {
        startBar = 0;
    }
    int dropBar = strongestBar(probs, bars, kClassDrop, 0, bars, th);
    // A breakdown only makes sense after the drop, a second drop after that.
    int breakdownBar = strongestBar(probs, bars, kClassBreakdown, dropBar >= 0 ? dropBar + 1 : 0, bars, th);
    int drop2Bar = breakdownBar >= 0
            ? strongestBar(probs, bars, kClassDrop2, breakdownBar + 1, bars, th)
            : -1;
    int mixOutBar = strongestBar(probs, bars, kClassMixOut, 0, bars, th);
    int middleBar = strongestBar(probs, bars, kClassMiddle, 0, bars, th);

    struct Found {
        int number;
        int bar;
    };
    std::vector<Found> found = {{kCueStart, startBar}};
    if (dropBar >= 0) found.push_back({kCueDrop, dropBar});
    if (breakdownBar >= 0) found.push_back({kCueBreakdown, breakdownBar});
    if (drop2Bar >= 0) found.push_back({kCueDrop2, drop2Bar});
    if (middleBar >= 0) found.push_back({kCueMiddle, middleBar});
    if (mixOutBar >= 0) found.push_back({kCueMixOut, mixOutBar});

    // Nothing but the entry means the model found no structure at all.
    if (found.size() == 1) {
        result.note = "model found no cue above the threshold";
        return result;
    }

    for (const Found& f : found) {
        CueSuggestion c;
        c.hotcueNumber = f.number;
        c.label = options.labelPrefix + pad(f.number).label;
        c.positionSeconds = features.firstBeatSeconds + f.bar * features.barSeconds;
        c.rgb = pad(f.number).rgb;
        result.cues.push_back(c);
    }
    if (endSeconds > 0.0) {
        CueSuggestion end;
        end.hotcueNumber = kCueEnd;
        end.label = options.labelPrefix + pad(kCueEnd).label;
        end.positionSeconds = endSeconds;
        end.rgb = pad(kCueEnd).rgb;
        result.cues.push_back(end);
    }
    std::sort(result.cues.begin(), result.cues.end(),
            [](const CueSuggestion& a, const CueSuggestion& b) {
                return a.hotcueNumber < b.hotcueNumber;
            });
    for (const CueSuggestion& c : result.cues) {
        if (c.hotcueNumber == kCueDrop) {
            result.introEndSeconds = c.positionSeconds;
        } else if (c.hotcueNumber == kCueMixOut) {
            result.outroStartSeconds = c.positionSeconds;
        }
    }
    result.valid = true;
    return result;
}

std::vector<int> teacherBarsFromCues(const CueAnalysis& rules, const BarFeatures& features) {
    std::vector<int> bars(kCueClassCount, -1);
    if (!rules.valid || !features.valid || !(features.barSeconds > 0.0)) {
        return bars;
    }
    const auto toBar = [&](double seconds) {
        const int b = static_cast<int>(std::lround((seconds - features.firstBeatSeconds) / features.barSeconds));
        return std::clamp(b, 0, features.bars - 1);
    };
    for (const CueSuggestion& c : rules.cues) {
        switch (c.hotcueNumber) {
        case kCueStart:
            bars[kClassMixIn] = toBar(c.positionSeconds);
            break;
        case kCueDrop:
            bars[kClassDrop] = toBar(c.positionSeconds);
            break;
        case kCueBreakdown:
            bars[kClassBreakdown] = toBar(c.positionSeconds);
            break;
        case kCueDrop2:
            bars[kClassDrop2] = toBar(c.positionSeconds);
            break;
        case kCueMiddle:
            bars[kClassMiddle] = toBar(c.positionSeconds);
            break;
        case kCueMixOut:
            bars[kClassMixOut] = toBar(c.positionSeconds);
            break;
        default:
            break;
        }
    }
    return bars;
}

} // namespace smartdj
