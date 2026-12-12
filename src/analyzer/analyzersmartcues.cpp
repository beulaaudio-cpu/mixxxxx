// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "analyzer/analyzersmartcues.h"

#include <QDir>
#include <QFile>
#include <QString>

#include "analyzer/analyzertrack.h"
#include "audio/types.h"
#include "library/autodj/smartdjtransition.h"
#include "track/beats.h"
#include "track/cue.h"
#include "track/track.h"
#include "util/color/rgbcolor.h"
#include "util/logger.h"

namespace {

const mixxx::Logger kLogger("AnalyzerSmartCues");

} // namespace

const QString AnalyzerSmartCues::kConfigGroup = QStringLiteral("[SmartDJ]");
const QString AnalyzerSmartCues::kEnabledKey = QStringLiteral("smart_cues_enabled");
const QString AnalyzerSmartCues::kAiCuesKey = QStringLiteral("ai_cues");
const QString AnalyzerSmartCues::kDumpFeaturesKey = QStringLiteral("dump_features");

// static
bool AnalyzerSmartCues::isEnabled(const UserSettingsPointer& pConfig) {
    return pConfig->getValue(ConfigKey(kConfigGroup, kEnabledKey), true);
}

// static
bool AnalyzerSmartCues::isAiCuesEnabled(const UserSettingsPointer& pConfig) {
    return pConfig->getValue(ConfigKey(kConfigGroup, kAiCuesKey), false);
}

// static
bool AnalyzerSmartCues::isDumpFeaturesEnabled(const UserSettingsPointer& pConfig) {
    return pConfig->getValue(ConfigKey(kConfigGroup, kDumpFeaturesKey), true);
}

// static
QString AnalyzerSmartCues::modelPath(const UserSettingsPointer& pConfig) {
    return QDir(pConfig->getSettingsPath()).filePath(QStringLiteral("smartdj/mixnet.sdjm"));
}

// static
QString AnalyzerSmartCues::featureFilePath(const UserSettingsPointer& pConfig, TrackId trackId) {
    if (!trackId.isValid()) {
        return QString();
    }
    return QDir(pConfig->getSettingsPath())
            .filePath(QStringLiteral("smartdj/features/track_") + trackId.toString() +
                    QStringLiteral(".sdjf"));
}

// static
QString AnalyzerSmartCues::writeFeatureFile(const UserSettingsPointer& pConfig,
        TrackId trackId,
        const smartdj::FeatureFile& file) {
    const QString path = featureFilePath(pConfig, trackId);
    if (path.isEmpty() || !file.features.valid) {
        return QString();
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return QString();
    }
    const std::vector<std::uint8_t> bytes = smartdj::serializeFeatureFile(file);
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return QString();
    }
    const qint64 written = out.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<qint64>(bytes.size()));
    out.close();
    return written == static_cast<qint64>(bytes.size()) ? path : QString();
}

// static
ConfigKey AnalyzerSmartCues::energyConfigKey(TrackId trackId) {
    return ConfigKey(kConfigGroup, QStringLiteral("energy_") + trackId.toString());
}

// static
double AnalyzerSmartCues::storedEnergy(const UserSettingsPointer& pConfig, TrackId trackId) {
    if (!trackId.isValid()) {
        return -1.0;
    }
    const ConfigKey key = energyConfigKey(trackId);
    if (!pConfig->exists(key)) {
        return -1.0;
    }
    return pConfig->getValue(key, -1.0);
}

AnalyzerSmartCues::AnalyzerSmartCues(UserSettingsPointer pConfig)
        : m_pConfig(std::move(pConfig)),
          m_channelCount(0),
          m_sampleRate(0.0) {
}

bool AnalyzerSmartCues::initialize(const AnalyzerTrack& track,
        mixxx::audio::SampleRate sampleRate,
        mixxx::audio::ChannelCount channelCount,
        SINT frameLength) {
    Q_UNUSED(frameLength);

    if (!isEnabled(m_pConfig)) {
        return false;
    }
    // Already analyzed: do not decode the track again just for this. If the
    // features are being collected for training, they must exist as well.
    const TrackId trackId = track.getTrack()->getId();
    if (storedEnergy(m_pConfig, trackId) >= 0.0) {
        const QString featurePath = featureFilePath(m_pConfig, trackId);
        if (!isDumpFeaturesEnabled(m_pConfig) || featurePath.isEmpty() ||
                QFile::exists(featurePath)) {
            return false;
        }
    }
    if (!sampleRate.isValid() || !channelCount.isValid()) {
        return false;
    }

    m_sampleRate = sampleRate.value();
    m_channelCount = channelCount;
    m_pCollector = std::make_unique<smartdj::LoudnessCollector>(
            static_cast<int>(m_sampleRate), static_cast<int>(channelCount));
    m_pHopCollector = std::make_unique<smartdj::HopFeatureCollector>(
            static_cast<int>(m_sampleRate), static_cast<int>(channelCount));
    return true;
}

bool AnalyzerSmartCues::processSamples(const CSAMPLE* pIn, SINT count) {
    if (!m_pCollector || !m_pHopCollector) {
        return false;
    }
    // Real-time safe: only accumulates sums, never touches the audio thread.
    const auto frames = static_cast<std::size_t>(count / m_channelCount);
    m_pCollector->process(pIn, frames);
    m_pHopCollector->process(pIn, frames);
    return true;
}

void AnalyzerSmartCues::cleanup() {
    m_pCollector.reset();
    m_pHopCollector.reset();
}

