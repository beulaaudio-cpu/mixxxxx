// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjtracksource.h"

#include <algorithm>
#include <cctype>

namespace smartdj {

namespace {

constexpr int kEngineChannels = 2;
constexpr int kFallbackSampleRate = 44100;

bool equalsIgnoreCase(const std::string& a, const char* b) {
    const std::string other = b;
    if (a.size() != other.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
                std::tolower(static_cast<unsigned char>(other[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace

std::optional<MusicalKey> keyFromChromaticKeyId(int keyId) {
    if (keyId < 1 || keyId > 24) {
        return std::nullopt;
    }
    return MusicalKey{(keyId - 1) % 12, keyId >= 13};
}

LibraryTrack makeLibraryTrack(const RawTrackRow& row,
        const std::vector<RawCue>& cues,
        double storedEnergy,
        const std::string& sourceName) {
    LibraryTrack t;
    t.source = sourceName;
    t.playCount = std::max(0, row.timesPlayed);
    t.lastPlayedAt = row.lastPlayedAt;
    t.location = row.location;

    t.profile.id = row.id;
    t.profile.artist = row.artist;
    t.profile.title = row.title;
    t.profile.genre = genreFromTag(row.genre);
    t.profile.bpm = row.bpm > 0.0 ? row.bpm : 0.0;
    t.profile.durationSeconds = row.durationSeconds > 0.0 ? row.durationSeconds : 0.0;
    t.profile.energy = storedEnergy >= 0.0 ? std::min(1.0, storedEnergy) : -1.0;
    // The numeric key id is exact; the text depends on the DJ's key notation.
    t.profile.key = keyFromChromaticKeyId(row.keyId);
    if (!t.profile.key) {
        t.profile.key = parseKey(row.keyText);
    }

    const double sampleRate = row.sampleRate > 0 ? row.sampleRate : kFallbackSampleRate;
    const auto toSeconds = [&](double samples) {
        return samples / kEngineChannels / sampleRate;
    };

    for (const RawCue& cue : cues) {
        switch (cue.type) {
        case kRawCueIntro:
            // Start + length = intro end. A zero length means the end is not set.
            if (cue.positionSamples >= 0.0 && cue.lengthSamples > 0.0) {
                t.introEndSeconds = toSeconds(cue.positionSamples + cue.lengthSamples);
            }
            break;
        case kRawCueOutro:
            if (cue.positionSamples >= 0.0) {
                t.outroStartSeconds = toSeconds(cue.positionSamples);
            }
            break;
        case kRawCueHotCue:
            if (cue.hotcue >= 0 && cue.positionSamples >= 0.0) {
                t.hotcueSeconds[cue.hotcue + 1] = toSeconds(cue.positionSamples);
                if (cue.hotcue == 1 || equalsIgnoreCase(cue.label, "drop")) { // pad 2 = where the song comes in
                    t.dropSeconds = toSeconds(cue.positionSamples);
                }
            }
            break;
        default:
            break;
        }
    }
    if (!t.dropSeconds) {
        t.dropSeconds = t.introEndSeconds;
    }
    return t;
}

} // namespace smartdj
