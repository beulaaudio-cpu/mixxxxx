// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjneuralintent.h"

#include <algorithm>

namespace smartdj {

namespace {

// Label order shared with train_intent.py.
enum Label {
    kMood = 0, kGenre, kClearGenres, kEnergyUp, kEnergyDown, kStage, kSearch, kSuggest,
    kMixQuick, kMixMedium, kMixFull, kHelp,
    kMoodBase = 12,      // warmup, build, peak, cooldown
    kGenreBase = 16,     // kuthu, tamilbeat, gaana, folk, melody, retro, remix, rap, devotional
    kStageBase = 25,     // dancefloor, wedding, procession, stageshow
};

constexpr Mood kMoods[] = {Mood::WarmUp, Mood::Build, Mood::Peak, Mood::CoolDown};
constexpr Genre kGenres[] = {Genre::Kuthu, Genre::TamilBeat, Genre::Gaana, Genre::Folk, Genre::Melody,
        Genre::Retro, Genre::Remix, Genre::Rap, Genre::Devotional};
constexpr Stage kStages[] = {Stage::DanceFloor, Stage::Wedding, Stage::Procession, Stage::StageShow};

// Decodes one UTF-8 code point; returns its length (1 on invalid input).
int decode(std::string_view s, size_t i, unsigned* cp) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    const int len = (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    if (len == 1 || i + len > s.size()) {
        *cp = 0xFFFD;
        return 1;
    }
    unsigned v = c & (0xFF >> (len + 1));
    for (int k = 1; k < len; ++k) {
        v = (v << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    }
    *cp = v;
    return len;
}

} // namespace

std::vector<float> encodeIntentText(std::string_view utf8, int* steps) {
    std::vector<unsigned> cps;
    for (size_t i = 0; i < utf8.size() && static_cast<int>(cps.size()) < kIntentMaxLen;) {
        unsigned cp;
        i += decode(utf8, i, &cp);
        cps.push_back(cp);
    }
    const int n = static_cast<int>(cps.size());
    if (steps) {
        *steps = n;
    }
    // Always kIntentMaxLen rows: the network was trained on text padded with empty columns.
    std::vector<float> x(static_cast<size_t>(kIntentMaxLen) * kIntentVocab, 0.0f);
    for (int t = 0; t < n; ++t) {
        const unsigned c = cps[t];
        int channel;
        if (c >= 32 && c <= 126) {
            channel = static_cast<int>(c) - 32;
        } else if (c >= 0x0B80 && c <= 0x0BFF) {
            channel = 95 + (static_cast<int>(c) - 0x0B80); // each Tamil letter has its own channel
        } else {
            channel = 95 + 128; // anything else
        }
        x[static_cast<size_t>(t) * kIntentVocab + channel] = 1.0f;
    }
    return x;
}

bool modelFitsIntent(const nn::Model& model) {
    return model.valid() && model.inputChannels() == kIntentVocab &&
            model.outputChannels() == kIntentOutputs;
}

std::vector<Intent> neuralIntents(const nn::Model& model, std::string_view text) {
    std::vector<Intent> out;
    if (!modelFitsIntent(model)) {
        return out;
    }
    int steps = 0;
    const std::vector<float> x = encodeIntentText(text, &steps);
    if (steps == 0) {
        return out;
    }
    const std::vector<float> y = model.forward(x.data(), kIntentMaxLen);
    if (y.empty()) {
        return out;
    }
    // The strongest evidence anywhere in the text decides each label.
    std::vector<float> p(kIntentOutputs, 0.0f);
    for (int t = 0; t < kIntentMaxLen; ++t) {
        for (int k = 0; k < kIntentOutputs; ++k) {
            p[k] = std::max(p[k], y[static_cast<size_t>(t) * kIntentOutputs + k]);
        }
    }
    const auto on = [&](int k) { return p[k] > 0.5f; };
    // A specific mood / genre / stage that is clearly present counts even when
    // the general label is shy.
    const auto anyOf = [&](int base, int count) {
        for (int k = base; k < base + count; ++k) {
            if (p[k] > 0.5f) {
                return true;
            }
        }
        return false;
    };
    const bool wantMood = on(kMood) || anyOf(kMoodBase, 4);
    const bool wantGenre = on(kGenre) || anyOf(kGenreBase, 9);
    const bool wantStage = on(kStage) || anyOf(kStageBase, 4);
    const auto best = [&](int base, int count) {
        int b = base;
        for (int k = base; k < base + count; ++k) {
            if (p[k] > p[b]) {
                b = k;
            }
        }
        return b - base;
    };

    // A search that fires together with other things is usually a false alarm
    // ("next oru kuthu podu"): keep it only when it is the only thing found.
    const bool others = wantMood || wantGenre || wantStage || on(kEnergyUp) || on(kEnergyDown) ||
            on(kSuggest) || on(kMixQuick) || on(kMixMedium) || on(kMixFull) || on(kClearGenres);

    const auto add = [&](IntentType type) -> Intent& {
        Intent i;
        i.type = type;
        out.push_back(i);
        return out.back();
    };
    if (on(kHelp)) {
        add(IntentType::Help);
    } else {
        if (wantStage) {
            add(IntentType::SetStage).stage = kStages[best(kStageBase, 4)];
        }
        if (wantMood) {
            add(IntentType::SetMood).mood = kMoods[best(kMoodBase, 4)];
        }
        if (wantGenre) {
            bool any = false;
            for (int g = 0; g < 9; ++g) {
                if (p[kGenreBase + g] > 0.5f) {
                    add(IntentType::ToggleGenre).genre = kGenres[g];
                    any = true;
                }
            }
            if (!any) {
                add(IntentType::ToggleGenre).genre = kGenres[best(kGenreBase, 9)];
            }
        }
        if (on(kClearGenres)) {
            add(IntentType::ClearGenres);
        }
        if (on(kMixQuick)) {
            add(IntentType::MixQuick);
        } else if (on(kMixMedium)) {
            add(IntentType::MixMedium);
        } else if (on(kMixFull)) {
            add(IntentType::MixFull);
        }
        if (on(kEnergyUp)) {
            add(IntentType::EnergyUp);
        } else if (on(kEnergyDown)) {
            add(IntentType::EnergyDown);
        }
        if (on(kSuggest)) {
            add(IntentType::Suggest);
        }
        if (on(kSearch) && !others) {
            add(IntentType::Search).query = std::string(text);
        }
    }
    for (Intent& i : out) {
        i.reply = describeIntent(i);
    }
    return out;
}

} // namespace smartdj
