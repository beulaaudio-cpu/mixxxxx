// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjcues.h"

#include <algorithm>
#include <cmath>

namespace smartdj {

// ------------------------------------------------------------ collector

LoudnessCollector::LoudnessCollector(int sampleRate, int channels, double hopSeconds)
        : m_sampleRate(std::max(1, sampleRate)),
          m_channels(std::max(1, channels)),
          m_hopFrames(std::max<std::size_t>(
                  1, static_cast<std::size_t>(hopSeconds * std::max(1, sampleRate)))) {
}

void LoudnessCollector::process(const float* interleaved, std::size_t frames) {
    if (interleaved == nullptr) {
        return;
    }
    for (std::size_t f = 0; f < frames; ++f) {
        double sum = 0.0;
        for (int c = 0; c < m_channels; ++c) {
            const double v = interleaved[f * m_channels + c];
            sum += v * v;
        }
        m_sumSquares += sum / m_channels;
        if (++m_framesInHop == m_hopFrames) {
            m_hops.push_back(static_cast<float>(std::sqrt(m_sumSquares / m_framesInHop)));
            m_sumSquares = 0.0;
            m_framesInHop = 0;
        }
    }
}

void LoudnessCollector::finish() {
    if (m_framesInHop > 0) {
        m_hops.push_back(static_cast<float>(std::sqrt(m_sumSquares / m_framesInHop)));
        m_sumSquares = 0.0;
        m_framesInHop = 0;
    }
}

// ------------------------------------------------------------ generator

namespace {

constexpr int kBeatsPerBar = 4;
constexpr int kMinBars = 16;           // shorter tracks fail safe
constexpr double kHighThreshold = 0.55;
constexpr int kMinRunBars = 2;         // shorter runs are merged
constexpr int kMinSectionBars = 4;     // a "section" must be at least this long
constexpr double kMinDynamicRange = 0.02; // below this the track is flat
constexpr double kSilenceFraction = 0.02;

struct Run {
    int start;   // bar index
    int length;  // bars
    bool high;
};

double percentile(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    const double pos = p * (v.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(pos));
    const size_t hi = static_cast<size_t>(std::ceil(pos));
    return v[lo] + (v[hi] - v[lo]) * (pos - lo);
}

std::vector<Run> buildRuns(const std::vector<bool>& high) {
    std::vector<Run> runs;
    for (size_t i = 0; i < high.size(); ++i) {
        if (!runs.empty() && runs.back().high == high[i]) {
            ++runs.back().length;
        } else {
            runs.push_back({static_cast<int>(i), 1, high[i]});
        }
    }
    return runs;
}

// Flips runs shorter than kMinRunBars into their neighbours, repeatedly.
void mergeShortRuns(std::vector<bool>& high) {
    for (int guard = 0; guard < 64; ++guard) {
        const std::vector<Run> runs = buildRuns(high);
        bool changed = false;
        for (const Run& r : runs) {
            if (r.length < kMinRunBars && runs.size() > 1) {
                for (int i = 0; i < r.length; ++i) {
                    high[r.start + i] = !r.high;
                }
                changed = true;
                break; // rebuild runs after every change
            }
        }
        if (!changed) {
            return;
        }
    }
}

} // namespace

CueAnalysis generateCues(const CueGeneratorInput& in) {
    CueAnalysis result;

    if (in.hopLoudness.empty() || !(in.hopSeconds > 0.0) || !(in.bpm > 0.0) ||
            !std::isfinite(in.bpm)) {
        result.note = "no audio or no tempo";
        return result;
    }

    const double barSeconds = kBeatsPerBar * 60.0 / in.bpm;
    const double duration = in.hopLoudness.size() * in.hopSeconds;
    const double first = std::max(0.0, in.firstBeatSeconds);

    // Rough energy from the loud part of the song (RMS 0.4 is very loud).
    {
        std::vector<double> all(in.hopLoudness.begin(), in.hopLoudness.end());
        result.energy = std::clamp(percentile(all, 0.9) * 2.5, 0.0, 1.0);
    }

    const int totalBars = static_cast<int>(std::floor((duration - first) / barSeconds));
    if (totalBars < kMinBars) {
        result.note = "track too short for cues";
        return result;
    }

    // --- loudness per bar on the beat grid
    std::vector<double> bar(totalBars, 0.0);
    for (int b = 0; b < totalBars; ++b) {
        const double t0 = first + b * barSeconds;
        const double t1 = t0 + barSeconds;
        const size_t h0 = static_cast<size_t>(std::floor(t0 / in.hopSeconds));
        const size_t h1 = std::min(in.hopLoudness.size(),
                static_cast<size_t>(std::ceil(t1 / in.hopSeconds)));
        double sum = 0.0;
        size_t n = 0;
        for (size_t h = h0; h < h1; ++h) {
            sum += in.hopLoudness[h];
            ++n;
        }
        bar[b] = n > 0 ? sum / n : 0.0;
    }

    // --- normalise within the track (5th to 95th percentile)
    const double lo = percentile(bar, 0.05);
    const double hi = percentile(bar, 0.95);
    if (hi - lo < kMinDynamicRange) {
        result.note = "track is flat, no sections found";
        return result;
    }
    for (double& v : bar) {
        v = std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
    }

    // --- smooth, threshold, merge short runs
    std::vector<double> smooth(totalBars);
    for (int b = 0; b < totalBars; ++b) {
        const double left = bar[std::max(0, b - 1)];
        const double right = bar[std::min(totalBars - 1, b + 1)];
        smooth[b] = 0.25 * left + 0.5 * bar[b] + 0.25 * right;
    }
    std::vector<bool> high(totalBars);
    for (int b = 0; b < totalBars; ++b) {
        high[b] = smooth[b] >= kHighThreshold;
    }
    mergeShortRuns(high);
    const std::vector<Run> runs = buildRuns(high);

    // --- derive the cues (positions in bars from the first beat)
    const auto barToSeconds = [&](int b) { return first + b * barSeconds; };
    struct Found {
        int number;
        const char* label;
        int bar;
        std::uint32_t rgb;
    };
    std::vector<Found> found;

    found.push_back({kCueStart, "Start", 0, 0x1FBF4B});

    // Drop: first high run of at least 4 bars; if the track starts loud, bar 8;
    // if there is no such run, bar 16.
    int dropRunIndex = -1;
    int dropBar = -1;
    if (runs.front().high) {
        dropBar = 8;
    } else {
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].high && runs[i].length >= kMinSectionBars) {
                dropRunIndex = static_cast<int>(i);
                dropBar = runs[i].start;
                break;
            }
        }
        if (dropBar < 0) {
            dropBar = 16;
        }
    }
    if (dropBar < totalBars) {
        found.push_back({kCueDrop, "Drop", dropBar, 0xE5282E});
    }

    // Breakdown: next low run of 4+ bars after the drop. Drop 2: the high run
    // after that.
    size_t searchFrom = 0;
    if (dropRunIndex >= 0) {
        searchFrom = static_cast<size_t>(dropRunIndex) + 1;
    } else {
        // Drop was a fixed bar: continue after the run that contains it.
        for (size_t i = 0; i < runs.size(); ++i) {
            if (runs[i].start + runs[i].length > dropBar) {
                searchFrom = i + 1;
                break;
            }
        }
    }
    int breakdownRunIndex = -1;
    for (size_t i = searchFrom; i < runs.size(); ++i) {
        if (!runs[i].high && runs[i].length >= kMinSectionBars) {
            breakdownRunIndex = static_cast<int>(i);
            found.push_back({kCueBreakdown, "Breakdown", runs[i].start, 0x1F8FE0});
            break;
        }
    }
    if (breakdownRunIndex >= 0) {
        for (size_t i = static_cast<size_t>(breakdownRunIndex) + 1; i < runs.size(); ++i) {
            if (runs[i].high && runs[i].length >= kMinSectionBars) {
                found.push_back({kCueDrop2, "Drop 2", runs[i].start, 0xF28C28});
                break;
            }
        }
    }

    // Mix out: start of a trailing low run, otherwise the last 16 bars.
    int mixOutBar;
    const Run& lastRun = runs.back();
    if (!lastRun.high && lastRun.length >= kMinSectionBars) {
        mixOutBar = lastRun.start;
    } else {
        mixOutBar = std::max(0, totalBars - 16);
    }
    found.push_back({kCueMixOut, "Mix out", mixOutBar, 0xF5D90A});

    // Middle: an 8-bar phrase near the middle, skipped if another cue is within
    // 4 bars of it.
    {
        const int middleBar = static_cast<int>(std::round(totalBars / 2.0 / 8.0)) * 8;
        bool clash = middleBar <= 0 || middleBar >= totalBars;
        for (const Found& f : found) {
            if (std::abs(f.bar - middleBar) <= kMinSectionBars) {
                clash = true;
            }
        }
        if (!clash) {
            found.push_back({kCueMiddle, "Middle", middleBar, 0xB14EE8});
        }
    }

    // End: the last sound in the file.
    {
        double peak = 0.0;
        for (float v : in.hopLoudness) {
            peak = std::max(peak, static_cast<double>(v));
        }
        size_t lastLoud = 0;
        for (size_t h = 0; h < in.hopLoudness.size(); ++h) {
            if (in.hopLoudness[h] > peak * kSilenceFraction) {
                lastLoud = h;
            }
        }
        const double endSeconds = (lastLoud + 1) * in.hopSeconds;
        CueSuggestion end;
        end.hotcueNumber = kCueEnd;
        end.label = "End";
        end.positionSeconds = std::min(endSeconds, duration);
        end.rgb = 0x8A8A8A;
        // Added after the sorted loop below because it is not on the bar grid.
        result.cues.push_back(end);
    }

    for (const Found& f : found) {
        CueSuggestion c;
        c.hotcueNumber = f.number;
        c.label = f.label;
        c.positionSeconds = barToSeconds(f.bar);
        c.rgb = f.rgb;
        result.cues.push_back(c);
    }
    std::sort(result.cues.begin(), result.cues.end(),
            [](const CueSuggestion& a, const CueSuggestion& b) {
                return a.hotcueNumber < b.hotcueNumber;
            });

    // Intro end = the drop, outro start = the mix-out point.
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

} // namespace smartdj
