// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjinfo.h"

namespace smartdj {

std::string_view productName() {
    return "DJSharky";
}

std::string_view productTagline() {
    return "AI Automated DJ Software";
}

std::string_view developerName() {
    return "Sanjay C";
}

std::string_view basedOnNotice() {
    return "Based on Mixxx (GPL v2 or later)";
}

std::string_view basedOnUrl() {
    return "https://github.com/mixxxdj/mixxx";
}

} // namespace smartdj
