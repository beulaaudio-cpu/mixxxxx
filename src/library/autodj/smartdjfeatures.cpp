// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjfeatures.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace smartdj {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kBeatsPerBar = 4;
constexpr int kMinBars = 16;
constexpr double kLowCutHz = 200.0;
constexpr double kMidCutHz = 2000.0;

float onePoleCoef(double cutoffHz, int sampleRate) {
    return static_cast<float>(std::exp(-2.0 * kPi * cutoffHz / sampleRate));
}

double percentile(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    const double pos = p * (v.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(pos));
    const size_t hi = static_cast<size_t>(std::ceil(pos));
    return v[lo] + (v[hi] - v[lo]) * (pos - lo);
}

void putU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
    }
}

void putF32(std::vector<std::uint8_t>& out, float f) {
    std::uint32_t bits;
    std::memcpy(&bits, &f, sizeof(bits));
    putU32(out, bits);
}

class Reader {
  public:
    Reader(const std::uint8_t* d, std::size_t n)
            : m_d(d),
              m_n(n) {
    }
    std::size_t remaining() const {
        return m_n - m_pos;
    }
    bool u32(std::uint32_t* v) {
        if (remaining() < 4) {
            return false;
        }
        *v = 0;
        for (int i = 0; i < 4; ++i) {
            *v |= static_cast<std::uint32_t>(m_d[m_pos + i]) << (8 * i);
        }
        m_pos += 4;
        return true;
    }
    bool f32(float* v) {
        std::uint32_t bits;
        if (!u32(&bits)) {
            return false;
        }
        std::memcpy(v, &bits, 4);
        return true;
    }
    bool bytes(char* out, std::size_t n) {
        if (remaining() < n) {
            return false;
        }
        std::memcpy(out, m_d + m_pos, n);
        m_pos += n;
        return true;
    }

  private:
    const std::uint8_t* m_d;
    std::size_t m_n;
    std::size_t m_pos = 0;
};

void setError(std::string* e, const char* t) {
    if (e) {
        *e = t;
    }
}

} // namespace

// ------------------------------------------------------------ hop collector

HopFeatureCollector::HopFeatureCollector(int sampleRate, int channels, double hopSeconds)
        : m_sampleRate(std::max(1, sampleRate)),
          m_channels(std::max(1, channels)),
          m_hopFrames(std::max<std::size_t>(
                  1, static_cast<std::size_t>(hopSeconds * std::max(1, sampleRate)))),
          m_lowCoef(onePoleCoef(kLowCutHz, std::max(1, sampleRate))),
          m_midCoef(onePoleCoef(kMidCutHz, std::max(1, sampleRate))) {
}

void HopFeatureCollector::process(const float* interleaved, std::size_t frames) {
    if (interleaved == nullptr) {
        return;
    }
    for (std::size_t f = 0; f < frames; ++f) {
        float mono = 0.0f;
        for (int c = 0; c < m_channels; ++c) {
            mono += interleaved[f * m_channels + c];
        }
        mono /= static_cast<float>(m_channels);

        m_lpLow = m_lowCoef * m_lpLow + (1.0f - m_lowCoef) * mono;
        m_lpMid = m_midCoef * m_lpMid + (1.0f - m_midCoef) * mono;
        const float low = m_lpLow;
        const float mid = m_lpMid - m_lpLow;
        const float high = mono - m_lpMid;

        m_sumTotal += static_cast<double>(mono) * mono;
        m_sumLow += static_cast<double>(low) * low;
        m_sumMid += static_cast<double>(mid) * mid;
        m_sumHigh += static_cast<double>(high) * high;
        if (m_prevSample * mono < 0.0f) {
            ++m_crossings;
        }
        m_prevSample = mono;

        if (++m_framesInHop == m_hopFrames) {
            closeHop();
        }
    }
}

void HopFeatureCollector::finish() {
    if (m_framesInHop > 0) {
        closeHop();
    }
}

