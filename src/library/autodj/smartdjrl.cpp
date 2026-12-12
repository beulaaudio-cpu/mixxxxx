// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjrl.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace smartdj {

float TechniquePolicy::value(Technique technique, const float* context) const {
    const int a = static_cast<int>(technique);
    if (a < 0 || a >= kTechniqueCount || !context) {
        return 0.0f;
    }
    float v = m_w[a][kRlFeatures]; // bias
    for (int k = 0; k < kRlFeatures; ++k) {
        v += m_w[a][k] * context[k];
    }
    return std::clamp(v, -1.0f, 1.0f);
}

void TechniquePolicy::update(Technique technique, const float* context, float reward) {
    const int a = static_cast<int>(technique);
    if (a < 0 || a >= kTechniqueCount || !context || !std::isfinite(reward)) {
        return;
    }
    reward = std::clamp(reward, -1.0f, 1.0f);
    const float error = reward - value(technique, context);
    for (int k = 0; k < kRlFeatures; ++k) {
        m_w[a][k] = std::clamp(m_w[a][k] + m_rate * error * context[k], -3.0f, 3.0f);
    }
    m_w[a][kRlFeatures] = std::clamp(m_w[a][kRlFeatures] + m_rate * error, -3.0f, 3.0f);
    ++m_updates;
}

std::string TechniquePolicy::serialize() const {
    std::ostringstream out;
    out << "SDJRL1 " << kTechniqueCount << ' ' << kRlFeatures << ' ' << m_updates;
    for (int a = 0; a < kTechniqueCount; ++a) {
        for (int k = 0; k <= kRlFeatures; ++k) {
            out << ' ' << m_w[a][k];
        }
    }
    return out.str();
}

bool TechniquePolicy::parse(const std::string& text) {
    std::istringstream in(text);
    std::string magic;
    int techniques = 0, features = 0, updates = 0;
    if (!(in >> magic >> techniques >> features >> updates) || magic != "SDJRL1" ||
            techniques != kTechniqueCount || features != kRlFeatures || updates < 0) {
        return false;
    }
    float w[kTechniqueCount][kRlFeatures + 1];
    for (int a = 0; a < kTechniqueCount; ++a) {
        for (int k = 0; k <= kRlFeatures; ++k) {
            if (!(in >> w[a][k]) || !std::isfinite(w[a][k])) {
                return false;
            }
        }
    }
    std::copy(&w[0][0], &w[0][0] + kTechniqueCount * (kRlFeatures + 1), &m_w[0][0]);
    m_updates = updates;
    return true;
}

} // namespace smartdj
