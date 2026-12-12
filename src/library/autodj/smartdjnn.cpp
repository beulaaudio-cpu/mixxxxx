// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjnn.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numeric>

namespace smartdj {
namespace nn {

namespace {

constexpr char kMagic[4] = {'S', 'D', 'J', 'M'};
constexpr std::uint32_t kVersion = 1;

void setError(std::string* error, const char* text) {
    if (error) {
        *error = text;
    }
}

bool channelsOk(int c) {
    return c >= 1 && c <= kMaxChannels;
}

bool allFinite(const std::vector<float>& v) {
    return std::all_of(v.begin(), v.end(), [](float f) { return std::isfinite(f); });
}

bool layerShapeOk(const ConvLayer& l) {
    return channelsOk(l.inChannels) && channelsOk(l.outChannels) && l.kernel >= 1 &&
            l.kernel <= kMaxKernel && (l.kernel % 2) == 1 && l.dilation >= 1 &&
            l.dilation <= kMaxDilation;
}

bool activationOk(std::uint32_t a) {
    return a <= static_cast<std::uint32_t>(Activation::Tanh);
}

class Reader {
  public:
    Reader(const std::uint8_t* data, std::size_t size)
            : m_data(data),
              m_size(size) {
    }
    std::size_t remaining() const {
        return m_size - m_pos;
    }
    bool u32(std::uint32_t* out) {
        if (remaining() < 4) {
            return false;
        }
        *out = static_cast<std::uint32_t>(m_data[m_pos]) |
                (static_cast<std::uint32_t>(m_data[m_pos + 1]) << 8) |
                (static_cast<std::uint32_t>(m_data[m_pos + 2]) << 16) |
                (static_cast<std::uint32_t>(m_data[m_pos + 3]) << 24);
        m_pos += 4;
        return true;
    }
    bool f32(float* out) {
        std::uint32_t bits;
        if (!u32(&bits)) {
            return false;
        }
        std::memcpy(out, &bits, sizeof(bits));
        return true;
    }
    bool bytes(char* out, std::size_t n) {
        if (remaining() < n) {
            return false;
        }
        std::memcpy(out, m_data + m_pos, n);
        m_pos += n;
        return true;
    }

  private:
    const std::uint8_t* m_data;
    std::size_t m_size;
    std::size_t m_pos = 0;
};

void putU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFF));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
}

void putF32(std::vector<std::uint8_t>& out, float f) {
    std::uint32_t bits;
    std::memcpy(&bits, &f, sizeof(bits));
    putU32(out, bits);
}

float applyActivation(Activation a, float v) {
    switch (a) {
    case Activation::Relu:
        return v > 0.0f ? v : 0.0f;
    case Activation::Sigmoid:
        return 1.0f / (1.0f + std::exp(-v));
    case Activation::Tanh:
        return std::tanh(v);
    case Activation::None:
        break;
    }
    return v;
}

} // namespace

bool Model::setInput(int channels, std::vector<float> mean, std::vector<float> stddev) {
    if (!channelsOk(channels) || !m_layers.empty()) {
        return false;
    }
    if (mean.empty()) {
        mean.assign(channels, 0.0f);
    }
    if (stddev.empty()) {
        stddev.assign(channels, 1.0f);
    }
    if (static_cast<int>(mean.size()) != channels || static_cast<int>(stddev.size()) != channels ||
            !allFinite(mean) || !allFinite(stddev)) {
        return false;
    }
    for (float s : stddev) {
        if (!(s > 0.0f)) {
            return false;
        }
    }
    m_inputChannels = channels;
    m_mean = std::move(mean);
    m_std = std::move(stddev);
    return true;
}

bool Model::addLayer(ConvLayer layer) {
    if (m_inputChannels <= 0 || static_cast<int>(m_layers.size()) >= kMaxLayers ||
            !layerShapeOk(layer)) {
        return false;
    }
    const int expectedIn = m_layers.empty() ? m_inputChannels : m_layers.back().outChannels;
    if (layer.inChannels != expectedIn) {
        return false;
    }
    const std::size_t weightCount = static_cast<std::size_t>(layer.outChannels) *
            layer.inChannels * layer.kernel;
    if (layer.weights.size() != weightCount ||
            layer.bias.size() != static_cast<std::size_t>(layer.outChannels) ||
            !allFinite(layer.weights) || !allFinite(layer.bias)) {
        return false;
    }
    m_layers.push_back(std::move(layer));
    return true;
}

