// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Smart cues analyzer: collects loudness while the track is decoded, then (after
// the beat grid exists) creates the seven DJ hotcues in EMPTY slots only, sets
// the intro end / outro start on the existing Intro/Outro cues if they are
// still unset, and stores a rough energy value for the recommender.
// Must be registered AFTER the Beats and Silence analyzers.
#pragma once

#include <memory>

#include "analyzer/analyzer.h"
#include "library/autodj/smartdjaicues.h"
#include "library/autodj/smartdjcues.h"
#include "library/autodj/smartdjfeatures.h"
#include "preferences/usersettings.h"
#include "track/trackid.h"

class AnalyzerTrack;
class Track;

class AnalyzerSmartCues : public Analyzer {
  public:
    // Settings group and keys (stored in mixxx.cfg).
    static const QString kConfigGroup;      // "[SmartDJ]"
    static const QString kEnabledKey;       // "smart_cues_enabled"
    // Use the trained model for the cues when a model file exists (off by
    // default until the model beats the rule generator on cues the DJ judged).
    static const QString kAiCuesKey;        // "ai_cues"
    // Save the per-bar features of every analyzed song for the training tool.
    static const QString kDumpFeaturesKey;  // "dump_features" (default on)

    static bool isAiCuesEnabled(const UserSettingsPointer& pConfig);
    static bool isDumpFeaturesEnabled(const UserSettingsPointer& pConfig);
    // <settings folder>/smartdj/mixnet.sdjm
    static QString modelPath(const UserSettingsPointer& pConfig);
    // <settings folder>/smartdj/features/track_<id>.sdjf
    static QString featureFilePath(const UserSettingsPointer& pConfig, TrackId trackId);
    // Writes the file (creating folders). Returns the path, or an empty string
    // on failure.
    static QString writeFeatureFile(const UserSettingsPointer& pConfig,
            TrackId trackId,
            const smartdj::FeatureFile& file);

    static bool isEnabled(const UserSettingsPointer& pConfig);
    // Key under which the 0..1 energy of a track is stored.
    static ConfigKey energyConfigKey(TrackId trackId);
    // Stored energy, or a negative value if the track has not been analyzed.
    static double storedEnergy(const UserSettingsPointer& pConfig, TrackId trackId);

    explicit AnalyzerSmartCues(UserSettingsPointer pConfig);
    ~AnalyzerSmartCues() override = default;

    bool initialize(const AnalyzerTrack& track,
            mixxx::audio::SampleRate sampleRate,
            mixxx::audio::ChannelCount channelCount,
            SINT frameLength) override;
    bool processSamples(const CSAMPLE* pIn, SINT count) override;
    void storeResults(TrackPointer pTrack) override;
    void cleanup() override;

    // Applies an analysis to a track: creates hotcues only in empty slots,
    // fills unset intro end / outro start. Returns the number of cues added.
    // Safe to call repeatedly (idempotent).
    static int applyToTrack(Track* pTrack,
            const smartdj::CueAnalysis& analysis,
            double sampleRate);

  private:
    UserSettingsPointer m_pConfig;
    mixxx::audio::ChannelCount m_channelCount;
    double m_sampleRate;
    std::unique_ptr<smartdj::LoudnessCollector> m_pCollector;
    std::unique_ptr<smartdj::HopFeatureCollector> m_pHopCollector;
};
