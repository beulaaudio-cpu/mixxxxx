// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjfloor.h"

#include <algorithm>
#include <cmath>

namespace smartdj {

double FloorModel::moodEnergy(Mood mood) {
    switch (mood) {
    case Mood::WarmUp:
        return 0.35;
    case Mood::Build:
        return 0.6;
    case Mood::Peak:
        return 0.9;
    case Mood::CoolDown:
        return 0.3;
    }
    return 0.6;
}

void FloorModel::energyUp() {
    m_nudge = std::min(m_nudge + kNudgeStep, kNudgeStep);
}

void FloorModel::energyDown() {
    m_nudge = std::max(m_nudge - kNudgeStep, -kNudgeStep);
}

double FloorModel::goalEnergy() const {
    return std::clamp(moodEnergy(m_mood) + m_nudge, 0.0, 1.0);
}

void FloorModel::update(double dtSeconds) {
    if (!(dtSeconds > 0.0) || !std::isfinite(dtSeconds)) {
        return;
    }
    const double alpha = 1.0 - std::exp(-dtSeconds / kTimeConstantSeconds);
    m_current += (goalEnergy() - m_current) * alpha;
}

void FloorModel::toggleGenre(Genre genre) {
    if (genre == Genre::Unknown) {
        return;
    }
    if (!m_genres.erase(genre)) {
        m_genres.insert(genre);
    }
}

bool FloorModel::genreAllowed(Genre genre) const {
    return m_genres.empty() || m_genres.count(genre) > 0;
}

} // namespace smartdj
