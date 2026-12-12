// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjgenre.h"

#include <cctype>
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

namespace smartdj {

namespace {

// Editable defaults. Tune on the DJ's real library.
const GenreProfile kProfiles[] = {
        {Genre::Unknown, "Unknown", 0.0, 999.0, 0.5},
        {Genre::Kuthu, "Kuthu", 88.0, 105.0, 0.9},
        {Genre::TamilBeat, "Tamil Beat", 95.0, 130.0, 0.8},
        {Genre::Gaana, "Gaana", 80.0, 110.0, 0.75},
        {Genre::Folk, "Folk", 85.0, 115.0, 0.7},
        {Genre::Melody, "Melody", 60.0, 95.0, 0.3},
        {Genre::Retro, "Retro", 70.0, 120.0, 0.4},
        {Genre::Remix, "Remix", 110.0, 135.0, 0.9},
        {Genre::Rap, "Rap", 80.0, 100.0, 0.7},
        {Genre::Devotional, "Devotional", 70.0, 110.0, 0.4},
};

std::vector<std::string> tokenize(std::string_view text) {
    std::vector<std::string> tokens;
    std::string current;
    for (char raw : text) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (std::isalnum(c)) {
            current.push_back(static_cast<char>(std::tolower(c)));
        } else if (!current.empty()) {
            tokens.push_back(current);
            current.clear();
        }
    }
    if (!current.empty()) {
        tokens.push_back(current);
    }
    return tokens;
}

bool hasAny(const std::vector<std::string>& tokens,
        std::initializer_list<const char*> words) {
    for (const auto& t : tokens) {
        for (const char* w : words) {
            if (t == w) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

Genre genreFromTag(std::string_view tag) {
    const auto tokens = tokenize(tag);
    if (tokens.empty()) {
        return Genre::Unknown;
    }
    // Order matters: specific genres first, the generic "tamil" last.
    if (hasAny(tokens, {"kuthu", "koothu", "kuththu", "kooththu"})) {
        return Genre::Kuthu;
    }
    if (hasAny(tokens, {"gaana", "gana"})) {
        return Genre::Gaana;
    }
    if (hasAny(tokens, {"remix", "edm", "club", "mashup"})) {
        return Genre::Remix;
    }
    if (hasAny(tokens, {"rap", "hiphop"}) ||
            (hasAny(tokens, {"hip"}) && hasAny(tokens, {"hop"}))) {
        return Genre::Rap;
    }
    if (hasAny(tokens, {"devotional", "bhakti", "bhakthi", "bhajan"})) {
        return Genre::Devotional;
    }
    if (hasAny(tokens, {"folk", "naatupura", "nattupura", "villupattu"})) {
        return Genre::Folk;
    }
    if (hasAny(tokens, {"melody", "melodies", "romantic"})) {
        return Genre::Melody;
    }
    if (hasAny(tokens, {"retro", "oldies", "classic", "evergreen", "80s", "90s"})) {
        return Genre::Retro;
    }
    if (hasAny(tokens, {"beat", "mass", "dance", "tamil", "kollywood", "pop"})) {
        return Genre::TamilBeat;
    }
    return Genre::Unknown;
}

const GenreProfile& genreProfile(Genre genre) {
    for (const GenreProfile& p : kProfiles) {
        if (p.genre == genre) {
            return p;
        }
    }
    return kProfiles[0];
}

double foldBpmIntoGenre(double bpm, Genre genre) {
    if (!(bpm > 0.0) || !std::isfinite(bpm) || genre == Genre::Unknown) {
        return bpm;
    }
    const GenreProfile& p = genreProfile(genre);
    const auto distance = [&p](double v) {
        if (v < p.minBpm) {
            return p.minBpm - v;
        }
        if (v > p.maxBpm) {
            return v - p.maxBpm;
        }
        return 0.0;
    };
    // The reading as detected wins ties, then double, then half.
    const double candidates[] = {bpm, bpm * 2.0, bpm * 0.5};
    double best = candidates[0];
    double bestDistance = distance(best);
    for (double c : candidates) {
        const double d = distance(c);
        if (d < bestDistance - 1e-9) {
            best = c;
            bestDistance = d;
        }
    }
    return best;
}

} // namespace smartdj