void HopFeatureCollector::closeHop() {
    const double n = static_cast<double>(m_framesInHop);
    HopFeatures h;
    h.rms = static_cast<float>(std::sqrt(m_sumTotal / n));
    h.low = static_cast<float>(std::sqrt(m_sumLow / n));
    h.mid = static_cast<float>(std::sqrt(m_sumMid / n));
    h.high = static_cast<float>(std::sqrt(m_sumHigh / n));
    h.zeroCross = static_cast<float>(static_cast<double>(m_crossings) / n);
    m_hops.push_back(h);
    m_sumTotal = m_sumLow = m_sumMid = m_sumHigh = 0.0;
    m_crossings = 0;
    m_framesInHop = 0;
}

// -------------------------------------------------------------- bar features

BarFeatures computeBarFeatures(const std::vector<HopFeatures>& hops,
        double hopSeconds,
        double firstBeatSeconds,
        double bpm,
        const std::vector<double>& lyricLineStartSeconds) {
    BarFeatures out;
    if (hops.empty() || !(hopSeconds > 0.0) || !(bpm > 0.0) || !std::isfinite(bpm)) {
        out.note = "no audio or no tempo";
        return out;
    }
    const double barSeconds = kBeatsPerBar * 60.0 / bpm;
    const double duration = hops.size() * hopSeconds;
    const double first = std::max(0.0, firstBeatSeconds);
    const int n = static_cast<int>(std::floor((duration - first) / barSeconds));
    if (n < kMinBars) {
        out.note = "track too short";
        return out;
    }

    // log energy per hop for the onset measure
    std::vector<float> logE(hops.size());
    for (size_t h = 0; h < hops.size(); ++h) {
        logE[h] = std::log1p(20.0f * hops[h].rms);
    }

    struct Raw {
        double loudMean, loudMax, low, mid, high, zcr, onset, tilt, loudStd;
    };
    std::vector<Raw> raw(n);
    std::vector<double> loudMeans(n);
    for (int b = 0; b < n; ++b) {
        const double t0 = first + b * barSeconds;
        const double t1 = t0 + barSeconds;
        const size_t h0 = static_cast<size_t>(std::floor(t0 / hopSeconds));
        const size_t h1 = std::min(hops.size(), static_cast<size_t>(std::ceil(t1 / hopSeconds)));
        double sRms = 0, sLow = 0, sMid = 0, sHigh = 0, sZcr = 0, sFlux = 0, maxRms = 0;
        size_t count = 0;
        for (size_t h = h0; h < h1; ++h) {
            sRms += hops[h].rms;
            sLow += hops[h].low;
            sMid += hops[h].mid;
            sHigh += hops[h].high;
            sZcr += hops[h].zeroCross;
            maxRms = std::max(maxRms, static_cast<double>(hops[h].rms));
            if (h > 0) {
                sFlux += std::max(0.0f, logE[h] - logE[h - 1]);
            }
            ++count;
        }
        Raw r{};
        if (count > 0) {
            const double c = static_cast<double>(count);
            r.loudMean = sRms / c;
            r.loudMax = maxRms;
            r.low = sLow / c;
            r.mid = sMid / c;
            r.high = sHigh / c;
            r.zcr = sZcr / c;
            r.onset = sFlux / c;
            double var = 0;
            for (size_t h = h0; h < h1; ++h) {
                const double d = hops[h].rms - r.loudMean;
                var += d * d;
            }
            r.loudStd = std::sqrt(var / c);
            r.tilt = r.high / (r.low + r.mid + r.high + 1e-9);
        }
        raw[b] = r;
        loudMeans[b] = r.loudMean;
    }

    // Relative to the song, so absolute volume does not matter.
    const double scale = percentile(loudMeans, 0.95);
    if (!(scale > 1e-6)) {
        out.note = "track is silent";
        return out;
    }

    out.values.assign(static_cast<size_t>(n) * kAudioChannelCount, 0.0f);
    const auto at = [&](int b, int c) -> float& {
        return out.values[static_cast<size_t>(b) * kAudioChannelCount + c];
    };
    const auto rel = [&](double v) { return static_cast<float>(std::min(3.0, v / scale)); };

    for (int b = 0; b < n; ++b) {
        const Raw& r = raw[b];
        at(b, kLoudMean) = rel(r.loudMean);
        at(b, kLoudMax) = rel(r.loudMax);
        at(b, kBandLow) = rel(r.low);
        at(b, kBandMid) = rel(r.mid);
        at(b, kBandHigh) = rel(r.high);
        at(b, kZeroCross) = static_cast<float>(r.zcr);
        at(b, kOnset) = static_cast<float>(r.onset);
        at(b, kTilt) = static_cast<float>(r.tilt);
        at(b, kLoudDelta) = b > 0 ? at(b, kLoudMean) - at(b - 1, kLoudMean) : 0.0f;
        at(b, kLoudStd) = rel(r.loudStd);
        at(b, kPosFrac) = n > 1 ? static_cast<float>(b) / (n - 1) : 0.0f;
        at(b, kBarsToEnd) = static_cast<float>(std::min(n - 1 - b, 64)) / 64.0f;
        at(b, kBarsFromStart) = static_cast<float>(std::min(b, 64)) / 64.0f;
        at(b, kVoice) = 0.0f;
        at(b, kLyricStart) = 0.0f;
        at(b, kLyricKnown) = 0.0f;
    }
    if (!lyricLineStartSeconds.empty()) {
        for (int b = 0; b < n; ++b) {
            at(b, kLyricKnown) = 1.0f;
        }
        for (double s : lyricLineStartSeconds) {
            const int b = static_cast<int>(std::floor((s - first) / barSeconds));
            if (b >= 0 && b < n) {
                at(b, kLyricStart) = 1.0f;
            }
        }
    }

    out.valid = true;
    out.bars = n;
    out.firstBeatSeconds = first;
    out.barSeconds = barSeconds;
    return out;
}

