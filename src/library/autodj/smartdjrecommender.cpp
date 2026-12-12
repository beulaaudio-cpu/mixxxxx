// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjrecommender.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace smartdj {

namespace {

std::string keyText(const std::optional<MusicalKey>& key) {
    if (!key) {
        return "?";
    }
    const CamelotPosition p = toCamelot(*key);
    return std::to_string(p.number) + p.letter;
}

std::string formatReason(double pitchPercent,
        const std::optional<MusicalKey>& from,
        const std::optional<MusicalKey>& to,
        double energy,
        Genre genre) {
    char buf[96];
    std::snprintf(buf,
            sizeof(buf),
            "%+.1f%% pitch, %s -> %s, energy %.2f",
            pitchPercent,
            keyText(from).c_str(),
            keyText(to).c_str(),
            energy);
    std::string out = buf;
    if (genre != Genre::Unknown) {
        out += ", ";
        out += genreProfile(genre).name;
    }
    return out;
}

} // namespace

std::vector<Suggestion> recommend(const TrackProfile& current,
        const std::vector<TrackProfile>& library,
        const RecommendOptions& options,
        std::size_t count) {
    std::vector<Suggestion> result;
    if (count == 0) {
        return result;
    }

    const double currentBpm = foldBpmIntoGenre(current.bpm, current.genre);

    for (const TrackProfile& candidate : library) {
        if (candidate.id == current.id || options.recentTrackIds.count(candidate.id) > 0) {
            continue;
        }
        if (!options.allowedGenres.empty() &&
                options.allowedGenres.count(candidate.genre) == 0) {
            continue;
        }
        if (!(candidate.bpm > 0.0) || !(currentBpm > 0.0)) {
            continue;
        }

        const double candidateBpm = foldBpmIntoGenre(candidate.bpm, candidate.genre);
        const TempoMatch tempo =
                matchTempo(candidateBpm, currentBpm, options.maxPitchPercent);
        if (!tempo.withinLimit) {
            continue;
        }

        const double bpmScore = options.maxPitchPercent > 0.0
                ? 1.0 - std::abs(tempo.pitchPercent) / options.maxPitchPercent
                : 1.0;
        const double keyScore = keyCompatibility(current.key, candidate.key);

        // Unknown energy falls back to the typical energy of the genre.
        const double energy = candidate.energy >= 0.0
                ? candidate.energy
                : genreProfile(candidate.genre).energy;
        const double energyScore =
                std::clamp(1.0 - std::abs(energy - options.targetEnergy), 0.0, 1.0);

        double genreScore;
        if (current.genre == Genre::Unknown || candidate.genre == Genre::Unknown) {
            genreScore = 0.6;
        } else if (current.genre == candidate.genre) {
            genreScore = 1.0;
        } else {
            genreScore = 0.3;
        }

        Suggestion s;
        s.trackId = candidate.id;
        s.tempo = tempo;
        s.score = kWeightBpm * bpmScore + kWeightKey * keyScore +
                kWeightEnergy * energyScore + kWeightGenre * genreScore;
        s.reason = formatReason(
                tempo.pitchPercent, current.key, candidate.key, energy, candidate.genre);
        result.push_back(std::move(s));
    }

    // Best first; equal scores keep library order so results are stable.
    std::stable_sort(result.begin(), result.end(), [](const Suggestion& a, const Suggestion& b) {
        return a.score > b.score;
    });
    if (result.size() > count) {
        result.resize(count);
    }
    return result;
}

} // namespace smartdj
