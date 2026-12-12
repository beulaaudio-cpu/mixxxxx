// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Fuzzy title/artist search that understands Tamil transliteration spelling
// differences (Vaathi = Vathi, Koothu = Kuthu). Qt-free.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace smartdj {

struct SearchEntry {
    int id = -1;
    std::string artist;
    std::string title;
};

struct SearchResult {
    int id = -1;
    double score = 0.0;  // 0..1, higher is better
};

// Lower-cases ASCII letters and folds common Tamil transliteration variants so
// that different spellings of the same sound compare equal:
// zh->l, th/dh/bh/gh/kh/ph->t/d/b/g/k/p, w->v, ee->i, oo->u, then any doubled
// letter (aa, tt, ll ...) becomes a single letter. Non-ASCII bytes (Tamil
// script) are kept as is.
std::string foldForSearch(std::string_view text);

// Levenshtein distance between two strings.
int editDistance(std::string_view a, std::string_view b);

// Every word of the query must match a word of the title or artist (after
// folding): exactly, as a prefix, or with a small typo (1 edit for words of
// 4-6 letters, 2 for longer words; none for short words). Results are sorted
// best first; titles count more than artists.
std::vector<SearchResult> searchTracks(std::string_view query,
        const std::vector<SearchEntry>& entries,
        std::size_t maxResults = 10);

} // namespace smartdj
