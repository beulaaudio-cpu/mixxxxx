// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// The DJ Agent's offline brain: understands short requests in English, Tanglish
// ("next oru kuthu podu", "energy jasthi pannu") and Tamil script, and turns
// them into the same actions as the panel buttons. It never touches decks or
// faders itself. A local LLM can be put behind the same Intent result later;
// this parser is the always-available fallback that needs no model and no
// network. Qt-free.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "library/autodj/smartdjfeatures.h"
#include "library/autodj/smartdjfloor.h"
#include "library/autodj/smartdjgenre.h"

namespace smartdj {

enum class IntentType {
    Unknown,
    SetMood,
    ToggleGenre,
    ClearGenres,
    EnergyUp,
    EnergyDown,
    SetStage,
    Search,
    Suggest,
    MixQuick,
    MixMedium,
    MixFull,
    Help,
};

struct Intent {
    IntentType type = IntentType::Unknown;
    Mood mood = Mood::Build;
    Genre genre = Genre::Unknown;
    Stage stage = Stage::DanceFloor;
    std::string query;  // for Search
    std::string reply;  // what the agent says back (English with a little Tamil)
};

// Everything found in one request, in the order it should be applied (several
// things can be asked at once: "peak mood, kuthu, energy up"). Empty only for an
// empty request.
std::vector<Intent> parseAgentCommands(std::string_view text);

// The first thing found, or Unknown with the help text.
Intent parseAgentCommand(std::string_view text);

const char* moodName(Mood mood);
const char* stageName(Stage stage);

// The help text shown for Help and Unknown requests.
std::string agentHelpText();

// The reply for an intent (used for results from the neural model).
std::string describeIntent(const Intent& intent);

} // namespace smartdj
