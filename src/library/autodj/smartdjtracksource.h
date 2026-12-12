// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Where SmartDJ gets its songs from. ITrackSource is implemented by the local
// Mixxx library (smartdjlocalsource.h) and later by online services. The
// conversion from raw database values to a LibraryTrack is Qt-free so it can
// be unit tested alone.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "library/autodj/smartdjrecommender.h"

namespace smartdj {

// Raw cue as stored in the Mixxx database. Positions are engine sample
// positions (two samples per frame); a negative position means "not set".
struct RawCue {
    int type = 0;
    double positionSamples = -1.0;
    double lengthSamples = 0.0;
    int hotcue = -1;                 // 0-based hotcue index, -1 = not a hotcue
    std::string label;
};

// Cue type numbers used in the database (see mixxx::CueType).
constexpr int kRawCueHotCue = 1;
constexpr int kRawCueIntro = 6;
constexpr int kRawCueOutro = 7;

struct RawTrackRow {
    int id = -1;
    std::string artist;
    std::string title;
    std::string genre;
    std::string keyText;
    int keyId = 0;                   // Mixxx ChromaticKey, 0 = unknown
    double bpm = 0.0;
    double durationSeconds = 0.0;
    int sampleRate = 0;
    int timesPlayed = 0;
    std::string lastPlayedAt;        // empty = never
    std::string location;
};

struct LibraryTrack {
    TrackProfile profile;
    int playCount = 0;
    std::string lastPlayedAt;
    std::string location;
    std::string source;              // which ITrackSource it came from

    // From cues, in seconds in the file. Absent if the cue is not set.
    std::optional<double> introEndSeconds;
    std::optional<double> outroStartSeconds;
    std::optional<double> dropSeconds;     // hotcue labelled "Drop", else the intro end
    std::map<int, double> hotcueSeconds;   // hotcue number (1-based) -> seconds
};

// Converts a database row plus its cues into a LibraryTrack. `storedEnergy` is
// the energy saved by the smart cues analyzer (negative = unknown). Never
// throws; missing data just stays unset.
LibraryTrack makeLibraryTrack(const RawTrackRow& row,
        const std::vector<RawCue>& cues,
        double storedEnergy,
        const std::string& sourceName);

// Mixxx ChromaticKey id (1..24, 0 = unknown) to a key.
std::optional<MusicalKey> keyFromChromaticKeyId(int keyId);

class ITrackSource {
  public:
    virtual ~ITrackSource() = default;

    // Short name shown to the DJ, e.g. "Local library".
    virtual std::string name() const = 0;
    // Everything this source can offer right now.
    virtual std::vector<LibraryTrack> loadTracks() = 0;
};

} // namespace smartdj
