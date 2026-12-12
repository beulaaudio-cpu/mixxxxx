// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjkey.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

namespace smartdj {

namespace {

int mod12(int v) {
    return ((v % 12) + 12) % 12;
}

std::string lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string trim(std::string_view s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) {
        ++b;
    }
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) {
        --e;
    }
    return std::string(s.substr(b, e - b));
}

// "8A" / "8B" with number 1..12
std::optional<MusicalKey> parseCamelot(const std::string& t) {
    if (t.size() < 2 || t.size() > 3) {
        return std::nullopt;
    }
    const char letter = t.back();
    if (letter != 'a' && letter != 'b') {
        return std::nullopt;
    }
    int number = 0;
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(t[i]))) {
            return std::nullopt;
        }
        number = number * 10 + (t[i] - '0');
    }
    if (number < 1 || number > 12) {
        return std::nullopt;
    }
    // 8B = C major, one step clockwise = a fifth up.
    const int majorTonic = mod12((number - 8) * 7);
    if (letter == 'b') {
        return MusicalKey{majorTonic, false};
    }
    return MusicalKey{mod12(majorTonic + 9), true};
}

// "1d" (major) / "1m" (minor) with number 1..12. 1d = C major.
std::optional<MusicalKey> parseOpenKey(const std::string& t) {
    if (t.size() < 2 || t.size() > 3) {
        return std::nullopt;
    }
    const char letter = t.back();
    if (letter != 'd' && letter != 'm') {
        return std::nullopt;
    }
    int number = 0;
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(t[i]))) {
            return std::nullopt;
        }
        number = number * 10 + (t[i] - '0');
    }
    if (number < 1 || number > 12) {
        return std::nullopt;
    }
    const int majorTonic = mod12((number - 1) * 7);
    if (letter == 'd') {
        return MusicalKey{majorTonic, false};
    }
    return MusicalKey{mod12(majorTonic + 9), true};
}

std::optional<MusicalKey> parseName(const std::string& t) {
    if (t.empty()) {
        return std::nullopt;
    }
    static const int kNaturals[7] = {9, 11, 0, 2, 4, 5, 7}; // a b c d e f g
    const char note = t[0];
    if (note < 'a' || note > 'g') {
        return std::nullopt;
    }
    int tonic = kNaturals[note - 'a'];
    size_t pos = 1;
    if (pos < t.size() && (t[pos] == '#')) {
        tonic += 1;
        ++pos;
    } else if (pos < t.size() && t[pos] == 'b') {
        tonic -= 1;
        ++pos;
    }
    tonic = mod12(tonic);

    std::string rest = trim(t.substr(pos));
    if (rest.empty() || rest == "maj" || rest == "major") {
        return MusicalKey{tonic, false};
    }
    if (rest == "m" || rest == "min" || rest == "minor") {
        return MusicalKey{tonic, true};
    }
    return std::nullopt;
}

} // namespace

std::optional<MusicalKey> parseKey(std::string_view text) {
    const std::string t = lower(trim(text));
    if (t.empty()) {
        return std::nullopt;
    }
    if (auto k = parseCamelot(t)) {
        return k;
    }
    if (auto k = parseOpenKey(t)) {
        return k;
    }
    return parseName(t);
}

CamelotPosition toCamelot(MusicalKey key) {
    const int majorTonic = key.minor ? mod12(key.tonic + 3) : key.tonic;
    int number = mod12(majorTonic * 7 + 8);
    if (number == 0) {
        number = 12;
    }
    return {number, key.minor ? 'A' : 'B'};
}

double keyCompatibility(std::optional<MusicalKey> a, std::optional<MusicalKey> b) {
    if (!a || !b) {
        return 0.5;
    }
    const CamelotPosition pa = toCamelot(*a);
    const CamelotPosition pb = toCamelot(*b);
    int diff = std::abs(pa.number - pb.number);
    diff = std::min(diff, 12 - diff);
    if (pa.letter == pb.letter) {
        switch (diff) {
        case 0:
            return 1.0;
        case 1:
            return 0.9;
        case 2:
            return 0.6;
        default:
            return 0.2;
        }
    }
    // Different mode: same number is the relative major/minor.
    if (diff == 0) {
        return 0.9;
    }
    return diff == 1 ? 0.3 : 0.2;
}

} // namespace smartdj