std::vector<float> buildModelInput(const BarFeatures& bars, const Conditioning& c) {
    std::vector<float> out;
    if (!bars.valid || bars.bars <= 0) {
        return out;
    }
    out.assign(static_cast<size_t>(bars.bars) * kModelInputChannelCount, 0.0f);

    const int mood = std::clamp(static_cast<int>(c.mood), 0, kMoodCount - 1);
    const int genre = std::clamp(static_cast<int>(c.genre), 0, kGenreCount - 1);
    const int stage = std::clamp(static_cast<int>(c.stage), 0, kStageCount - 1);
    const float nudge = static_cast<float>(std::clamp(c.energyNudge, -1.0, 1.0));

    for (int b = 0; b < bars.bars; ++b) {
        float* row = &out[static_cast<size_t>(b) * kModelInputChannelCount];
        std::memcpy(row,
                &bars.values[static_cast<size_t>(b) * kAudioChannelCount],
                sizeof(float) * kAudioChannelCount);
        float* cond = row + kAudioChannelCount;
        cond[mood] = 1.0f;
        cond[kMoodCount] = nudge;
        cond[kMoodCount + 1 + genre] = 1.0f;
        cond[kMoodCount + 1 + kGenreCount + stage] = 1.0f;
    }
    return out;
}

// ----------------------------------------------------------- feature file

std::vector<std::uint8_t> serializeFeatureFile(const FeatureFile& file) {
    std::vector<std::uint8_t> out;
    const char magic[4] = {'S', 'D', 'J', 'F'};
    out.insert(out.end(), magic, magic + 4);
    putU32(out, kFeatureVersion);
    putU32(out, kAudioChannelCount);
    putU32(out, static_cast<std::uint32_t>(file.features.bars));
    putF32(out, static_cast<float>(file.features.firstBeatSeconds));
    putF32(out, static_cast<float>(file.features.barSeconds));
    putU32(out, kCueClassCount);
    for (int i = 0; i < kCueClassCount; ++i) {
        const int bar = i < static_cast<int>(file.teacherBar.size()) ? file.teacherBar[i] : -1;
        putU32(out, static_cast<std::uint32_t>(bar));
    }
    for (float v : file.features.values) {
        putF32(out, v);
    }
    return out;
}

