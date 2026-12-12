// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Next-song recommender. Qt-free so it can be unit tested alone.
#pragma once

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "library/autodj/smartdjbpm.h"
#include "library/autodj/smartdjgenre.h"
#include "library/autodj/smartdjkey.h"

namespace smartdj {

struct TrackProfile {
    int id = -1;
    std::string artist;
    std::string title;
    Genre genre = Genre::Unknown;
    double bpm = 0.0;                 // as detected (may be half/double time)
    std::optional<MusicalKey> key;
    double energy = -1.0;             // 0..1, negative = unknown
    double durationSeconds = 0.0;
};

struct RecommendOptions {
    double targetEnergy = 0.6;
    double maxPitchPercent = kDefaultMaxPitchPercent;
    std::set<Genre> allowedGenres;    // empty = all
    std::set<int> recentTrackIds;     // never suggested again
};

struct Suggestion {
    int trackId = -1;
    double score = 0.0;               // 0..1
    TempoMatch tempo;
    std::string reason;               // e.g. "+2.1% pitch, 8A -> 9A, energy 0.80, Kuthu"
};

// Weights from the plan: BPM 0.35, key 0.2, energy 0.25, genre 0.2.
constexpr double kWeightBpm = 0.35;
constexpr double kWeightKey = 0.20;
constexpr double kWeightEnergy = 0.25;
constexpr double kWeightGenre = 0.20;

// Scores every library track against the track that is playing and returns the
// best `count`, best first. Excluded: the current track, recently played
// tracks, genres the DJ has switched off, and tracks whose tempo cannot be
// matched within the pitch limit (or that have no BPM).
std::vector<Suggestion> recommend(const TrackProfile& current,
        const std::vector<TrackProfile>& library,
        const RecommendOptions& options,
        std::size_t count = 5);

} // namespace smartdj
