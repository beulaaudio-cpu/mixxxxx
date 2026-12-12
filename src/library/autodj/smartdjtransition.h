// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Transition planner. It looks at the per-bar waveform features of both songs
// (not at a fixed song structure: Indian songs do not follow intro/drop/outro)
// and chooses a DJ technique:
//   - DoubleLoop   : loop the beat-only bars of both songs, release the new one
//   - LoopBridge   : loop the beat-only bars of the playing song, strip melody
//                    and voice with the EQ, drop the new song in on the downbeat
//   - BassSwapBlend: long layered blend with staggered bass / mid / high swap
//   - SpectralFade : no beat match: enter where both songs sound alike
//   - EchoCut      : filter-thin the old song and cut the new one in on a downbeat
// The result is a script of control curves and events (in bars) that the
// controller plays on the decks. Qt-free, pure functions.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "library/autodj/smartdjcues.h"
#include "library/autodj/smartdjfeatures.h"
#include "library/autodj/smartdjnn.h"
#include "library/autodj/smartdjplanner.h"

namespace smartdj {

enum class Technique {
    DoubleLoop = 0,
    LoopBridge,
    BassSwapBlend,
    SpectralFade,
    EchoCut,
    Taught,   // replays a transition the DJ recorded in Teach mode
    StemBridge,    // loop the drums of the playing song, mute its vocals and melody, drop the new song in
    AcapellaSwap,  // the new song's vocals over the old song's instrumental, then the instruments swap
    Count
};
constexpr int kTechniqueCount = static_cast<int>(Technique::Count);
const char* techniqueName(Technique t);

// What the AI hears in a song, bar by bar, all 0..1.
struct SongShape {
    int bars = 0;
    double firstBeatSeconds = 0.0;
    double barSeconds = 0.0;
    std::vector<float> beatOnly;  // drums / bass without much melody or voice
    std::vector<float> density;   // how full the sound is (loudness)
    std::vector<float> voiceish;  // how much mid-band melody / voice there is
    std::vector<float> vocal;     // singing per bar from the vocal stem (empty = unknown)
    bool valid() const {
        return bars > 0 && barSeconds > 0.0 && static_cast<int>(beatOnly.size()) == bars;
    }
};
SongShape analyzeShape(const BarFeatures& features, const std::vector<float>* vocalPerBar = nullptr);

struct LoopWindow {
    int startBar = 0;
    int bars = 0;
    float score = 0.0f;  // mean beat-only score, 0..1
};
// Windows of `bars` bars inside [fromBar, toBar) that are mostly beat, best first.
std::vector<LoopWindow> findBeatLoops(const SongShape& shape, int bars, int fromBar, int toBar, float minScore = 0.55f);

// Hot cues from what the waveform sounds like (not from a fixed song structure):
//   1 Start   first beat (kept from the rules)
//   2 Beat in   where a steady beat-only section first appears: a place to bring the song in
//   3 Loop A    the best beat-only section for looping
//   4 Loop B    another one, far from the first
//   5 Quiet     the thinnest part: a breather, good for entering under
//   6 Mix out   the best beat-only section near the end: where to leave the song
//   7 End       kept from the rules
// Anything the waveform cannot supply keeps the rule generator cue.
CueAnalysis waveformCues(const CueAnalysis& rules, const BarFeatures& features);

// ------------------------------------------------------------------ script
enum class Control {
    AVol, ALow, AMid, AHigh, AFilter,
    BVol, BLow, BMid, BHigh, BFilter,
    // Stems (only on songs separated into stems): volume of each part, 1 = as is, 0 = muted.
    ADrums, ABass, AMelody, AVocal,
    BDrums, BBass, BMelody, BVocal,
    Count
};
inline bool isDeckB(Control c) {
    return (c >= Control::BVol && c <= Control::BFilter) || (c >= Control::BDrums && c <= Control::BVocal);
}
struct Keyframe {
    double bar = 0.0;
    double value = 0.0;
};
struct ControlTrack {
    Control control = Control::AVol;
    std::vector<Keyframe> keys;  // sorted by bar, linear in between
};
enum class EventType { PlayB, StopA, LoopA, LoopOffA, LoopB, LoopOffB };
struct ScriptEvent {
    double bar = 0.0;
    EventType type = EventType::PlayB;
    int beats = 0;  // loop length in beats
};

// Value of a control at a bar (rest value if the script does not touch it).
double evaluate(const std::vector<ControlTrack>& tracks, Control control, double bar);
double restValue(Control control);

constexpr int kRlFeatures = 10;

// One transition the DJ did by hand in Teach mode, kept as a script in bars
// plus the context it was used in (where in the songs, what the songs sounded like).
struct TeachedMix {
    std::vector<ControlTrack> tracks;
    std::vector<ScriptEvent> events;
    double totalBars = 0.0;
    bool sync = false;
    double aEntryBar = 0.0;   // bar of the outgoing song where it began
    double bEntryBar = 0.0;   // bar of the incoming song it started from
    float aFrac = 0.0f;       // how far into the songs (0..1)
    float bFrac = 0.0f;
    float aDensity = 0.0f, aBeat = 0.0f, aVoice = 0.0f;  // sound around the join
    float bDensity = 0.0f, bBeat = 0.0f, bVoice = 0.0f;
    float rating = 1.0f;      // the DJ's thumbs change this
};

struct TransitionPlan {
    bool valid = false;
    Technique technique = Technique::BassSwapBlend;
    double startPlaybackSeconds = 0.0;   // on the playing deck, bar aligned
    double totalBars = 0.0;
    double barPlaybackSeconds = 0.0;
    double incomingStartSeconds = 0.0;   // position in the incoming file
    double incomingRate = 1.0;
    bool sync = false;
    std::vector<ControlTrack> tracks;
    std::vector<ScriptEvent> events;
    float score = 0.0f;
    int taughtIndex = -1;                // which Teach-mode mix was replayed
    float context[kRlFeatures] = {};     // what the policy saw when it chose
    std::string description;             // one line for the DJ
    std::string note;                    // why invalid
};

struct TransitionInput {
    SongShape outgoing;
    SongShape incoming;
    BarFeatures outgoingFeatures;
    BarFeatures incomingFeatures;
    double outgoingBpm = 0.0;       // library BPM of the file
    double incomingBpm = 0.0;
    double outgoingRate = 1.0;      // deck rate ratio
    double positionSeconds = 0.0;   // playback seconds of the playing deck
    double durationFileSeconds = 0.0;
    MixLength length = MixLength::Medium;
    double maxPitchPercent = kDefaultMaxPitchPercent;
    double minLeadSeconds = 4.0;
    bool outgoingStems = false;          // both songs are stem files: stems can be muted
    bool incomingStems = false;
    std::vector<TeachedMix> taught;      // the DJ's own recorded transitions
    // Reinforcement learning: a learned value per technique for this situation
    // (see smartdjrl.h). Empty = no learned preference yet.
    std::function<float(Technique, const float* context)> policyValue;
    float explore = 0.0f;                // chance of trying a random valid technique
    float randomUnit = 1.0f;             // a random number in [0,1), supplied by the caller
    float randomUnit2 = 0.0f;            // a second one, picks which technique to try
    std::optional<Technique> avoid;  // the technique used last time, for variety
    std::optional<Technique> force;  // for tests / DJ choice
    // Optional learned judge: how naturally do the `window` bars of the
    // outgoing song before the join continue into the incoming song from
    // incomingBar? 0..1. Missing = a simple feature distance is used.
    std::function<float(int outgoingJoinBar, int incomingBar)> pairScore;
};

TransitionPlan planTransition(const TransitionInput& in);

constexpr int kTransitionChannels = 10;
constexpr int kTransitionWindow = 4;

// The trained TransitionNet (res/smartdj/transition.sdjm): 0..1 how naturally
// the 4 bars before aJoinBar of the playing song continue into the 4 bars of
// the incoming song from bBar. 0.5 if the model or the bars are not usable.
bool modelFitsTransition(const nn::Model& model);
float transitionFit(const nn::Model& model, const BarFeatures& a, int aJoinBar, const BarFeatures& b, int bBar);

// Plain feature distance based continuity (used when no network is available).
float featureContinuity(const BarFeatures& a, int aJoinBar, const BarFeatures& b, int bBar);

} // namespace smartdj