bool parseFeatureFile(const std::uint8_t* data, std::size_t size, FeatureFile* out, std::string* error) {
    if (data == nullptr || out == nullptr || size < 28) {
        setError(error, "file too small");
        return false;
    }
    Reader r(data, size);
    char magic[4];
    std::uint32_t version, channels, bars, classCount;
    float first, barSeconds;
    if (!r.bytes(magic, 4) || std::memcmp(magic, "SDJF", 4) != 0) {
        setError(error, "bad magic");
        return false;
    }
    if (!r.u32(&version) || version != kFeatureVersion) {
        setError(error, "unsupported version");
        return false;
    }
    if (!r.u32(&channels) || channels != kAudioChannelCount) {
        setError(error, "unexpected channel count");
        return false;
    }
    if (!r.u32(&bars) || bars == 0 || bars > 100000 || !r.f32(&first) || !r.f32(&barSeconds) ||
            !(barSeconds > 0.0f) || !std::isfinite(first) || !std::isfinite(barSeconds)) {
        setError(error, "bad header");
        return false;
    }
    if (!r.u32(&classCount) || classCount != kCueClassCount) {
        setError(error, "unexpected class count");
        return false;
    }
    FeatureFile f;
    f.teacherBar.resize(classCount);
    for (std::uint32_t i = 0; i < classCount; ++i) {
        std::uint32_t v;
        if (!r.u32(&v)) {
            setError(error, "truncated labels");
            return false;
        }
        const int bar = static_cast<int>(v);
        if (bar < -1 || bar >= static_cast<int>(bars)) {
            setError(error, "label out of range");
            return false;
        }
        f.teacherBar[i] = bar;
    }
    const std::size_t count = static_cast<std::size_t>(bars) * channels;
    if (r.remaining() != count * 4) {
        setError(error, "wrong amount of feature data");
        return false;
    }
    f.features.values.resize(count);
    for (float& v : f.features.values) {
        r.f32(&v);
        if (!std::isfinite(v)) {
            setError(error, "non-finite feature value");
            return false;
        }
    }
    f.features.valid = true;
    f.features.bars = static_cast<int>(bars);
    f.features.firstBeatSeconds = first;
    f.features.barSeconds = barSeconds;
    *out = std::move(f);
    return true;
}

} // namespace smartdj

namespace smartdj {

int estimateDownbeatOffset(
        const std::vector<HopFeatures>& hops, double hopSeconds, double firstBeatSeconds, double bpm) {
    if (hops.size() < 100 || !(hopSeconds > 0.0) || !(bpm > 40.0) || !(bpm < 260.0)) {
        return 0;
    }
    const double beat = 60.0 / bpm;
    double sum[4] = {0, 0, 0, 0};
    int count[4] = {0, 0, 0, 0};
    const double endSeconds = static_cast<double>(hops.size()) * hopSeconds;
    for (int i = 0; firstBeatSeconds + i * beat + 2 * hopSeconds < endSeconds && i < 4 * 400; ++i) {
        const double t = firstBeatSeconds + i * beat;
        if (t < 0.0) {
            continue;
        }
        const size_t h = static_cast<size_t>(t / hopSeconds);
        // the kick's attack falls in the hop of the beat or the next one
        const float accent = std::max(hops[h].low, hops[h + 1].low);
        sum[i % 4] += accent;
        ++count[i % 4];
    }
    double mean[4];
    int best = 0;
    for (int k = 0; k < 4; ++k) {
        if (count[k] < 8) {
            return 0;
        }
        mean[k] = sum[k] / count[k];
        if (mean[k] > mean[best]) {
            best = k;
        }
    }
    double others = 0.0;
    for (int k = 0; k < 4; ++k) {
        if (k != best) {
            others += mean[k];
        }
    }
    others /= 3.0;
    return mean[best] > 1.08 * others ? best : 0;
}

} // namespace smartdj
