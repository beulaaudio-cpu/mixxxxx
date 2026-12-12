// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjtransition.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace smartdj {

namespace {

float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

float median(std::vector<float> v) {
    if (v.empty()) {
        return 0.0f;
    }
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + mid, v.end());
    return v[mid];
}

float at(const BarFeatures& f, int bar, int channel) {
    return f.values[static_cast<size_t>(bar) * kAudioChannelCount + channel];
}

void ramp(std::vector<ControlTrack>& tracks, Control c, double b0, double v0, double b1, double v1) {
    for (ControlTrack& t : tracks) {
        if (t.control == c) {
            t.keys.push_back({b0, v0});
            t.keys.push_back({b1, v1});
            return;
        }
    }
    ControlTrack t;
    t.control = c;
    t.keys = {{b0, v0}, {b1, v1}};
    tracks.push_back(t);
}

// Appends a point to a control, keeping its keys sorted by bar.
void key(std::vector<ControlTrack>& tracks, Control c, double bar, double value) {
    for (ControlTrack& t : tracks) {
        if (t.control == c) {
            t.keys.push_back({bar, value});
            std::stable_sort(t.keys.begin(), t.keys.end(),
                    [](const Keyframe& a, const Keyframe& b) { return a.bar < b.bar; });
            return;
        }
    }
    ControlTrack t;
    t.control = c;
    t.keys = {{bar, value}};
    tracks.push_back(t);
}

} // namespace

const char* techniqueName(Technique t) {
    switch (t) {
    case Technique::DoubleLoop:
        return "Double loop";
    case Technique::LoopBridge:
        return "Loop bridge";
    case Technique::BassSwapBlend:
        return "Bass-swap blend";
    case Technique::SpectralFade:
        return "Sound-match fade";
    case Technique::EchoCut:
        return "Filter cut";
    case Technique::Taught:
        return "Your style";
    case Technique::StemBridge:
        return "Stem bridge";
    case Technique::AcapellaSwap:
        return "Acapella swap";
    case Technique::Count:
        break;
    }
    return "?";
}

double restValue(Control c) {
    if (c >= Control::ADrums) {
        return 1.0;
    }
    return (c == Control::AFilter || c == Control::BFilter) ? 0.5 : 1.0;
}

double evaluate(const std::vector<ControlTrack>& tracks, Control control, double bar) {
    for (const ControlTrack& t : tracks) {
        if (t.control != control || t.keys.empty()) {
            continue;
        }
        if (bar <= t.keys.front().bar) {
            return t.keys.front().value;
        }
        for (size_t i = 1; i < t.keys.size(); ++i) {
            if (bar <= t.keys[i].bar) {
                const Keyframe& a = t.keys[i - 1];
                const Keyframe& b = t.keys[i];
                const double span = b.bar - a.bar;
                if (span <= 1e-9) {
                    return b.value;
                }
                return a.value + (b.value - a.value) * (bar - a.bar) / span;
            }
        }
        return t.keys.back().value;
    }
    return restValue(control);
}

// ------------------------------------------------------------------ shape
SongShape analyzeShape(const BarFeatures& f, const std::vector<float>* vocalPerBar) {
    SongShape s;
    if (!f.valid || f.bars < 8 || f.barSeconds <= 0.0 ||
            f.values.size() < static_cast<size_t>(f.bars) * kAudioChannelCount) {
        return s;
    }
    s.bars = f.bars;
    s.firstBeatSeconds = f.firstBeatSeconds;
    s.barSeconds = f.barSeconds;
    std::vector<float> sLow(f.bars), sMid(f.bars), zc(f.bars), onset(f.bars), loud(f.bars);
    for (int b = 0; b < f.bars; ++b) {
        const float lo = at(f, b, kBandLow), mi = at(f, b, kBandMid), hi = at(f, b, kBandHigh);
        const float tot = lo + mi + hi + 1e-6f;
        sLow[b] = lo / tot;
        sMid[b] = mi / tot;
        zc[b] = at(f, b, kZeroCross);
        onset[b] = at(f, b, kOnset);
        loud[b] = at(f, b, kLoudMean);
    }
    const float mLow = median(sLow), mMid = median(sMid), mZc = median(zc) + 1e-6f;
    const float mOnset = median(onset) + 1e-6f, mLoud = median(loud) + 1e-6f;
    std::vector<float> sortedLoud = loud;
    std::sort(sortedLoud.begin(), sortedLoud.end());
    const float p90 = sortedLoud[static_cast<size_t>(sortedLoud.size() * 0.9)] + 1e-6f;

    s.beatOnly.resize(f.bars);
    s.density.resize(f.bars);
    s.voiceish.resize(f.bars);
    for (int b = 0; b < f.bars; ++b) {
        s.density[b] = clamp01(loud[b] / p90);
        // Beat-only: the low end carries more than usual, the mids (melody, voice,
        // keyboard, violin, guitar) carry less, the sound is not noisy, and the
        // bar is not silent.
        float score = 0.5f + 2.2f * (sLow[b] - mLow) - 2.2f * (sMid[b] - mMid) -
                0.25f * (zc[b] / mZc - 1.0f) + 0.08f * std::min(2.0f, onset[b] / mOnset - 1.0f);
        if (loud[b] < 0.3f * mLoud) {
            score *= 0.3f; // silence is not a beat
        }
        s.beatOnly[b] = clamp01(score);
        s.voiceish[b] = clamp01(0.5f + 2.2f * (sMid[b] - mMid) + 0.2f * (zc[b] / mZc - 1.0f));
    }
    // The vocal stem tells exactly where the singing is: a bar with a voice is no beat-only bar.
    if (vocalPerBar && static_cast<int>(vocalPerBar->size()) == f.bars) {
        s.vocal = *vocalPerBar;
        for (int b = 0; b < f.bars; ++b) {
            const float v = clamp01(s.vocal[b]);
            s.beatOnly[b] = clamp01(s.beatOnly[b] * (1.0f - 0.8f * v));
            s.voiceish[b] = std::max(s.voiceish[b], v);
        }
    }
    return s;
}

