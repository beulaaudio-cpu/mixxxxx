// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Reinforcement learning for the transition choice: a contextual bandit. The
// "state" is what the planner sees (kRlFeatures numbers about the two songs),
// the "action" is the technique, the "reward" is the DJ's thumbs up (+1) or
// thumbs down (-1), or a penalty when the DJ cancels a mix. Each technique has
// a linear value function Q(state) that is moved toward the rewards it earned,
// so the choice improves with every rated mix. Qt-free.
#pragma once

#include <string>

#include "library/autodj/smartdjtransition.h"

namespace smartdj {

class TechniquePolicy {
  public:
    // Learned value of using `technique` in this situation, about -1..1.
    float value(Technique technique, const float* context) const;
    // One learning step: move the value toward the reward that was received.
    void update(Technique technique, const float* context, float reward);

    int updates() const {
        return m_updates;
    }
    // Text form for the settings file; parse() returns false on anything wrong.
    std::string serialize() const;
    bool parse(const std::string& text);

  private:
    float m_w[kTechniqueCount][kRlFeatures + 1] = {};
    int m_updates = 0;
    float m_rate = 0.15f;
};

} // namespace smartdj
