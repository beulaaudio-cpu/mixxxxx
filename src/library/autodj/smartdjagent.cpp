// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjagent.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <vector>

#include "library/autodj/smartdjsearch.h"

namespace smartdj {

namespace {

struct Token {
    std::string raw;     // as typed (ASCII lower-cased)
    std::string folded;  // Tamil transliteration folded ("koothu" -> "kutu")
    bool used = false;
};

bool isWordByte(unsigned char c) {
    return std::isalnum(c) != 0 || c >= 0x80;
}

std::vector<Token> tokenize(std::string_view text) {
    std::vector<Token> tokens;
    std::string cur;
    const auto flush = [&]() {
        if (!cur.empty()) {
            Token t;
            t.raw = cur;
            t.folded = foldForSearch(cur);
            tokens.push_back(std::move(t));
            cur.clear();
        }
    };
    for (char c : text) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (isWordByte(u)) {
            cur.push_back(u < 0x80 ? static_cast<char>(std::tolower(u)) : c);
        } else {
            flush();
        }
    }
    flush();
    return tokens;
}

// Finds an unused token equal to any of the words (folded or Tamil script) and
// marks it used.
bool take(std::vector<Token>& tokens, std::initializer_list<const char*> words) {
    for (Token& t : tokens) {
        if (t.used) {
            continue;
        }
        for (const char* w : words) {
            if (t.folded == w || t.raw == w) {
                t.used = true;
                return true;
            }
        }
    }
    return false;
}

bool has(const std::vector<Token>& tokens, std::initializer_list<const char*> words) {
    for (const Token& t : tokens) {
        if (t.used) {
            continue;
        }
        for (const char* w : words) {
            if (t.folded == w || t.raw == w) {
                return true;
            }
        }
    }
    return false;
}

// "warm up" is two words; true if they follow each other. Marks both used.
bool takePair(std::vector<Token>& tokens, const char* first, const char* second) {
    for (size_t i = 0; i + 1 < tokens.size(); ++i) {
        if (!tokens[i].used && !tokens[i + 1].used && tokens[i].folded == first &&
                tokens[i + 1].folded == second) {
            tokens[i].used = tokens[i + 1].used = true;
            return true;
        }
    }
    return false;
}

const char* genreTamil(Genre g) {
    switch (g) {
    case Genre::Kuthu:
        return "குத்து";
    case Genre::Gaana:
        return "கானா";
    case Genre::Melody:
        return "மெலடி";
    case Genre::Retro:
        return "ரெட்ரோ";
    case Genre::Remix:
        return "ரீமிக்ஸ்";
    case Genre::Folk:
        return "நாட்டுப்புற";
    case Genre::TamilBeat:
        return "பீட்";
    case Genre::Rap:
        return "ராப்";
    case Genre::Devotional:
        return "பக்தி";
    case Genre::Unknown:
        break;
    }
    return "";
}

const char* moodTamil(Mood m) {
    switch (m) {
    case Mood::WarmUp:
        return "வார்ம்-அப்";
    case Mood::Build:
        return "பில்ட்";
    case Mood::Peak:
        return "உச்சம்";
    case Mood::CoolDown:
        return "கூல்-டவுன்";
    }
    return "";
}

Intent make(IntentType type, std::string reply) {
    Intent i;
    i.type = type;
    i.reply = std::move(reply);
    return i;
}

} // namespace

const char* moodName(Mood mood) {
    switch (mood) {
    case Mood::WarmUp:
        return "Warm-up";
    case Mood::Build:
        return "Build";
    case Mood::Peak:
        return "Peak";
    case Mood::CoolDown:
        return "Cool-down";
    }
    return "";
}

const char* stageName(Stage stage) {
    switch (stage) {
    case Stage::DanceFloor:
        return "Dance floor";
    case Stage::Wedding:
        return "Wedding";
    case Stage::Procession:
        return "Procession";
    case Stage::StageShow:
        return "Stage show";
    case Stage::Count:
        break;
    }
    return "";
}

std::string agentHelpText() {
    return "I understand English, Tanglish and Tamil. Try:\n"
           "  peak mood / cool down / warm up  (உச்சம்)\n"
           "  kuthu / gaana / melody / retro / remix  (குத்து)\n"
           "  energy up / jasthi pannu / kammi pannu\n"
           "  next song / adutha paattu\n"
           "  play vaathi coming  /  search arabic kuthu\n"
           "  quick mix / medium mix / full mix\n"
           "  wedding / procession / stage / dance floor";
}

