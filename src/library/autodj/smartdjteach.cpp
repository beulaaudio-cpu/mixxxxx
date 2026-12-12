// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjteach.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace smartdj {

namespace {

double deckValue(const TeachDeck& d, Control c) {
    switch (c) {
    case Control::AVol:
    case Control::BVol:
        return d.vol;
    case Control::ALow:
    case Control::BLow:
        return d.low;
    case Control::AMid:
    case Control::BMid:
        return d.mid;
    case Control::AHigh:
    case Control::BHigh:
        return d.high;
    case Control::AFilter:
    case Control::BFilter:
        return d.filter;
    case Control::ADrums:
    case Control::ABass:
    case Control::AMelody:
    case Control::AVocal:
    case Control::BDrums:
    case Control::BBass:
    case Control::BMelody:
    case Control::BVocal:
        return 1.0; // stems are not recorded (yet): untouched
    case Control::Count:
        break;
    }
    return 0.0;
}

bool isA(Control c) {
    return !isDeckB(c);
}

double valueAt(const std::vector<TeachSample>& s, Control c, double t) {
    const auto pick = [&](const TeachSample& x) { return deckValue(isA(c) ? x.out : x.in, c); };
    if (t <= s.front().t) {
        return pick(s.front());
    }
    for (size_t i = 1; i < s.size(); ++i) {
        if (t <= s[i].t) {
            const double span = s[i].t - s[i - 1].t;
            const double f = span > 1e-9 ? (t - s[i - 1].t) / span : 1.0;
            return pick(s[i - 1]) + (pick(s[i]) - pick(s[i - 1])) * f;
        }
    }
    return pick(s.back());
}

// Drops points that lie on the line between their neighbours.
std::vector<Keyframe> simplify(const std::vector<Keyframe>& pts, double tolerance) {
    if (pts.size() <= 2) {
        return pts;
    }
    std::vector<Keyframe> out{pts.front()};
    size_t last = 0;
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        bool ok = true;
        const Keyframe& a = pts[last];
        const Keyframe& b = pts[i + 1];
        for (size_t k = last + 1; k <= i; ++k) {
            const double f = (pts[k].bar - a.bar) / std::max(1e-9, b.bar - a.bar);
            if (std::fabs(a.value + (b.value - a.value) * f - pts[k].value) > tolerance) {
                ok = false;
                break;
            }
        }
        if (!ok) {
            out.push_back(pts[i]);
            last = i;
        }
    }
    out.push_back(pts.back());
    return out;
}

} // namespace

