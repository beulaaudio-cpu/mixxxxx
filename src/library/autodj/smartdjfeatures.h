// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// The "listener": turns decoded audio plus the beat grid into one row of
// numbers per bar. The same code feeds the app and (through .sdjf dump
// files) the training tool, so what the model is trained on is exactly what it
// sees at run time. Qt-free, cheap DSP only (no FFT) so it runs on a very
// low-end PC.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "library/autodj/smartdjfloor.h"
#include "library/autodj/smartdjgenre.h"

namespace smartdj {

// ----------------------------------------------------------------- channels
// Audio channels, one value per bar. The order is part of the model contract:
// never reorder, only append (and bump kFeatureVersion).
enum FeatureChannel : int {
    kLoudMean = 0,     // mean RMS in the bar, relative to the song
    kLoudMax,          // peak hop RMS in the bar
    kBandLow,          // < 200 Hz
    kBandMid,          // 200 - 2000 Hz
    kBandHigh,         // > 2000 Hz
    kZeroCross,        // zero crossings per sample: brightness / noisiness
    kOnset,            // mean positive log-energy rise: onset density
    kTilt,             // high band share of the energy
    kLoudDelta,        // change in loudness from the previous bar
    kLoudStd,          // loudness movement inside the bar
    kPosFrac,          // bar / song length
    kBarsToEnd,        // min(bars left, 64) / 64
    kBarsFromStart,    // min(bars played, 64) / 64
    kVoice,            // singing-voice probability (0 until a voice model exists)
    kLyricStart,       // 1 if a lyric line starts in this bar
    kLyricKnown,       // 1 if lyric line times are known for this song
    kAudioChannelCount
};
constexpr int kFeatureVersion = 1;

// The DJ's choices, repeated on every row of the model input.
enum class Stage : int {
    DanceFloor = 0,
    Wedding,
    Procession,
    StageShow,
    Count
};
constexpr int kMoodCount = 4;
constexpr int kGenreCount = 10;  // Genre enum incl. Unknown
constexpr int kStageCount = static_cast<int>(Stage::Count);
constexpr int kConditioningChannelCount = kMoodCount + 1 + kGenreCount + kStageCount;
constexpr int kModelInputChannelCount = kAudioChannelCount + kConditioningChannelCount;

struct Conditioning {
    Mood mood = Mood::Build;
    double energyNudge = 0.0;   // -1..1 (the energy up/down buttons)
    Genre genre = Genre::Unknown;
    Stage stage = Stage::DanceFloor;
};

// Output classes of the model, one probability per bar each.
enum CueClass : int {
    kClassDrop = 0,
    kClassBreakdown,
    kClassDrop2,
    kClassMixOut,
    kClassMixIn,
    kClassMiddle,
    kCueClassCount
};

// ------------------------------------------------------------ hop collector
struct HopFeatures {
    float rms = 0.0f;
    float low = 0.0f;
    float mid = 0.0f;
    float high = 0.0f;
    float zeroCross = 0.0f;
};

// Feeds on interleaved samples and emits one HopFeatures per hop (50 ms).
class HopFeatureCollector {
  public:
    HopFeatureCollector(int sampleRate, int channels, double hopSeconds = 0.05);

    void process(const float* interleaved, std::size_t frames);
    // Flushes the last partial hop.
    void finish();

    const std::vector<HopFeatures>& hops() const {
        return m_hops;
    }
    double hopSeconds() const {
        return static_cast<double>(m_hopFrames) / m_sampleRate;
    }

  private:
    void closeHop();

    int m_sampleRate;
    int m_channels;
    std::size_t m_hopFrames;
    float m_lowCoef;
    float m_midCoef;
    float m_lpLow = 0.0f;
    float m_lpMid = 0.0f;
    float m_prevSample = 0.0f;
    std::size_t m_framesInHop = 0;
    double m_sumTotal = 0.0;
    double m_sumLow = 0.0;
    double m_sumMid = 0.0;
    double m_sumHigh = 0.0;
    std::size_t m_crossings = 0;
    std::vector<HopFeatures> m_hops;
};

// -------------------------------------------------------------- bar features
struct BarFeatures {
    bool valid = false;
    int bars = 0;
    double firstBeatSeconds = 0.0;
    double barSeconds = 0.0;
    std::vector<float> values;  // bars x kAudioChannelCount, row-major
    std::string note;           // why it is not valid
};

// Optional lyric line start times (seconds). Empty = lyrics unknown.
BarFeatures computeBarFeatures(const std::vector<HopFeatures>& hops,
        double hopSeconds,
        double firstBeatSeconds,
        double bpm,
        const std::vector<double>& lyricLineStartSeconds = {});

// Which of the first 4 beats is the real start of a bar (0..3)? The beat grid
// only says where beats are; the bar start is where the kick lands hardest.
// Returns 0 when no beat stands out clearly.
int estimateDownbeatOffset(const std::vector<HopFeatures>& hops, double hopSeconds, double firstBeatSeconds, double bpm);

// Appends the DJ's choices to every row: bars x kModelInputChannelCount.
std::vector<float> buildModelInput(const BarFeatures& bars, const Conditioning& conditioning);

// ----------------------------------------------------------- feature file
// ".sdjf" dump read by the training tool (version 1, little endian):
//   "SDJF", uint32 version, uint32 audioChannels, uint32 bars,
//   float32 firstBeatSeconds, float32 barSeconds,
//   uint32 classCount, int32 teacherBar[classCount] (-1 = none),
//   float32 values[bars * audioChannels]
// teacherBar holds the bars the rule-based cue generator picked: the weak
// labels the first model is bootstrapped from.
struct FeatureFile {
    BarFeatures features;
    std::vector<int> teacherBar; // kCueClassCount entries
};

std::vector<std::uint8_t> serializeFeatureFile(const FeatureFile& file);
bool parseFeatureFile(const std::uint8_t* data, std::size_t size, FeatureFile* out, std::string* error = nullptr);

} // namespace smartdj
