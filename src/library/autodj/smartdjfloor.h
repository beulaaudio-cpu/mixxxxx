// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Floor model: what energy the dance floor should be at, set by the DJ with
// the mood, energy and genre buttons. The software cannot see the floor, so
// these buttons are how the DJ tells it. Qt-free.
#pragma once

#include <set>

#include "library/autodj/smartdjgenre.h"

namespace smartdj {

enum class Mood {
    WarmUp,
    Build,
    Peak,
    CoolDown,
};

class FloorModel {
  public:
    static constexpr double kNudgeStep = 0.15;
    static constexpr double kTimeConstantSeconds = 60.0;

    // Goal energy for a mood, before the energy nudge.
    static double moodEnergy(Mood mood);

    Mood mood() const {
        return m_mood;
    }
    void setMood(Mood mood) {
        m_mood = mood;
        m_nudge = 0.0;
    }

    // Energy up/down buttons. The offset is limited to +-kNudgeStep, so three
    // states: lower, neutral, higher. Changing the mood resets it.
    void energyUp();
    void energyDown();
    double nudge() const {
        return m_nudge;
    }

    // Goal energy (mood + nudge), clamped to 0..1.
    double goalEnergy() const;
    // The live value that eases toward the goal.
    double currentEnergy() const {
        return m_current;
    }
    // Advance the live value by dtSeconds (>= 0).
    void update(double dtSeconds);
    // Jump straight to the goal (e.g. at start-up).
    void snapToGoal() {
        m_current = goalEnergy();
    }

    // Genre filter. An empty set means every genre is allowed.
    void toggleGenre(Genre genre);
    void clearGenres() {
        m_genres.clear();
    }
    bool genreAllowed(Genre genre) const;
    const std::set<Genre>& allowedGenres() const {
        return m_genres;
    }

  private:
    Mood m_mood = Mood::Build;
    double m_nudge = 0.0;
    double m_current = 0.6;
    std::set<Genre> m_genres;
};

} // namespace smartdj
