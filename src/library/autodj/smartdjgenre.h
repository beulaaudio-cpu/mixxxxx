// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Genre mapping from library tags plus typical tempo/energy per genre for
// Tamil Nadu DJ sets. The numbers are editable defaults: tune them on the DJ's
// real library. Qt-free.
#pragma once

#include <string_view>

namespace smartdj {

enum class Genre {
    Unknown,
    Kuthu,
    TamilBeat,
    Gaana,
    Folk,
    Melody,
    Retro,
    Remix,
    Rap,
    Devotional,
};

struct GenreProfile {
    Genre genre;
    const char* name;
    double minBpm;   // typical tempo window (inclusive)
    double maxBpm;
    double energy;   // typical energy 0..1
};

// Maps free text (a tag like "Kuthu / Dance" or "Tamil") to a genre. Unknown
// text gives Genre::Unknown.
Genre genreFromTag(std::string_view tag);

const GenreProfile& genreProfile(Genre genre);

// Folds a BPM that was detected at half or double speed into the genre's
// window (e.g. 190 -> 95 for Kuthu). If no reading fits, returns the reading
// closest to the window. Unknown genre or invalid BPM returns the input.
double foldBpmIntoGenre(double bpm, Genre genre);

} // namespace smartdj