std::vector<LoopWindow> findBeatLoops(
        const SongShape& s, int bars, int fromBar, int toBar, float minScore) {
    std::vector<LoopWindow> out;
    if (!s.valid() || bars < 1) {
        return out;
    }
    fromBar = std::max(0, fromBar);
    toBar = std::min(s.bars, toBar);
    for (int b = fromBar; b + bars <= toBar; ++b) {
        float sum = 0.0f, minDensity = 1.0f;
        for (int k = 0; k < bars; ++k) {
            sum += s.beatOnly[b + k];
            minDensity = std::min(minDensity, s.density[b + k]);
        }
        const float mean = sum / bars;
        if (mean >= minScore && minDensity >= 0.25f) {
            out.push_back({b, bars, mean});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const LoopWindow& a, const LoopWindow& b) {
        return a.score > b.score;
    });
    return out;
}

float featureContinuity(const BarFeatures& a, int aJoin, const BarFeatures& b, int bBar) {
    constexpr int kWin = 4;
    if (!a.valid || !b.valid || aJoin < kWin || aJoin > a.bars || bBar < 0 || bBar + kWin > b.bars) {
        return 0.5f;
    }
    const int channels[] = {kLoudMean, kBandLow, kBandMid, kBandHigh, kOnset, kTilt};
    float dist = 0.0f;
    for (const int c : channels) {
        float ma = 0.0f, mb = 0.0f;
        for (int k = 0; k < kWin; ++k) {
            ma += at(a, aJoin - kWin + k, c);
            mb += at(b, bBar + k, c);
        }
        ma /= kWin;
        mb /= kWin;
        dist += std::fabs(ma - mb) / (std::fabs(ma) + std::fabs(mb) + 1e-6f);
    }
    return clamp01(1.0f - dist / static_cast<float>(sizeof(channels) / sizeof(channels[0])));
}

bool modelFitsTransition(const nn::Model& model) {
    return model.valid() && model.inputChannels() == kTransitionChannels && model.outputChannels() == 1;
}

float transitionFit(const nn::Model& model, const BarFeatures& a, int aJoin, const BarFeatures& b, int bBar) {
    constexpr int kWin = kTransitionWindow;
    if (!modelFitsTransition(model) || !a.valid || !b.valid || aJoin < kWin || aJoin > a.bars ||
            bBar < 0 || bBar + kWin > b.bars) {
        return 0.5f;
    }
    std::vector<float> x(static_cast<size_t>(2 * kWin) * kTransitionChannels);
    for (int k = 0; k < kWin; ++k) {
        for (int c = 0; c < kTransitionChannels; ++c) {
            x[static_cast<size_t>(k) * kTransitionChannels + c] = at(a, aJoin - kWin + k, c);
            x[static_cast<size_t>(kWin + k) * kTransitionChannels + c] = at(b, bBar + k, c);
        }
    }
    const std::vector<float> y = model.forward(x.data(), 2 * kWin);
    if (y.empty()) {
        return 0.5f;
    }
    float sum = 0.0f;
    for (const float v : y) {
        sum += v;
    }
    return clamp01(sum / static_cast<float>(y.size()));
}

// ---------------------------------------------------------------- planning
namespace {

struct Ctx {
    const TransitionInput& in;
    double barPlay = 0.0;      // playback seconds of one bar of the outgoing song
    double bBarFile = 0.0;     // file seconds of one bar of the incoming song
    int minStart = 0;          // earliest outgoing bar the transition may start at
    int maxStart = 0;
    int loopBars = 4;
    bool syncOk = false;
    double ratio = 1.0;