std::optional<TeachedMix> convertRecording(const std::vector<TeachSample>& s,
        const TeachSong& outgoing,
        const TeachSong& incoming) {
    if (s.size() < 10 || !outgoing.shape.valid() || !incoming.shape.valid() ||
            !(outgoing.barPlaybackSeconds > 0.0) || !(incoming.shape.barSeconds > 0.0)) {
        return std::nullopt;
    }
    const double bar = outgoing.barPlaybackSeconds;
    // when the new song started to play
    size_t iB = s.size();
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i].in.playing) {
            iB = i;
            break;
        }
    }
    if (iB >= s.size() || !s[iB].out.playing) {
        return std::nullopt;
    }
    // when the old song left
    size_t iEnd = s.size();
    int quiet = 0;
    for (size_t i = iB; i < s.size(); ++i) {
        quiet = s[i].out.vol < 0.03 ? quiet + 1 : 0;
        if (!s[i].out.playing || quiet >= 3) {
            iEnd = i;
            break;
        }
    }
    if (iEnd >= s.size()) {
        return std::nullopt;
    }
    // the move began a little before the new song started (a loop, an EQ cut)
    double t0 = s[iB].t;
    const double earliest = s[iB].t - 12.0 * bar;
    for (size_t i = 1; i < iB; ++i) {
        if (s[i].t < earliest) {
            continue;
        }
        const TeachSample& a = s[i];
        const TeachSample& base = s.front();
        const bool moved = a.out.loop || std::fabs(a.out.vol - base.out.vol) > 0.1 ||
                std::fabs(a.out.low - base.out.low) > 0.15 || std::fabs(a.out.mid - base.out.mid) > 0.15 ||
                std::fabs(a.out.high - base.out.high) > 0.15 ||
                std::fabs(a.out.filter - base.out.filter) > 0.1 || std::fabs(a.in.vol - base.in.vol) > 0.1;
        if (moved) {
            t0 = a.t;
            break;
        }
    }
    const double tEnd = s[iEnd].t + 0.25 * bar;
    const double total = (tEnd - t0) / bar;
    if (total < 1.5 || total > 64.0) {
        return std::nullopt;
    }
    size_t i0 = 0; // sample at t0
    while (i0 + 1 < s.size() && s[i0 + 1].t <= t0) {
        ++i0;
    }

    TeachedMix mix;
    mix.totalBars = total;
    for (size_t i = iB; i <= iEnd; ++i) {
        mix.sync = mix.sync || s[i].in.sync;
    }
    constexpr double kStep = 0.25;
    for (int ci = 0; ci < static_cast<int>(Control::Count); ++ci) {
        const Control c = static_cast<Control>(ci);
        const bool unit = c == Control::AVol || c == Control::BVol || c == Control::AFilter ||
                c == Control::BFilter;
        std::vector<Keyframe> pts;
        double lo = 1e9, hi = -1e9;
        for (double b = 0.0; b <= total + 1e-9; b += kStep) {
            const double v = std::clamp(valueAt(s, c, t0 + b * bar), 0.0, unit ? 1.0 : 4.0);
            pts.push_back({b, v});
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        if (hi - lo < 0.03 && std::fabs(lo - restValue(c)) < 0.03) {
            continue; // never touched
        }
        ControlTrack track;
        track.control = c;
        track.keys = simplify(pts, 0.04);
        mix.tracks.push_back(std::move(track));
    }
    // events
    const auto at = [&](double t) { return std::max(0.0, (t - t0) / bar); };
    mix.events.push_back({at(s[iB].t), EventType::PlayB, 0});
    mix.events.push_back({at(s[iEnd].t), EventType::StopA, 0});
    for (size_t i = i0; i <= iEnd; ++i) {
        const bool prevOutLoop = i > i0 && s[i - 1].out.loop;
        const bool prevInLoop = i > i0 && s[i - 1].in.loop;
        if (s[i].out.loop && !prevOutLoop) {
            mix.events.push_back({at(s[i].t), EventType::LoopA, s[i].out.loopBeats});
        } else if (!s[i].out.loop && prevOutLoop) {
            mix.events.push_back({at(s[i].t), EventType::LoopOffA, 0});
        }
        if (s[i].in.loop && !prevInLoop) {
            mix.events.push_back({at(s[i].t), EventType::LoopB, s[i].in.loopBeats});
        } else if (!s[i].in.loop && prevInLoop) {
            mix.events.push_back({at(s[i].t), EventType::LoopOffB, 0});
        }
    }
    std::stable_sort(mix.events.begin(), mix.events.end(),
            [](const ScriptEvent& a, const ScriptEvent& b) { return a.bar < b.bar; });

    // where in the songs it happened and what they sounded like
    const SongShape& A = outgoing.shape;
    const SongShape& B = incoming.shape;
    mix.aEntryBar = std::max(0.0, (s[i0].out.positionFileSeconds - A.firstBeatSeconds) / A.barSeconds);
    mix.bEntryBar = std::max(0.0, (s[iB].in.positionFileSeconds - B.firstBeatSeconds) / B.barSeconds);
    mix.aFrac = outgoing.durationFileSeconds > 0.0
            ? static_cast<float>(s[i0].out.positionFileSeconds / outgoing.durationFileSeconds)
            : 0.0f;
    mix.bFrac = incoming.durationFileSeconds > 0.0
            ? static_cast<float>(s[iB].in.positionFileSeconds / incoming.durationFileSeconds)
            : 0.0f;
    const auto mean = [](const SongShape& sh, double fromBar, float* d, float* b, float* v) {
        const int from = std::clamp(static_cast<int>(std::lround(fromBar)), 0, sh.bars - 1);
        const int n = std::max(1, std::min(8, sh.bars - from));
        float sd = 0, sb = 0, sv = 0;
        for (int k = 0; k < n; ++k) {
            sd += sh.density[from + k];
            sb += sh.beatOnly[from + k];
            sv += sh.voiceish[from + k];
        }
        *d = sd / n;
        *b = sb / n;
        *v = sv / n;
    };
    mean(A, mix.aEntryBar, &mix.aDensity, &mix.aBeat, &mix.aVoice);
    mean(B, mix.bEntryBar, &mix.bDensity, &mix.bBeat, &mix.bVoice);
    return mix;
}

