// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjplanner.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace smartdj {

namespace {

constexpr double kEps = 1e-9;
constexpr int kBeatsPerBar = 4;
constexpr int kFullMinBars = 8;
constexpr int kFullMaxBars = 32;
constexpr int kDefaultIntroBars = 16;

double snapNearest(double t, double first, double bar) {
    return first + std::round((t - first) / bar) * bar;
}

double snapCeil(double t, double first, double bar) {
    return first + std::ceil((t - first) / bar - kEps) * bar;
}

double snapFloor(double t, double first, double bar) {
    return first + std::floor((t - first) / bar + kEps) * bar;
}

void addNote(MixPlan& plan, const std::string& text) {
    if (!plan.note.empty()) {
        plan.note += "; ";
    }
    plan.note += text;
}

MixPlan invalid(const std::string& why) {
    MixPlan plan;
    plan.valid = false;
    plan.note = why;
    return plan;
}

} // namespace

MixPlan planMix(const OutgoingState& out, const IncomingTrack& in, const MixRequest& req) {
    if (!(out.effectiveBpm > 0.0) || !(out.durationSeconds > 0.0) ||
            !(in.bpm > 0.0) || !(in.durationSeconds > 0.0)) {
        return invalid("missing tempo or duration");
    }
    if (!(out.positionSeconds >= 0.0) || out.positionSeconds >= out.durationSeconds) {
        return invalid("outgoing position is outside the song");
    }

    MixPlan plan;
    const double beat = 60.0 / out.effectiveBpm;
    const double bar = kBeatsPerBar * beat;
    const double first = out.firstBeatSeconds;
    const double duration = out.durationSeconds;

    // --- tempo of the incoming deck
    const TempoMatch tempo = matchTempo(in.bpm, out.effectiveBpm, req.maxPitchPercent);
    plan.syncWithinLimit = tempo.withinLimit;
    plan.incomingRate = tempo.withinLimit ? tempo.rate : 1.0;
    if (!tempo.withinLimit) {
        addNote(plan, "tempo gap too large, no sync");
    }

    // The earliest bar boundary we are allowed to start on (never in the past,
    // and not before the incoming deck has had time to load and sync).
    const double startMin =
            snapCeil(out.positionSeconds + req.minLeadSeconds, first, bar);

    // --- how many bars, and where the blend starts
    int bars = 0;
    double desiredStart = startMin;
    double maxLengthSeconds = 0.0; // Quick/Medium window, 0 = none

    const double incomingBarFile = kBeatsPerBar * 60.0 / in.bpm;

    switch (req.length) {
    case MixLength::Quick:
        bars = 4;
        maxLengthSeconds = 60.0;
        break;
    case MixLength::Medium:
        bars = 8;
        maxLengthSeconds = 120.0;
        break;
    case MixLength::Full: {
        const double outroStart = out.outroStartSeconds.value_or(
                duration - kDefaultIntroBars * bar);
        const double outroLength = std::max(0.0, duration - outroStart);
        const double introFile = in.introEndSeconds
                ? std::max(0.0, *in.introEndSeconds - in.firstBeatSeconds)
                : kDefaultIntroBars * incomingBarFile;
        const double introPlayback = introFile / plan.incomingRate;
        const double overlap = std::min(outroLength, introPlayback);
        // Floor to 4-bar steps, between 8 and 32 bars.
        const int overlapBars = static_cast<int>(std::floor(overlap / bar + kEps));
        bars = std::clamp((overlapBars / 4) * 4, kFullMinBars, kFullMaxBars);
        desiredStart = outroStart;
        break;
    }
    }

    switch (req.trigger) {
    case MixTrigger::Auto:
        // Quick/Medium: as soon as possible. Full: at the outro (set above).
        break;
    case MixTrigger::LastMinute:
        desiredStart = duration - 60.0;
        break;
    case MixTrigger::Half:
        desiredStart = duration / 2.0;
        break;
    }

    double start = std::max(snapNearest(desiredStart, first, bar), startMin);

    // Quick/Medium must finish within their window. For Auto the window runs
    // from now, otherwise from the blend start.
    if (maxLengthSeconds > 0.0) {
        const double used = req.trigger == MixTrigger::Auto
                ? std::max(0.0, start - out.positionSeconds)
                : 0.0;
        const int cap = static_cast<int>(std::floor((maxLengthSeconds - used) / bar + kEps));
        if (cap < bars) {
            bars = std::max(1, cap);
            addNote(plan, "shortened to finish inside the time window");
        }
    }

    // Never run past the end of the outgoing song: shrink first by 4 bars for a
    // Full mix (staying at 8 or more if possible), then bar by bar.
    std::vector<int> options;
    if (req.length == MixLength::Full) {
        for (int b = bars; b >= kFullMinBars; b -= 4) {
            options.push_back(b);
        }
        for (int b = std::min(bars, kFullMinBars - 1); b >= 1; --b) {
            options.push_back(b);
        }
    } else {
        for (int b = bars; b >= 1; --b) {
            options.push_back(b);
        }
    }
    bool fitted = false;
    for (int b : options) {
        const double length = b * bar;
        double candidate = start;
        if (candidate + length > duration + kEps) {
            candidate = std::max(startMin, snapFloor(duration - length, first, bar));
        }
        if (candidate + length <= duration + kEps) {
            if (b != bars) {
                addNote(plan, "shortened so the blend ends before the song does");
            } else if (candidate != start) {
                addNote(plan, "moved earlier so the blend ends before the song does");
            }
            start = candidate;
            bars = b;
            fitted = true;
            break;
        }
    }
    if (!fitted) {
        return invalid("not enough time left in the outgoing song to blend");
    }

    plan.blendStartSeconds = start;
    plan.blendBars = bars;
    plan.blendLengthSeconds = bars * bar;

    // --- where the incoming song starts (position in its file)
    const double lengthFile = plan.blendLengthSeconds * plan.incomingRate;
    const double inFirst = std::max(0.0, in.firstBeatSeconds);
    double inStart = inFirst;
    switch (req.entry) {
    case MixEntry::Start:
        inStart = inFirst;
        break;
    case MixEntry::Middle:
        inStart = std::max(inFirst,
                snapNearest(in.durationSeconds / 2.0, in.firstBeatSeconds, incomingBarFile));
        break;
    case MixEntry::Drop:
        if (in.dropSeconds) {
            inStart = snapNearest(*in.dropSeconds - lengthFile, in.firstBeatSeconds, incomingBarFile);
            if (inStart < 0.0) {
                inStart = inFirst;
                addNote(plan, "drop is too early to land at the end of the blend, entering at the start");
            }
        } else {
            addNote(plan, "no drop known, entering at the start");
        }
        break;
    }
    if (inStart + lengthFile > in.durationSeconds + kEps) {
        inStart = std::max(0.0, in.durationSeconds - lengthFile);
        addNote(plan, "incoming song is too short for this entry, moved earlier");
    }
    plan.incomingStartSeconds = inStart;

    plan.valid = true;
    return plan;
}

} // namespace smartdj