void AnalyzerSmartCues::storeResults(TrackPointer pTrack) {
    if (!m_pCollector || !m_pHopCollector) {
        return;
    }
    m_pCollector->finish();
    m_pHopCollector->finish();

    // The beat grid is stored by the Beats analyzer, which runs before us.
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    if (!pBeats) {
        kLogger.debug() << "No beat grid, skipping smart cues for" << pTrack->getLocation();
        return;
    }
    const double bpm = pTrack->getBpm();

    smartdj::CueGeneratorInput input;
    input.hopLoudness = m_pCollector->hops();
    input.hopSeconds = m_pCollector->hopSeconds();
    input.firstBeatSeconds = pBeats->firstBeat().value() / m_sampleRate;
    input.bpm = bpm;

    const smartdj::CueAnalysis analysis = smartdj::generateCues(input);

    // Energy is useful even when cues cannot be found (flat/short tracks).
    if (pTrack->getId().isValid()) {
        m_pConfig->setValue(energyConfigKey(pTrack->getId()), analysis.energy);
    }

    // The listener: per-bar features for the model and for training. Bars start on
    // the real downbeat (the hardest kick), not just on the first detected beat.
    const int downbeat = smartdj::estimateDownbeatOffset(m_pHopCollector->hops(),
            m_pHopCollector->hopSeconds(), input.firstBeatSeconds, bpm);
    const smartdj::BarFeatures bars = smartdj::computeBarFeatures(
            m_pHopCollector->hops(),
            m_pHopCollector->hopSeconds(),
            input.firstBeatSeconds + downbeat * 60.0 / std::max(1.0, bpm),
            bpm);

    if (bars.valid && isDumpFeaturesEnabled(m_pConfig) && pTrack->getId().isValid()) {
        smartdj::FeatureFile file;
        file.features = bars;
        // The rule generator's cues are the weak labels the first model learns from.
        file.teacherBar = smartdj::teacherBarsFromCues(analysis, bars);
        if (writeFeatureFile(m_pConfig, pTrack->getId(), file).isEmpty()) {
            kLogger.warning() << "Could not save features for" << pTrack->getLocation();
        }
    }

    // Prefer the trained model's cues when the DJ switched that on and a valid
    // model file exists; anything wrong with it falls back to the rules.
    // The cues follow the waveform (beat-only sections to loop, quiet parts, the
    // best place to leave), not a fixed intro/drop/outro structure.
    smartdj::CueAnalysis chosen = bars.valid ? smartdj::waveformCues(analysis, bars) : analysis;
    if (bars.valid && isAiCuesEnabled(m_pConfig)) {
        QFile modelFile(modelPath(m_pConfig));
        if (modelFile.exists() && modelFile.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = modelFile.readAll();
            std::string error;
            const auto model = smartdj::nn::Model::parse(
                    reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                    static_cast<std::size_t>(bytes.size()),
                    &error);
            if (!model) {
                kLogger.warning() << "Ignoring model file:" << QString::fromStdString(error);
            } else {
                smartdj::Conditioning neutral; // the DJ's mood is applied at mix time
                neutral.genre = smartdj::genreFromTag(pTrack->getGenre().toStdString());
                double endSeconds = 0.0;
                for (const smartdj::CueSuggestion& c : analysis.cues) {
                    if (c.hotcueNumber == smartdj::kCueEnd) {
                        endSeconds = c.positionSeconds;
                    }
                }
                if (endSeconds <= 0.0) {
                    endSeconds = m_pHopCollector->hops().size() * m_pHopCollector->hopSeconds();
                }
                const smartdj::CueAnalysis ai = smartdj::aiCues(
                        *model, bars, neutral, endSeconds, analysis.energy);
                if (ai.valid) {
                    chosen = ai;
                } else {
                    kLogger.debug() << "Model made no cues:" << QString::fromStdString(ai.note);
                }
            }
        }
    }

    if (!chosen.valid) {
        kLogger.debug() << "No smart cues for" << pTrack->getLocation() << ":"
                        << QString::fromStdString(chosen.note);
        return;
    }
    const int added = applyToTrack(pTrack.get(), chosen, m_sampleRate);
    kLogger.debug() << "Smart cues added" << added << "to" << pTrack->getLocation();
}

// static
int AnalyzerSmartCues::applyToTrack(Track* pTrack,
        const smartdj::CueAnalysis& analysis,
        double sampleRate) {
    int added = 0;
    for (const smartdj::CueSuggestion& cue : analysis.cues) {
        // Hotcue numbers are 1..7, Mixxx hotcue indices start at 0.
        const int index = cue.hotcueNumber - 1 + mixxx::kFirstHotCueIndex;
        // Never touch a slot the user (or an earlier run) already uses.
        if (pTrack->findHotcueByIndex(index)) {
            continue;
        }
        const auto position = mixxx::audio::FramePos(cue.positionSeconds * sampleRate);
        CuePointer pCue = pTrack->createAndAddCue(
                mixxx::CueType::HotCue,
                index,
                position,
                mixxx::audio::kInvalidFramePos,
                mixxx::RgbColor(cue.rgb));
        if (pCue) {
            pCue->setLabel(QString::fromStdString(cue.label));
            ++added;
        }
    }

    // Only fill what is still unset; a cue the user placed stays as it is.
    if (analysis.introEndSeconds) {
        CuePointer pIntro = pTrack->findCueByType(mixxx::CueType::Intro);
        if (pIntro && !pIntro->getEndPosition().isValid()) {
            pIntro->setEndPosition(mixxx::audio::FramePos(*analysis.introEndSeconds * sampleRate));
        }
    }
    if (analysis.outroStartSeconds) {
        CuePointer pOutro = pTrack->findCueByType(mixxx::CueType::Outro);
        if (pOutro && !pOutro->getPosition().isValid()) {
            pOutro->setStartPosition(
                    mixxx::audio::FramePos(*analysis.outroStartSeconds * sampleRate));
        }
    }
    return added;
}