std::size_t Model::parameterCount() const {
    std::size_t n = 0;
    for (const ConvLayer& l : m_layers) {
        n += l.weights.size() + l.bias.size();
    }
    return n;
}

int Model::receptiveFieldRadius() const {
    int radius = 0;
    for (const ConvLayer& l : m_layers) {
        radius += (l.kernel / 2) * l.dilation;
    }
    return radius;
}

std::vector<std::uint8_t> Model::serialize() const {
    std::vector<std::uint8_t> out;
    out.insert(out.end(), kMagic, kMagic + 4);
    putU32(out, kVersion);
    putU32(out, static_cast<std::uint32_t>(m_inputChannels));
    for (float v : m_mean) {
        putF32(out, v);
    }
    for (float v : m_std) {
        putF32(out, v);
    }
    putU32(out, static_cast<std::uint32_t>(m_layers.size()));
    for (const ConvLayer& l : m_layers) {
        putU32(out, static_cast<std::uint32_t>(l.inChannels));
        putU32(out, static_cast<std::uint32_t>(l.outChannels));
        putU32(out, static_cast<std::uint32_t>(l.kernel));
        putU32(out, static_cast<std::uint32_t>(l.dilation));
        putU32(out, static_cast<std::uint32_t>(l.activation));
        for (float v : l.weights) {
            putF32(out, v);
        }
        for (float v : l.bias) {
            putF32(out, v);
        }
    }
    return out;
}

std::optional<Model> Model::parse(const std::uint8_t* data, std::size_t size, std::string* error) {
    if (data == nullptr || size < 16) {
        setError(error, "file too small");
        return std::nullopt;
    }
    if (size > kMaxModelBytes) {
        setError(error, "file too large");
        return std::nullopt;
    }
    Reader r(data, size);
    char magic[4];
    std::uint32_t version = 0;
    std::uint32_t inCh = 0;
    if (!r.bytes(magic, 4) || std::memcmp(magic, kMagic, 4) != 0) {
        setError(error, "bad magic");
        return std::nullopt;
    }
    if (!r.u32(&version) || version != kVersion) {
        setError(error, "unsupported version");
        return std::nullopt;
    }
    if (!r.u32(&inCh) || inCh > kMaxChannels || !channelsOk(static_cast<int>(inCh))) {
        setError(error, "bad input channel count");
        return std::nullopt;
    }
    std::vector<float> mean(inCh);
    std::vector<float> stddev(inCh);
    for (float& v : mean) {
        if (!r.f32(&v)) {
            setError(error, "truncated input normalisation");
            return std::nullopt;
        }
    }
    for (float& v : stddev) {
        if (!r.f32(&v)) {
            setError(error, "truncated input normalisation");
            return std::nullopt;
        }
    }
    Model model;
    if (!model.setInput(static_cast<int>(inCh), std::move(mean), std::move(stddev))) {
        setError(error, "bad input normalisation");
        return std::nullopt;
    }
    std::uint32_t layerCount = 0;
    if (!r.u32(&layerCount) || layerCount < 1 || layerCount > static_cast<std::uint32_t>(kMaxLayers)) {
        setError(error, "bad layer count");
        return std::nullopt;
    }
    for (std::uint32_t li = 0; li < layerCount; ++li) {
        std::uint32_t in, out, kernel, dilation, act;
        if (!r.u32(&in) || !r.u32(&out) || !r.u32(&kernel) || !r.u32(&dilation) || !r.u32(&act)) {
            setError(error, "truncated layer header");
            return std::nullopt;
        }
        if (!activationOk(act)) {
            setError(error, "unknown activation");
            return std::nullopt;
        }
        ConvLayer layer;
        // Range-check before converting or allocating anything large.
        if (in > kMaxChannels || out > kMaxChannels || kernel > kMaxKernel || dilation > kMaxDilation) {
            setError(error, "layer dimension out of range");
            return std::nullopt;
        }
        layer.inChannels = static_cast<int>(in);
        layer.outChannels = static_cast<int>(out);
        layer.kernel = static_cast<int>(kernel);
        layer.dilation = static_cast<int>(dilation);
        layer.activation = static_cast<Activation>(act);
        if (!layerShapeOk(layer)) {
            setError(error, "invalid layer shape");
            return std::nullopt;
        }
        const std::size_t weightCount = static_cast<std::size_t>(out) * in * kernel;
        if (r.remaining() < (weightCount + out) * 4) {
            setError(error, "truncated layer data");
            return std::nullopt;
        }
        layer.weights.resize(weightCount);
        layer.bias.resize(out);
        for (float& v : layer.weights) {
            r.f32(&v);
        }
        for (float& v : layer.bias) {
            r.f32(&v);
        }
        if (!model.addLayer(std::move(layer))) {
            setError(error, "layer does not fit (channel mismatch or non-finite value)");
            return std::nullopt;
        }
    }
    if (r.remaining() != 0) {
        setError(error, "unexpected bytes after the last layer");
        return std::nullopt;
    }
    return model;
}