std::string serializeTeachedMix(const TeachedMix& m) {
    std::ostringstream o;
    o << "SDJT1\n";
    o << "mix " << m.totalBars << ' ' << (m.sync ? 1 : 0) << ' ' << m.aEntryBar << ' ' << m.bEntryBar << ' '
      << m.aFrac << ' ' << m.bFrac << ' ' << m.aDensity << ' ' << m.aBeat << ' ' << m.aVoice << ' '
      << m.bDensity << ' ' << m.bBeat << ' ' << m.bVoice << ' ' << m.rating << '\n';
    for (const ControlTrack& t : m.tracks) {
        o << "track " << static_cast<int>(t.control) << ' ' << t.keys.size();
        for (const Keyframe& k : t.keys) {
            o << ' ' << k.bar << ' ' << k.value;
        }
        o << '\n';
    }
    for (const ScriptEvent& e : m.events) {
        o << "event " << static_cast<int>(e.type) << ' ' << e.bar << ' ' << e.beats << '\n';
    }
    o << "end\n";
    return o.str();
}

std::optional<TeachedMix> parseTeachedMix(const std::string& text) {
    std::istringstream in(text);
    std::string word;
    if (!(in >> word) || word != "SDJT1") {
        return std::nullopt;
    }
    TeachedMix m;
    bool haveMix = false;
    while (in >> word) {
        if (word == "mix") {
            int sync = 0;
            if (!(in >> m.totalBars >> sync >> m.aEntryBar >> m.bEntryBar >> m.aFrac >> m.bFrac >>
                        m.aDensity >> m.aBeat >> m.aVoice >> m.bDensity >> m.bBeat >> m.bVoice >> m.rating)) {
                return std::nullopt;
            }
            m.sync = sync != 0;
            haveMix = std::isfinite(m.totalBars) && m.totalBars > 0.0 && m.totalBars <= 64.0;
        } else if (word == "track") {
            int control = 0;
            size_t n = 0;
            if (!(in >> control >> n) || control < 0 || control >= static_cast<int>(Control::Count) ||
                    n == 0 || n > 1000) {
                return std::nullopt;
            }
            ControlTrack t;
            t.control = static_cast<Control>(control);
            for (size_t i = 0; i < n; ++i) {
                Keyframe k;
                if (!(in >> k.bar >> k.value) || !std::isfinite(k.bar) || !std::isfinite(k.value)) {
                    return std::nullopt;
                }
                t.keys.push_back(k);
            }
            m.tracks.push_back(std::move(t));
        } else if (word == "event") {
            int type = 0;
            ScriptEvent e;
            if (!(in >> type >> e.bar >> e.beats) || type < 0 ||
                    type > static_cast<int>(EventType::LoopOffB) || !std::isfinite(e.bar) || e.beats < 0 ||
                    e.beats > 512) {
                return std::nullopt;
            }
            e.type = static_cast<EventType>(type);
            m.events.push_back(e);
        } else if (word == "end") {
            break;
        } else {
            return std::nullopt;
        }
    }
    if (!haveMix) {
        return std::nullopt;
    }
    return m;
}

} // namespace smartdj
