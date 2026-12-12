// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Cue generator: turns a loudness curve plus the beat grid into the seven
// DJ cues (Start, Drop, Breakdown, Drop 2, Middle, Mix out, End). Qt-free.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace smartdj {

// Collects RMS loudness per hop from decoded audio. Feed interleaved samples
// in chunks of any size; it is cheap enough for an analyzer thread.
class LoudnessCollector {
  public:
    LoudnessCollector(int sampleRate, int channels, double hopSeconds = 0.05);

    void process(const float* interleaved, std::size_t frames);
    // Flushes the last partial hop. Call once when the track is finished.
    void finish();

    const std::vector<float>& hops() const {
        return m_hops;
    }
    double hopSeconds() const {
        return static_cast<double>(m_hopFrames) / m_sampleRate;
    }

  private:
    int m_sampleRate;
    int m_channels;
    std::size_t m_hopFrames;
    std::size_t m_framesInHop = 0;
    double m_sumSquares = 0.0;
    std::vector<float> m_hops;
};

struct CueGeneratorInput {
    std::vector<float> hopLoudness;  // RMS per hop
    double hopSeconds = 0.05;
    double firstBeatSeconds = 0.0;
    double bpm = 0.0;
};

struct CueSuggestion {
    int hotcueNumber = 0;            // 1..7 (fixed pad order)
    std::string label;
    double positionSeconds = 0.0;
    std::uint32_t rgb = 0;           // 0xRRGGBB
};

struct CueAnalysis {
    bool valid = false;              // false: track too short or flat, no cues
    std::vector<CueSuggestion> cues; // ordered by hotcue number
    std::optional<double> introEndSeconds;
    std::optional<double> outroStartSeconds;
    double energy = 0.5;             // rough 0..1 estimate
    std::string note;
};

// Fixed pad order and labels.
constexpr int kCueStart = 1;
constexpr int kCueDrop = 2;
constexpr int kCueBreakdown = 3;
constexpr int kCueDrop2 = 4;
constexpr int kCueMiddle = 5;
constexpr int kCueMixOut = 6;
constexpr int kCueEnd = 7;

CueAnalysis generateCues(const CueGeneratorInput& input);

} // namespace smartdj