std::string describeIntent(const Intent& i) {
    switch (i.type) {
    case IntentType::SetMood:
        return std::string("Mood: ") + moodName(i.mood) + " (" + moodTamil(i.mood) + ").";
    case IntentType::ToggleGenre:
        return std::string("Genre filter: ") + genreProfile(i.genre).name + " (" +
                genreTamil(i.genre) + ") toggled.";
    case IntentType::ClearGenres:
        return "Genre filter cleared: all genres.";
    case IntentType::EnergyUp:
        return "Energy up.";
    case IntentType::EnergyDown:
        return "Energy down.";
    case IntentType::SetStage:
        return std::string("Stage: ") + stageName(i.stage) + ".";
    case IntentType::Search:
        return "Searching your library for \"" + i.query + "\"";
    case IntentType::Suggest:
        return "Picking the best next songs for you.";
    case IntentType::MixQuick:
        return "Quick mix (about 4 bars).";
    case IntentType::MixMedium:
        return "Medium mix (about 8 bars).";
    case IntentType::MixFull:
        return "Full mix (outro into intro).";
    case IntentType::Help:
        return agentHelpText();
    case IntentType::Unknown:
        break;
    }
    return "";
}

std::vector<Intent> parseAgentCommands(std::string_view text) {
    std::vector<Intent> out;
    std::vector<Token> tok = tokenize(text);
    if (tok.empty()) {
        return out;
    }

    // ---- help
    if (has(tok, {"help", "udavi", "?"}) || text.find('?') != std::string_view::npos ||
            has(tok, {"உதவி"})) {
        out.push_back(make(IntentType::Help, agentHelpText()));
        return out;
    }

    // ---- explicit search: "play X Y", "search X", "find X", "load X", "X Y podu"
    const std::vector<const char*> searchVerbs = {"play", "search", "find", "load", "podu"};
    const auto isVerb = [&](const Token& t) {
        return std::any_of(searchVerbs.begin(), searchVerbs.end(), [&](const char* v) {
            return t.folded == v || t.raw == v;
        });
    };
    // "play bindaas" is a search; "play kuthu" (only a keyword after the verb) is a filter.
    const bool twoWordSearch = tok.size() == 2 &&
            !has(std::vector<Token>(tok.begin() + 1, tok.end()),
                    {"kutu", "gana", "melody", "melodi", "retro", "remix", "folk", "peak", "next",
                            "aduta", "cool", "energy", "mix", "quick", "full", "medium", "rap",
                            "beat", "warm", "build", "stage", "wedding"});
    if (isVerb(tok.front()) && (tok.size() >= 3 || twoWordSearch)) {
        std::string q;
        for (size_t i = 1; i < tok.size(); ++i) {
            q += (q.empty() ? "" : " ") + tok[i].raw;
        }
        Intent i = make(IntentType::Search, "Searching your library for \"" + q + "\"");
        i.query = q;
        out.push_back(i);
        return out;
    }
    const bool endsWithVerb = tok.size() >= 3 &&
            (tok.back().folded == "podu" || tok.back().folded == "poduga" ||
                    tok.back().folded == "pode" || tok.back().raw == "போடு" || tok.back().folded == "vei");
    if (endsWithVerb) {
        // "vaathi coming podu" is a search unless the words before are only
        // known keywords (then it is "next oru kuthu podu" style, handled below).
        std::vector<Token> probe(tok.begin(), tok.end() - 1);
        const bool known = has(probe, {"kutu", "gana", "melody", "melodi", "retro", "remix", "folk",
                                   "peak", "next", "aduta", "cool", "energy", "mix"});
        if (!known) {
            std::string q;
            for (size_t i = 0; i + 1 < tok.size(); ++i) {
                q += (q.empty() ? "" : " ") + tok[i].raw;
            }
            Intent i = make(IntentType::Search, "Searching your library for \"" + q + "\"");
            i.query = q;
            out.push_back(i);
            return out;
        }
    }

    // ---- stage
    if (take(tok, {"wedding", "kalyanam", "marriage", "கல்யாணம்"})) {
        Intent i = make(IntentType::SetStage, "Stage: Wedding (கல்யாணம்).");
        i.stage = Stage::Wedding;
        out.push_back(i);
    }
    if (take(tok, {"procession", "urvalam", "uravalam", "ஊர்வலம்"})) {
        Intent i = make(IntentType::SetStage, "Stage: Procession (ஊர்வலம்).");
        i.stage = Stage::Procession;
        out.push_back(i);
    }
    if (take(tok, {"stage", "show", "concert", "ஸ்டேஜ்"})) {
        Intent i = make(IntentType::SetStage, "Stage: Stage show.");
        i.stage = Stage::StageShow;
        out.push_back(i);
    }
    if (take(tok, {"floor", "club"}) || takePair(tok, "dance", "floor")) {
        Intent i = make(IntentType::SetStage, "Stage: Dance floor.");
        i.stage = Stage::DanceFloor;
        out.push_back(i);
    }

    // ---- mood
    Intent mood = make(IntentType::SetMood, "");
    bool moodFound = false;
    if (takePair(tok, "warm", "up") || take(tok, {"warmup", "warm", "opening", "arambam", "வார்ம்அப்"})) {
        mood.mood = Mood::WarmUp;
        moodFound = true;
    } else if (take(tok, {"peak", "top", "fire", "ucam", "ucham", "உச்சம்"})) {
        mood.mood = Mood::Peak;
        moodFound = true;
    } else if (takePair(tok, "cool", "down") || take(tok, {"cooldown", "cool", "relax", "calm", "mela", "மெல்ல", "கூல்"})) {
        mood.mood = Mood::CoolDown;
        moodFound = true;
    } else if (take(tok, {"build", "buildup", "climb", "பில்ட்"})) {
        mood.mood = Mood::Build;
        moodFound = true;
    }
    if (moodFound) {
        mood.reply = std::string("Mood: ") + moodName(mood.mood) + " (" + moodTamil(mood.mood) + ").";
        out.push_back(mood);
    }

    // ---- genres (several allowed: "kuthu gaana")
    struct G {
        std::initializer_list<const char*> words;
        Genre genre;
    };
    const G genres[] = {
            {{"kutu", "குத்து"}, Genre::Kuthu},
            {{"gana", "கானா"}, Genre::Gaana},
            {{"melody", "melodi", "melodies", "மெலடி"}, Genre::Melody},
            {{"retro", "old", "oldies", "palaya", "palaiya", "பழைய", "ரெட்ரோ"}, Genre::Retro},
            {{"remix", "edm", "ரீமிக்ஸ்"}, Genre::Remix},
            {{"folk", "natupura", "natupuram", "நாட்டுப்புற"}, Genre::Folk},
            {{"rap", "ராப்"}, Genre::Rap},
            {{"devotional", "bakti", "bajan", "பக்தி"}, Genre::Devotional},
            {{"beat", "beatu", "mas", "பீட்"}, Genre::TamilBeat},
    };
    for (const G& g : genres) {
        if (take(tok, g.words)) {
            Intent i = make(IntentType::ToggleGenre,
                    std::string("Genre filter: ") + genreProfile(g.genre).name + " (" +
                            genreTamil(g.genre) + ") toggled.");
            i.genre = g.genre;
            out.push_back(i);
        }
    }
    if (take(tok, {"all", "any", "clear", "reset"})) {
        out.push_back(make(IntentType::ClearGenres, "Genre filter cleared: all genres."));
    }

    // ---- mix length ("quick mix", "full mix", or just "quick")
    const bool mixWord = has(tok, {"mix", "blend", "mixing"});
    const bool singleWord = tok.size() == 1;
    if (mixWord || singleWord) {
        if (take(tok, {"quick", "short", "sikiram", "cut", "சீக்கிரம்"})) {
            out.push_back(make(IntentType::MixQuick, "Quick mix (about 4 bars)."));
        } else if (take(tok, {"medium", "normal", "madyam"})) {
            out.push_back(make(IntentType::MixMedium, "Medium mix (about 8 bars)."));
        } else if (take(tok, {"full", "long", "natural", "nilam", "முழு"})) {
            out.push_back(make(IntentType::MixFull, "Full mix (outro into intro)."));
        }
        take(tok, {"mix", "blend", "mixing"});
    }

    // ---- energy
    if (take(tok, {"jasti", "atigam", "adigam", "more", "higher", "faster", "boost", "அதிகம்", "ஜாஸ்தி"}) ||
            (has(tok, {"energy"}) && take(tok, {"up"}))) {
        out.push_back(make(IntentType::EnergyUp, "Energy up (மேலே)."));
    } else if (take(tok, {"kami", "korai", "kurai", "less", "lower", "கம்மி", "குறை"}) ||
            (has(tok, {"energy"}) && take(tok, {"down"}))) {
        out.push_back(make(IntentType::EnergyDown, "Energy down (கீழே)."));
    }

    // ---- next song
    if (take(tok, {"next", "suggest", "recommend", "aduta", "அடுத்த", "podalam"}) ||
            (out.empty() && has(tok, {"enna"}))) {
        out.push_back(make(IntentType::Suggest, "Picking the best next songs for you."));
    } else if (!out.empty() && endsWithVerb) {
        // "kuthu podu": a filter plus a request to play something
        out.push_back(make(IntentType::Suggest, "Picking the best next songs for you."));
    }

    if (out.empty()) {
        // A bare word or two that is not a keyword: treat as a song search.
        std::string q;
        for (const Token& t : tok) {
            q += (q.empty() ? "" : " ") + t.raw;
        }
        Intent i = make(IntentType::Search, "Searching your library for \"" + q + "\"");
        i.query = q;
        out.push_back(i);
    }
    return out;
}

Intent parseAgentCommand(std::string_view text) {
    std::vector<Intent> all = parseAgentCommands(text);
    if (all.empty()) {
        return make(IntentType::Unknown, agentHelpText());
    }
    return all.front();
}

} // namespace smartdj
