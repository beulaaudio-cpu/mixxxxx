// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// The DJ Agent neural text model: a small character-level network (trained by
// tools/smartdj/train_intent.py) that reads a request in English, Tanglish or
// Tamil script and says what was asked. It tolerates typos. Qt-free.
#pragma once

#include <string_view>
#include <vector>

#include "library/autodj/smartdjagent.h"
#include "library/autodj/smartdjnn.h"

namespace smartdj {

constexpr int kIntentMaxLen = 64;
constexpr int kIntentVocab = 224;  // printable ASCII (95), Tamil block (128), other (1)
constexpr int kIntentOutputs = 29; // 12 intents, 4 moods, 9 genres, 4 stages

// One-hot characters, steps x kIntentVocab (steps = number of characters, at
// most kIntentMaxLen). Works on UTF-8 code points.
std::vector<float> encodeIntentText(std::string_view utf8, int* steps);

bool modelFitsIntent(const nn::Model& model);

// Everything the network found in the request, as the same Intent results the
// rule-based parser makes. Empty if the model does not fit or finds nothing.
std::vector<Intent> neuralIntents(const nn::Model& model, std::string_view text);

} // namespace smartdj
