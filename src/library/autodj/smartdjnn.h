// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// MixNet-Tiny runtime: a small stack of 1-D convolutions over the bars of a
// song, written in plain C++ so it runs on a very low-end PC with no extra
// library. The training tool writes a ".sdjm" file; this code loads and runs
// it. Qt-free.
//
// File format "SDJM" version 1 (all integers uint32 little endian, floats
// IEEE-754 float32 little endian):
//   magic            4 bytes  "SDJM"
//   version          uint32   1
//   inputChannels    uint32
//   inputMean        float32 x inputChannels
//   inputStd         float32 x inputChannels   (must be > 0)
//   layerCount       uint32   1..16
//   per layer:
//     in, out, kernel, dilation, activation   uint32 x 5
//     weights        float32 x (out * in * kernel), index [o][i][k]
//     bias           float32 x out
// No bytes may follow the last layer.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace smartdj {
namespace nn {

enum class Activation : std::uint32_t {
    None = 0,
    Relu = 1,
    Sigmoid = 2,
    Tanh = 3,
};

struct ConvLayer {
    int inChannels = 0;
    int outChannels = 0;
    int kernel = 1;      // odd, "same" padding with zeros
    int dilation = 1;
    Activation activation = Activation::None;
    std::vector<float> weights; // [out][in][kernel]
    std::vector<float> bias;    // [out]
};

constexpr std::size_t kMaxModelBytes = 16 * 1024 * 1024;
constexpr int kMaxLayers = 16;
constexpr int kMaxChannels = 512;
constexpr int kMaxKernel = 15;
constexpr int kMaxDilation = 32;

class Model {
  public:
    // Parses a model file. Returns nullopt and fills `error` (if given) for
    // anything that is not a well-formed, finite, size-exact model.
    static std::optional<Model> parse(const std::uint8_t* data,
            std::size_t size,
            std::string* error = nullptr);

    // Building a model in code (tests, tools). Returns false and leaves the
    // model unchanged if the layer does not fit the previous one or is invalid.
    bool setInput(int channels, std::vector<float> mean = {}, std::vector<float> stddev = {});
    bool addLayer(ConvLayer layer);

    std::vector<std::uint8_t> serialize() const;

    int inputChannels() const {
        return m_inputChannels;
    }
    int outputChannels() const {
        return m_layers.empty() ? 0 : m_layers.back().outChannels;
    }
    std::size_t layerCount() const {
        return m_layers.size();
    }
    std::size_t parameterCount() const;
    // How many bars around a bar the output depends on (one side).
    int receptiveFieldRadius() const;
    bool valid() const {
        return m_inputChannels > 0 && !m_layers.empty();
    }

    // x is steps x inputChannels, row-major (one row per bar). Returns
    // steps x outputChannels, or an empty vector if the model is not valid,
    // steps <= 0, or x is null.
    std::vector<float> forward(const float* x, int steps) const;

  private:
    int m_inputChannels = 0;
    std::vector<float> m_mean;
    std::vector<float> m_std;
    std::vector<ConvLayer> m_layers;
};

// Picks the bars where a per-bar probability curve peaks: local maxima at or
// above `threshold`, at least `minDistance` bars apart (the stronger peak
// wins). Returns bar indices in ascending order.
std::vector<int> pickPeaks(const std::vector<float>& curve, float threshold, int minDistance);

} // namespace nn
} // namespace smartdj
