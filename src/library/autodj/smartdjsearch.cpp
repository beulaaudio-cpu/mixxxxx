// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjsearch.h"

#include <algorithm>
#include <cctype>

namespace smartdj {

namespace {

void replaceAll(std::string& s, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return;
    }
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}

// A "word character": ASCII letters/digits, or any byte of a multi-byte UTF-8
// sequence (so Tamil script is kept together).
bool isWordByte(unsigned char c) {
    return std::isalnum(c) != 0 || c >= 0x80;
}

std::vector<std::string> splitWords(std::string_view folded) {
    std::vector<std::string> words;
    std::string cur;
    for (char raw : folded) {
        if (isWordByte(static_cast<unsigned char>(raw))) {
            cur.push_back(raw);
        } else if (!cur.empty()) {
            words.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) {
        words.push_back(cur);
    }
    return words;
}

int allowedTypos(size_t length) {
    if (length <= 3) {
        return 0;
    }
    return length <= 6 ? 1 : 2;
}

// Quality of matching a query word to a candidate word: 1.0 exact, 0.8 prefix,
// 0.6 typo, 0 no match.
double wordScore(const std::string& q, const std::string& w) {
    if (q == w) {
        return 1.0;
    }
    if (w.size() > q.size() && w.compare(0, q.size(), q) == 0) {
        return 0.8;
    }
    const int allowed = allowedTypos(q.size());
    if (allowed > 0) {
        if (editDistance(q, w) <= allowed) {
            return 0.6;
        }
        // A typo inside the part the user has typed so far.
        if (w.size() > q.size() &&
                editDistance(q, std::string_view(w).substr(0, q.size())) <= allowed) {
            return 0.5;
        }
    }
    return 0.0;
}

double bestWordScore(const std::string& q, const std::vector<std::string>& words) {
    double best = 0.0;
    for (const auto& w : words) {
        best = std::max(best, wordScore(q, w));
    }
    return best;
}

} // namespace

std::string foldForSearch(std::string_view text) {
    std::string s;
    s.reserve(text.size());
    for (char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        s.push_back(c < 0x80 ? static_cast<char>(std::tolower(c)) : raw);
    }
    replaceAll(s, "zh", "l");
    for (const char* h : {"th", "dh", "bh", "gh", "kh", "ph"}) {
        const std::string pair = h;
        replaceAll(s, pair, std::string(1, pair[0]));
    }
    replaceAll(s, "w", "v");
    replaceAll(s, "ee", "i");
    replaceAll(s, "oo", "u");
    // Doubled ASCII letters become one (aa, tt, ll ...).
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (!out.empty() && out.back() == c && std::isalpha(static_cast<unsigned char>(c))) {
            continue;
        }
        out.push_back(c);
    }
    return out;
}

int editDistance(std::string_view a, std::string_view b) {
    std::vector<int> prev(b.size() + 1);
    std::vector<int> cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) {
        prev[j] = static_cast<int>(j);
    }
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = static_cast<int>(i);
        for (size_t j = 1; j <= b.size(); ++j) {
            const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

std::vector<SearchResult> searchTracks(std::string_view query,
        const std::vector<SearchEntry>& entries,
        std::size_t maxResults) {
    std::vector<SearchResult> results;
    const std::vector<std::string> queryWords = splitWords(foldForSearch(query));
    if (queryWords.empty() || maxResults == 0) {
        return results;
    }

    for (const SearchEntry& entry : entries) {
        const std::vector<std::string> titleWords = splitWords(foldForSearch(entry.title));
        const std::vector<std::string> artistWords = splitWords(foldForSearch(entry.artist));

        double total = 0.0;
        bool allMatch = true;
        for (const std::string& q : queryWords) {
            const double t = bestWordScore(q, titleWords);
            const double a = 0.7 * bestWordScore(q, artistWords);
            const double best = std::max(t, a);
            if (best <= 0.0) {
                allMatch = false;
                break;
            }
            total += best;
        }
        if (!allMatch) {
            continue;
        }
        double score = total / static_cast<double>(queryWords.size());
        // Small bonus when the query covers the whole title (same words).
        if (queryWords.size() == titleWords.size()) {
            score = std::min(1.0, score + 0.05);
        }
        results.push_back({entry.id, score});
    }

    std::stable_sort(results.begin(), results.end(),
            [](const SearchResult& a, const SearchResult& b) { return a.score > b.score; });
    if (results.size() > maxResults) {
        results.resize(maxResults);
    }
    return results;
}

} // namespace smartdj