    float pair(int aJoin, int bBar) const {
        if (in.pairScore) {
            return clamp01(in.pairScore(aJoin, bBar));
        }
        return featureContinuity(in.outgoingFeatures, aJoin, in.incomingFeatures, bBar);
    }
};

void finish(const Ctx& c, TransitionPlan& p, Technique t, int startBar, double total, int bBar) {
    p.valid = true;
    p.technique = t;
    p.startPlaybackSeconds =
            (c.in.outgoing.firstBeatSeconds + startBar * c.in.outgoing.barSeconds) /
            (c.in.outgoingRate > 0.0 ? c.in.outgoingRate : 1.0);
    p.totalBars = total;
    p.barPlaybackSeconds = c.barPlay;
    p.incomingStartSeconds = c.in.incoming.firstBeatSeconds + bBar * c.bBarFile;
    p.incomingRate = c.syncOk ? c.ratio : 1.0;
    p.sync = c.syncOk;
}

bool fits(const Ctx& c, int startBar, double total) {
    return startBar >= c.minStart && startBar + total <= c.in.outgoing.bars - 1;
}

// Common EQ moves: the bass is swapped in one place, never layered.
void bassSwap(std::vector<ControlTrack>& t, double at, double width) {
    ramp(t, Control::ALow, at, 1.0, at + width, 0.0);
    ramp(t, Control::BLow, at, 0.0, at + width, 1.0);
}

TransitionPlan doubleLoop(const Ctx& c) {
    TransitionPlan best;
    if (!c.syncOk) {
        return best;
    }
    const int L = c.loopBars;
    const auto aw = findBeatLoops(c.in.outgoing, L, c.minStart, c.maxStart + L);
    const auto bw = findBeatLoops(c.in.incoming, L, 0, std::min(c.in.incoming.bars / 2, 80));
    for (size_t i = 0; i < std::min<size_t>(aw.size(), 4); ++i) {
        for (size_t j = 0; j < std::min<size_t>(bw.size(), 4); ++j) {
            const double total = L + 1.5;
            if (!fits(c, aw[i].startBar, total)) {
                continue;
            }
            const float pair = c.pair(aw[i].startBar + L, bw[j].startBar + L);
            const float score = 0.35f * aw[i].score + 0.3f * bw[j].score + 0.35f * pair;
            if (best.valid && score <= best.score) {
                continue;
            }
            TransitionPlan p;
            finish(c, p, Technique::DoubleLoop, aw[i].startBar, total, bw[j].startBar);
            p.score = score;
            auto& t = p.tracks;
            // the new beat comes in under the looping one
            ramp(t, Control::BVol, 0.0, 0.0, 1.0, 0.85);
            key(t, Control::BVol, L, 1.0);
            ramp(t, Control::BMid, 0.0, 0.3, L, 1.0);
            ramp(t, Control::BHigh, 0.0, 0.3, L, 1.0);
            ramp(t, Control::BLow, 0.0, 0.0, L * 0.75, 0.0);
            key(t, Control::BLow, L, 1.0);
            // the old loop loses its melody and finally its bass
            ramp(t, Control::AMid, L * 0.3, 1.0, L, 0.3);
            ramp(t, Control::AHigh, L * 0.3, 1.0, L, 0.4);
            ramp(t, Control::ALow, 0.0, 1.0, L * 0.75, 1.0);
            key(t, Control::ALow, L, 0.0);
            ramp(t, Control::AVol, L, 1.0, L + 1.5, 0.0);
            p.events = {{0.0, EventType::PlayB, 0}, {0.0, EventType::LoopA, 4 * L},
                    {0.0, EventType::LoopB, 4 * L}, {static_cast<double>(L), EventType::LoopOffB, 0},
                    {static_cast<double>(L), EventType::LoopOffA, 0}, {L + 1.5, EventType::StopA, 0}};
            p.description = "loop the beats of both songs, release the new song's loop and swap the bass";
            best = p;
        }
    }
    return best;
}

TransitionPlan loopBridge(const Ctx& c) {
    TransitionPlan best;
    if (!c.syncOk) {
        return best;
    }
    const int L = c.loopBars;
    const auto aw = findBeatLoops(c.in.outgoing, L, c.minStart, c.maxStart + L);
    const int bMax = std::min(c.in.incoming.bars / 2, 96);
    for (size_t i = 0; i < std::min<size_t>(aw.size(), 4); ++i) {
        const double total = L + 1.0;
        if (!fits(c, aw[i].startBar, total)) {
            continue;
        }
        // the new song enters where it sounds like a natural next part; it is
        // pre-rolled silently so that it lands on the downbeat
        for (int j = L; j < bMax; ++j) {
            const float pair = c.pair(aw[i].startBar + L, j);
            const float entry = 0.5f * c.in.incoming.density[j] + 0.5f * (1.0f - c.in.incoming.beatOnly[j] * 0.5f);
            const float score = 0.4f * aw[i].score + 0.45f * pair + 0.15f * entry;
            if (best.valid && score <= best.score) {
                continue;
            }
            TransitionPlan p;
            finish(c, p, Technique::LoopBridge, aw[i].startBar, total, j - L);
            p.score = score;
            auto& t = p.tracks;
            // keep drums + bass of the old song, cut melody and voice
            ramp(t, Control::AMid, 0.0, 1.0, 1.0, 0.2);
            ramp(t, Control::AHigh, 0.0, 1.0, 1.0, 0.35);
            ramp(t, Control::ALow, L - 0.5, 1.0, static_cast<double>(L), 0.0);
            ramp(t, Control::AVol, L, 1.0, L + 1.0, 0.0);
            // the new song waits muted, then drops in on the downbeat
            ramp(t, Control::BVol, 0.0, 0.0, L - 0.25, 0.0);
            key(t, Control::BVol, static_cast<double>(L), 1.0);
            ramp(t, Control::BLow, 0.0, 0.0, L - 0.5, 0.0);
            key(t, Control::BLow, static_cast<double>(L), 1.0);
            p.events = {{0.0, EventType::PlayB, 0}, {0.0, EventType::LoopA, 4 * L},
                    {static_cast<double>(L), EventType::LoopOffA, 0}, {L + 1.0, EventType::StopA, 0}};
            p.description = "loop the beat of the playing song, strip its melody, drop the new song on the downbeat";
            best = p;
        }
    }
    return best;
}

TransitionPlan bassSwapBlend(const Ctx& c) {
    TransitionPlan best;
    if (!c.syncOk) {
        return best;
    }
    const int n = c.in.length == MixLength::Quick ? 4 : (c.in.length == MixLength::Medium ? 8 : 16);
    const int bMax = std::min(c.in.incoming.bars / 3, 48);
    for (int a = c.minStart; a <= c.maxStart; ++a) {
        if (!fits(c, a, n)) {
            continue;
        }
        const float phrase = (a % 4 == 0) ? 1.0f : 0.4f;
        float meanA = 0.0f;
        for (int k = 0; k < n; ++k) {
            meanA += c.in.outgoing.density[a + k];
        }
        meanA /= n;
        for (int j = 0; j < bMax; j += 1) {
            if ((j % 4) != 0 && j != 0) {
                continue; // the new song starts on a phrase of its own
            }
            const float pair = c.pair(a + n, j + n);
            const float match = 1.0f - std::fabs(meanA - c.in.incoming.density[j]);
            const float score = 0.45f * pair + 0.3f * phrase + 0.25f * match;
            if (best.valid && score <= best.score) {
                continue;
            }
            TransitionPlan p;
            finish(c, p, Technique::BassSwapBlend, a, n, j);
            p.score = score;
            auto& t = p.tracks;
            ramp(t, Control::BVol, 0.0, 0.0, n * 0.5, 1.0);
            ramp(t, Control::AVol, n * 0.75, 1.0, static_cast<double>(n), 0.0);
            ramp(t, Control::BMid, 0.0, 0.4, n * 0.5, 1.0);
            ramp(t, Control::BHigh, 0.0, 0.3, n * 0.5, 1.0);
            ramp(t, Control::AHigh, n * 0.3, 1.0, static_cast<double>(n), 0.0);
            ramp(t, Control::AMid, n * 0.4, 1.0, n * 0.9, 0.0);
            bassSwap(t, n * 0.5, 0.5);
            p.events = {{0.0, EventType::PlayB, 0}, {static_cast<double>(n), EventType::StopA, 0}};
            p.description = "layered blend: highs and mids fade, the bass is swapped halfway";
            best = p;
        }
    }
    return best;
}

TransitionPlan spectralFade(const Ctx& c) {
    TransitionPlan best;
    const int n = c.in.length == MixLength::Quick ? 4 : (c.in.length == MixLength::Medium ? 8 : 12);
    const int bMax = std::min(c.in.incoming.bars * 3 / 5, 120);
    for (int a = c.minStart; a <= c.maxStart; a += 2) {
        if (!fits(c, a, n)) {
            continue;
        }
        for (int j = 0; j < bMax; j += 2) {
            const float pair = c.pair(a + n, j + n);
            const float score = 0.8f * pair + 0.2f * ((a % 4 == 0) ? 1.0f : 0.4f);
            if (best.valid && score <= best.score) {
                continue;
            }
            TransitionPlan p;
            finish(c, p, Technique::SpectralFade, a, n, j);
            p.score = score;
            auto& t = p.tracks;
            // the old song darkens, the new one opens up from a high-pass
            ramp(t, Control::AFilter, 0.0, 0.5, static_cast<double>(n), 0.22);
            ramp(t, Control::BFilter, 0.0, 0.8, n * 0.7, 0.5);
            ramp(t, Control::AVol, n * 0.3, 1.0, static_cast<double>(n), 0.0);
            ramp(t, Control::BVol, 0.0, 0.0, n * 0.7, 1.0);
            bassSwap(t, n * 0.5, n * 0.25);
            p.events = {{0.0, EventType::PlayB, 0}, {static_cast<double>(n), EventType::StopA, 0}};
            p.description = "no beat match: the new song enters where both sound alike, with filter sweeps";
            best = p;
        }
    }
    return best;
}

TransitionPlan echoCut(const Ctx& c) {
    TransitionPlan best;
    const double total = 2.5;
    const int bMax = std::min(c.in.incoming.bars / 2, 96);
    for (int a = c.minStart; a <= c.maxStart; ++a) {
        if (!fits(c, a, total)) {
            continue;
        }
        const float phrase = (a % 4 == 0) ? 1.0f : 0.3f;
        for (int j = 2; j < bMax; ++j) {
            const float pair = c.pair(a + 2, j);
            const float entry = c.in.incoming.density[j];
            const float score = 0.5f * pair + 0.3f * phrase + 0.2f * entry;
            if (best.valid && score <= best.score) {
                continue;
            }
            TransitionPlan p;
            finish(c, p, Technique::EchoCut, a, total, j - 2);
            p.score = score;
            auto& t = p.tracks;
            ramp(t, Control::AFilter, 0.0, 0.5, 2.0, 0.95);
            ramp(t, Control::ALow, 0.0, 1.0, 2.0, 0.0);
            ramp(t, Control::AVol, 1.75, 1.0, 2.0, 0.0);
            ramp(t, Control::BVol, 0.0, 0.0, 1.75, 0.0);
            key(t, Control::BVol, 2.0, 1.0);
            ramp(t, Control::BLow, 0.0, 0.0, 1.9, 0.0);
            key(t, Control::BLow, 2.0, 1.0);
            p.events = {{c.syncOk ? 0.0 : 2.0, EventType::PlayB, 0}, {total, EventType::StopA, 0}};
            p.description = "the old song is filtered thin and the new one is cut in on the downbeat";
            best = p;
        }
    }
    return best;
}

void meanShape(const SongShape& s, int from, int n, float* density, float* beat, float* voice) {
    from = std::clamp(from, 0, std::max(0, s.bars - 1));
    n = std::max(1, std::min(n, s.bars - from));
    float d = 0, b = 0, v = 0;
    for (int k = 0; k < n; ++k) {
        d += s.density[from + k];
        b += s.beatOnly[from + k];
        v += s.voiceish[from + k];
    }
    *density = d / n;
    *beat = b / n;
    *voice = v / n;
}

// What the policy sees: how the two songs and the tempo gap look right now.
void situation(const Ctx& c, float* out) {
    for (int k = 0; k < kRlFeatures; ++k) {
        out[k] = 0.0f;
    }
    out[0] = c.syncOk ? 1.0f : 0.0f;
    out[1] = std::min(1.0f, static_cast<float>(std::fabs(c.ratio - 1.0) / 0.2));
    const auto aw = findBeatLoops(c.in.outgoing, c.loopBars, c.minStart, c.maxStart + c.loopBars, 0.5f);
    const auto bw = findBeatLoops(c.in.incoming, c.loopBars, 0, std::min(c.in.incoming.bars / 2, 80), 0.5f);
    out[2] = aw.empty() ? 0.0f : aw.front().score;
    out[3] = bw.empty() ? 0.0f : bw.front().score;
    float ad, ab, av, bd, bb, bv;
    meanShape(c.in.outgoing, c.minStart, 16, &ad, &ab, &av);
    meanShape(c.in.incoming, 0, 16, &bd, &bb, &bv);
    out[4] = ad;
    out[5] = bd;
    out[6] = std::fabs(ad - bd);
    out[7] = av;
    out[8] = bv;
    out[9] = c.in.length == MixLength::Quick ? 0.0f : (c.in.length == MixLength::Medium ? 0.5f : 1.0f);
}

// Mean singing in `n` bars of a song (the vocal stem when known, else the mid-band guess).
float vocalMean(const SongShape& s, int from, int n) {
    from = std::clamp(from, 0, std::max(0, s.bars - 1));
    n = std::max(1, std::min(n, s.bars - from));
    float sum = 0.0f;
    for (int k = 0; k < n; ++k) {
        sum += s.vocal.empty() ? s.voiceish[from + k] : s.vocal[from + k];
    }
    return sum / n;
}

// Needs real stems: the playing song keeps only its drums (and bass) in a loop while its
// vocals and melody are muted, then the new song drops in with everything on the downbeat.
TransitionPlan stemBridge(const Ctx& c) {
    TransitionPlan best;
    if (!c.syncOk || !c.in.outgoingStems || !c.in.incomingStems) {
        return best;
    }
    const int L = c.loopBars;
    const double total = L + 1.0;
    const int bMax = std::min(c.in.incoming.bars / 2, 96);
    for (int a = c.minStart; a <= c.maxStart; ++a) {
        if (!fits(c, a, total)) {
            continue;
        }
        const float phrase = (a % 4 == 0) ? 1.0f : 0.4f;
        for (int j = L; j < bMax; ++j) {
            // the new song's singing should be there right when it drops in
            const float voice = vocalMean(c.in.incoming, j, 4);
            const float pair = c.pair(a + L, j);
            const float score = 0.3f * pair + 0.3f * phrase + 0.4f * voice;
            if (best.valid && score <= best.score) {
                continue;
            }
            TransitionPlan p;
            finish(c, p, Technique::StemBridge, a, total, j - L);
            p.score = score;
            auto& t = p.tracks;
            ramp(t, Control::AVocal, 0.0, 1.0, 0.5, 0.0);
            ramp(t, Control::AMelody, 0.0, 1.0, 1.0, 0.0);
            ramp(t, Control::ABass, L - 0.5, 1.0, static_cast<double>(L), 0.0);
            ramp(t, Control::ADrums, L, 1.0, L + 1.0, 0.0);
            // the new song waits with every stem muted and enters on the downbeat
            for (const Control s : {Control::BDrums, Control::BBass, Control::BMelody, Control::BVocal}) {
                ramp(t, s, 0.0, 0.0, L - 0.05, 0.0);
                key(t, s, static_cast<double>(L), 1.0);
            }
            p.events = {{0.0, EventType::PlayB, 0}, {0.0, EventType::LoopA, 4 * L},
                    {static_cast<double>(L), EventType::LoopOffA, 0}, {L + 1.0, EventType::StopA, 0}};
            p.description = "stems: loop only the drums of the playing song, drop the new song in on the downbeat";
            best = p;
        }
    }
    return best;
}

// Needs real stems: the new song's vocals sing over the old song's instrumental, then the
// instruments swap and the old song's drums and bass fade away.
TransitionPlan acapellaSwap(const Ctx& c) {
    TransitionPlan best;
    if (!c.syncOk || !c.in.outgoingStems || !c.in.incomingStems) {
        return best;
    }
    const int n = c.in.length == MixLength::Quick ? 4 : 8;
    const double total = n + 2.0;
    const int bMax = std::min(c.in.incoming.bars * 3 / 5, 120);
    for (int a = c.minStart; a <= c.maxStart; ++a) {
        if (!fits(c, a, total)) {
            continue;
        }
        const float phrase = (a % 4 == 0) ? 1.0f : 0.4f;
        for (int j = 0; j < bMax; j += 2) {
            const float voice = vocalMean(c.in.incoming, j, n);
            if (voice < 0.3f) {
                continue; // nothing to sing over the instrumental
            }
            const float pair = c.pair(a + n, j + n);
            const float score = 0.35f * pair + 0.45f * voice + 0.2f * phrase;
            if (best.valid && score <= best.score) {
                continue;
            }
            TransitionPlan p;
            finish(c, p, Technique::AcapellaSwap, a, total, j);
            p.score = score;
            auto& t = p.tracks;
            // old song: instrumental only; new song: vocals only
            ramp(t, Control::AVocal, 0.0, 1.0, 0.5, 0.0);
            for (const Control s : {Control::BDrums, Control::BBass, Control::BMelody}) {
                ramp(t, s, 0.0, 0.0, static_cast<double>(n), 0.0);
            }
            ramp(t, Control::BVocal, 0.0, 0.0, 0.5, 1.0);
            // then the instruments change hands (bass last)
            ramp(t, Control::AMelody, n, 1.0, n + 1.0, 0.0);
            ramp(t, Control::BMelody, n, 0.0, n + 1.0, 1.0);
            ramp(t, Control::ADrums, n + 0.5, 1.0, n + 1.5, 0.0);
            ramp(t, Control::BDrums, n + 0.5, 0.0, n + 1.5, 1.0);
            ramp(t, Control::ABass, n + 1.0, 1.0, n + 2.0, 0.0);
            ramp(t, Control::BBass, n + 1.0, 0.0, n + 2.0, 1.0);
            p.events = {{0.0, EventType::PlayB, 0}, {total, EventType::StopA, 0}};
            p.description = "stems: the new song's vocals sing over the old instrumental, then the instruments swap";
            best = p;
        }
    }
    return best;
}

// Replays the DJ's own transitions where the songs look like the ones they were made on.
TransitionPlan taughtPlan(const Ctx& c) {
    TransitionPlan best;
    for (size_t t = 0; t < c.in.taught.size(); ++t) {
        const TeachedMix& tm = c.in.taught[t];
        if (tm.rating < 0.3f || tm.totalBars < 1.0 || (tm.sync && !c.syncOk)) {
            continue;
        }
        const double maxBars = c.in.length == MixLength::Quick ? 8.0 : (c.in.length == MixLength::Medium ? 16.0 : 64.0);
        if (tm.totalBars > maxBars) {
            continue;
        }
        const int total = static_cast<int>(std::ceil(tm.totalBars));
        const auto sim = [](float d1, float b1, float v1, float d2, float b2, float v2) {
            return 1.0f - (std::fabs(d1 - d2) + std::fabs(b1 - b2) + std::fabs(v1 - v2)) / 3.0f;
        };
        // the best few places in the playing song, then in the new song
        struct Cand { int bar; float score; };
        std::vector<Cand> as, bs;
        for (int a = c.minStart; a <= c.maxStart; ++a) {
            if (!fits(c, a, tm.totalBars)) {
                continue;
            }
            float d, b, v;
            meanShape(c.in.outgoing, a, 8, &d, &b, &v);
            const float frac = static_cast<float>(a) / static_cast<float>(c.in.outgoing.bars);
            as.push_back({a, 0.7f * sim(d, b, v, tm.aDensity, tm.aBeat, tm.aVoice) + 0.3f * (1.0f - std::fabs(frac - tm.aFrac))});
        }
        const int bMax = std::max(1, c.in.incoming.bars - total - 1);
        for (int j = 0; j < bMax; ++j) {
            float d, b, v;
            meanShape(c.in.incoming, j, 8, &d, &b, &v);
            const float frac = static_cast<float>(j) / static_cast<float>(c.in.incoming.bars);
            bs.push_back({j, 0.7f * sim(d, b, v, tm.bDensity, tm.bBeat, tm.bVoice) + 0.3f * (1.0f - std::fabs(frac - tm.bFrac))});
        }
        const auto top = [](std::vector<Cand>& v, size_t n) {
            std::stable_sort(v.begin(), v.end(), [](const Cand& x, const Cand& y) { return x.score > y.score; });
            if (v.size() > n) {
                v.resize(n);
            }
        };
        top(as, 6);
        top(bs, 10);
        for (const Cand& a : as) {
            for (const Cand& b : bs) {
                const float pair = c.pair(a.bar + total, b.bar + total);
                const float score = (0.3f * a.score + 0.3f * b.score + 0.25f * pair + 0.15f) * tm.rating;
                if (best.valid && score <= best.score) {
                    continue;
                }
                TransitionPlan p;
                finish(c, p, Technique::Taught, a.bar, tm.totalBars, b.bar);
                p.score = score + 0.25f; // the DJ's own way of mixing is preferred
                p.tracks = tm.tracks;
                p.events = tm.events;
                p.taughtIndex = static_cast<int>(t);
                p.description = "your own way of mixing, recorded in Teach mode";
                best = p;
            }
        }
    }
    return best;
}

} // namespace

