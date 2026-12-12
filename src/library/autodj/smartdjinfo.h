// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Project identity strings shared by the About dialog and tests.
// Qt-free on purpose so it can be unit tested alone.
#pragma once

#include <string_view>

namespace smartdj {

std::string_view productName();     // "DJSharky"
std::string_view productTagline();  // "AI Automated DJ Software"
std::string_view developerName();   // "Sanjay C"
std::string_view basedOnNotice();   // "Based on Mixxx (GPL v2 or later)"
std::string_view basedOnUrl();      // upstream project URL

} // namespace smartdj