std::vector<float> Model::forward(const float* x, int steps) const {
    if (!valid() || x == nullptr || steps <= 0) {
        return {};
    }
    // Normalise the input.
    std::vector<float> cur(static_cast<std::size_t>(steps) * m_inputChannels);
    for (int t = 0; t < steps; ++t) {
        for (int c = 0; c < m_inputChannels; ++c) {
            const std::size_t i = static_cast<std::size_t>(t) * m_inputChannels + c;
            cur[i] = (x[i] - m_mean[c]) / m_std[c];
        }
    }
    std::vector<float> next;
    for (const ConvLayer& l : m_layers) {
        next.assign(static_cast<std::size_t>(steps) * l.outChannels, 0.0f);
        const int half = l.kernel / 2;
        for (int t = 0; t < steps; ++t) {
            for (int o = 0; o < l.outChannels; ++o) {
                float acc = l.bias[o];
                const float* w = &l.weights[static_cast<std::size_t>(o) * l.inChannels * l.kernel];
                for (int k = 0; k < l.kernel; ++k) {
                    const int tt = t + (k - half) * l.dilation;
                    if (tt < 0 || tt >= steps) {
                        continue; // zero padding
                    }
                    const float* row = &cur[static_cast<std::size_t>(tt) * l.inChannels];
                    for (int i = 0; i < l.inChannels; ++i) {
                        acc += w[static_cast<std::size_t>(i) * l.kernel + k] * row[i];
                    }
                }
                next[static_cast<std::size_t>(t) * l.outChannels + o] =
                        applyActivation(l.activation, acc);
            }
        }
        cur.swap(next);
    }
    return cur;
}

std::vector<int> pickPeaks(const std::vector<float>& curve, float threshold, int minDistance) {
    std::vector<int> candidates;
    const int n = static_cast<int>(curve.size());
    for (int i = 0; i < n; ++i) {
        if (!(curve[i] >= threshold)) {
            continue;
        }
        const bool leftOk = i == 0 || curve[i] > curve[i - 1];
        const bool rightOk = i == n - 1 || curve[i] >= curve[i + 1];
        if (leftOk && rightOk) {
            candidates.push_back(i);
        }
    }
    // Strongest first; ties keep the earlier bar.
    std::stable_sort(candidates.begin(), candidates.end(), [&](int a, int b) {
        return curve[a] > curve[b];
    });
    const int distance = std::max(1, minDistance);
    std::vector<int> accepted;
    for (int c : candidates) {
        const bool clash = std::any_of(accepted.begin(), accepted.end(), [&](int a) {
            return std::abs(a - c) < distance;
        });
        if (!clash) {
            accepted.push_back(c);
        }
    }
    std::sort(accepted.begin(), accepted.end());
    return accepted;
}

} // namespace nn
} // namespace smartdj