TransitionPlan planTransition(const TransitionInput& in) {
    TransitionPlan none;
    if (!in.outgoing.valid() || !in.incoming.valid() || !in.outgoingFeatures.valid ||
            !in.incomingFeatures.valid || !(in.outgoingBpm > 0.0) || !(in.incomingBpm > 0.0)) {
        none.note = "waveform features of both songs are needed";
        return none;
    }
    Ctx c{in};
    const double rate = in.outgoingRate > 0.0 ? in.outgoingRate : 1.0;
    c.barPlay = in.outgoing.barSeconds / rate;
    c.bBarFile = in.incoming.barSeconds;
    const double effA = in.outgoingBpm * rate;
    c.ratio = effA / in.incomingBpm;
    c.syncOk = std::fabs(c.ratio - 1.0) * 100.0 <= in.maxPitchPercent;
    c.loopBars = in.length == MixLength::Quick ? 2 : 4;

    const double posFile = in.positionSeconds * rate;
    const double curBar = (posFile - in.outgoing.firstBeatSeconds) / in.outgoing.barSeconds;
    c.minStart = std::max(0, static_cast<int>(std::ceil(curBar + in.minLeadSeconds / c.barPlay)));
    const double horizon = in.length == MixLength::Quick ? 10.0 : (in.length == MixLength::Medium ? 20.0 : 1e9);
    c.maxStart = std::min(in.outgoing.bars - 3,
            c.minStart + static_cast<int>(horizon / c.barPlay));
    if (in.length == MixLength::Full) {
        // natural position: in the last third of the song, or as soon as possible
        const int late = static_cast<int>(in.outgoing.bars * 0.66);
        if (c.minStart < late && late < c.maxStart) {
            c.minStart = late;
        }
    }
    if (c.maxStart <= c.minStart) {
        none.note = "the playing song is about to end";
        return none;
    }

    TransitionPlan cand[kTechniqueCount];
    cand[static_cast<int>(Technique::DoubleLoop)] = doubleLoop(c);
    cand[static_cast<int>(Technique::LoopBridge)] = loopBridge(c);
    cand[static_cast<int>(Technique::BassSwapBlend)] = bassSwapBlend(c);
    cand[static_cast<int>(Technique::SpectralFade)] = spectralFade(c);
    cand[static_cast<int>(Technique::EchoCut)] = echoCut(c);
    cand[static_cast<int>(Technique::Taught)] = taughtPlan(c);
    cand[static_cast<int>(Technique::StemBridge)] = stemBridge(c);
    cand[static_cast<int>(Technique::AcapellaSwap)] = acapellaSwap(c);

    // What suits the length the DJ asked for, and variety from song to song.
    const float lengthBonus[3][kTechniqueCount] = {
            // DoubleLoop, LoopBridge, BassSwap, Spectral, EchoCut, Taught, StemBridge, Acapella
            {0.05f, 0.12f, -0.04f, -0.2f, 0.08f, 0.0f, 0.18f, 0.05f},   // Quick
            {0.12f, 0.10f, -0.06f, -0.2f, -0.1f, 0.0f, 0.2f, 0.12f},    // Medium
            {0.08f, 0.05f, 0.08f, -0.12f, -0.2f, 0.0f, 0.1f, 0.15f},    // Full
    };
    float context[kRlFeatures];
    situation(c, context);
    int valid[kTechniqueCount];
    int validCount = 0;
    const int li = static_cast<int>(in.length);
    int best = -1;
    float bestScore = -1.0f;
    for (int i = 0; i < kTechniqueCount; ++i) {
        if (!cand[i].valid) {
            continue;
        }
        if (in.force && static_cast<int>(*in.force) != i) {
            continue;
        }
        valid[validCount++] = i;
        float s = cand[i].score + (li >= 0 && li < 3 ? lengthBonus[li][i] : 0.0f);
        if (in.policyValue) {
            s += 0.5f * in.policyValue(static_cast<Technique>(i), context); // learned from the DJ's thumbs
        }
        if (in.avoid && static_cast<int>(*in.avoid) == i) {
            s -= 0.15f;
        }
        if (s > bestScore) {
            bestScore = s;
            best = i;
        }
    }
    if (best < 0) {
        none.note = "no technique fits these two songs here";
        return none;
    }
    // Exploration: now and then try another valid technique, so the policy can learn from it.
    if (validCount > 1 && !in.force && in.randomUnit < in.explore) {
        best = valid[std::min(validCount - 1, static_cast<int>(in.randomUnit2 * validCount))];
    }
    for (int k = 0; k < kRlFeatures; ++k) {
        cand[best].context[k] = context[k];
    }
    return cand[best];
}

} // namespace smartdj

