// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Harmonic key parsing and compatibility scoring. Qt-free.
#pragma once

#include <optional>
#include <string_view>

namespace smartdj {

struct MusicalKey {
    int tonic;   // pitch class, C = 0 ... B = 11
    bool minor;

    bool operator==(const MusicalKey&) const = default;
};

// Parses Camelot ("8A", "8B"), Open Key ("1m", "1d") and normal names
// ("Am", "F#m", "Bb", "C", "A minor", "Eb major"). Returns nullopt if the
// text is empty or not a key.
std::optional<MusicalKey> parseKey(std::string_view text);

// Camelot wheel position: number 1..12 and letter ('A' = minor, 'B' = major).
struct CamelotPosition {
    int number;
    char letter;
};
CamelotPosition toCamelot(MusicalKey key);

// 1.0 same key, 0.9 neighbour (+-1) or relative major/minor, 0.6 two steps away,
// 0.3 other mixes, 0.2 clash. If either key is unknown the result is neutral
// (0.5).
double keyCompatibility(std::optional<MusicalKey> a, std::optional<MusicalKey> b);

} // namespace smartdj