namespace smartdj {

CueAnalysis waveformCues(const CueAnalysis& rules, const BarFeatures& features) {
    CueAnalysis out = rules;
    const SongShape s = analyzeShape(features);
    if (!rules.valid || !s.valid()) {
        return out;
    }
    const auto setCue = [&](int number, const char* label, std::uint32_t rgb, int bar) {
        const double seconds = s.firstBeatSeconds + bar * s.barSeconds;
        for (CueSuggestion& c : out.cues) {
            if (c.hotcueNumber == number) {
                c.label = label;
                c.positionSeconds = seconds;
                c.rgb = rgb;
                return;
            }
        }
        out.cues.push_back({number, label, seconds, rgb});
    };
    const auto farFrom = [](int bar, const std::vector<int>& used, int gap) {
        for (const int u : used) {
            if (std::abs(bar - u) < gap) {
                return false;
            }
        }
        return true;
    };
    std::vector<int> used;
    const int n = s.bars;

    // 2: first steady beat-only section in the first half of the song
    int beatIn = -1;
    {
        const auto w = findBeatLoops(s, 4, 0, n / 2, 0.5f);
        if (!w.empty()) {
            // the earliest window that is nearly as beat-only as the best one
            beatIn = n;
            for (const LoopWindow& c : w) {
                if (c.score >= 0.92f * w.front().score) {
                    beatIn = std::min(beatIn, c.startBar);
                }
            }
        }
        if (beatIn >= 0) {
            setCue(kCueDrop, "Beat in", 0xE5282E, beatIn);
            used.push_back(beatIn);
        }
    }
    // 3, 4: the best loopable sections, far from each other
    const auto loops = findBeatLoops(s, 4, 0, n, 0.5f);
    int slot = kCueBreakdown;
    for (const LoopWindow& w : loops) {
        if (slot > kCueDrop2) {
            break;
        }
        if (farFrom(w.startBar, used, 16)) {
            setCue(slot, slot == kCueBreakdown ? "Loop A" : "Loop B", slot == kCueBreakdown ? 0x1F8FE0 : 0xF28C28, w.startBar);
            used.push_back(w.startBar);
            ++slot;
        }
    }
    // 5: the thinnest four bars in the middle of the song
    {
        int bestBar = -1;
        float bestDensity = 2.0f;
        for (int b = n / 5; b + 4 <= n * 4 / 5; ++b) {
            float d = 0.0f;
            for (int k = 0; k < 4; ++k) {
                d += s.density[b + k];
            }
            d /= 4.0f;
            if (d < bestDensity && farFrom(b, used, 8)) {
                bestDensity = d;
                bestBar = b;
            }
        }
        if (bestBar >= 0) {
            setCue(kCueMiddle, "Quiet", 0xB14EE8, bestBar);
        }
    }
    // 6: best beat-only section in the last third
    {
        const auto w = findBeatLoops(s, 4, n * 2 / 3, n - 2, 0.5f);
        if (!w.empty()) {
            setCue(kCueMixOut, "Mix out", 0xF5D90A, w.front().startBar);
        }
    }
    std::sort(out.cues.begin(), out.cues.end(),
            [](const CueSuggestion& a, const CueSuggestion& b) { return a.hotcueNumber < b.hotcueNumber; });
    return out;
}

} // namespace smartdj
