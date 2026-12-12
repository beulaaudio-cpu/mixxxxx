// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// The SmartDJ controller: reads what is playing, owns the floor model (mood,
// energy, genre, stage), asks the recommender for the next songs and the
// planner for the blend, runs the DJ Agent's commands, and loads songs to a
// free deck. The panel (dlgsmartdj.h) is only a view on this.
#pragma once

#include <QList>
#include <QPair>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QElapsedTimer>
#include <QTimer>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "library/autodj/smartdjagent.h"
#include "library/autodj/smartdjfeatures.h"
#include "library/autodj/smartdjfloor.h"
#include "library/autodj/smartdjnn.h"
#include "library/autodj/smartdjplanner.h"
#include "library/autodj/smartdjrecommender.h"
#include "library/autodj/smartdjrl.h"
#include "library/autodj/smartdjteach.h"
#include "library/autodj/smartdjtracksource.h"
#include "library/autodj/smartdjtransition.h"
#include "preferences/usersettings.h"

namespace mixxx {
class CoreServices;
}

struct NowPlaying {
    bool valid = false;
    int trackId = -1;
    QString group;       // "[Channel1]"
    QString title;
    QString artist;
    double bpm = 0.0;    // library BPM
    double rate = 1.0;   // deck rate ratio
    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    bool playing = false;
};

struct LibraryHit {
    int trackId = -1;
    QString title;
    QString artist;
    double score = 0.0;
};

class SmartDjController : public QObject {
    Q_OBJECT
  public:
    explicit SmartDjController(std::shared_ptr<mixxx::CoreServices> pCoreServices,
            QObject* pParent = nullptr);

    smartdj::FloorModel& floor() {
        return m_floor;
    }
    const smartdj::FloorModel& floor() const {
        return m_floor;
    }
    smartdj::Stage stage() const {
        return m_stage;
    }
    void setStage(smartdj::Stage stage);

    // ---- the playlist: the AI only plays and mixes songs of ONE playlist the DJ chose.
    // Without a playlist it does nothing.
    QList<QPair<int, QString>> playlists() const;
    // ---- stems (songs separated into vocals / drums / bass / melody)
    bool deckHasStems(int deck) const;
    bool stemMuted(int deck, int stem) const;           // stem: 1 Drums, 2 Bass, 3 Melody, 4 Vocals
    void setStemMuted(int deck, int stem, bool muted);

    // ---- Teach mode and learning
    // Teach mode records the transitions the DJ does by hand so the AI can copy that style.
    // The energy arc: after every mix the AI moves the mood along a set that builds up,
    // peaks and cools down (warm-up, build, build, peak, peak, peak, cool-down, repeat).
    void setEnergyArc(bool on);
    bool energyArc() const {
        return m_arc;
    }
    void setTeachMode(bool on);
    bool teachMode() const {
        return m_teach;
    }
    int taughtCount() const {
        return static_cast<int>(m_taught.size());
    }
    // Reinforcement learning: the DJ rates the last AI mix (+1 / -1).
    void rateLastMix(bool good);
    QString lastMixText() const;
    int policyUpdates() const {
        return m_policy.updates();
    }
    int playlistId() const {
        return m_playlistId;
    }
    void setPlaylist(int playlistId);
    bool inPool(int trackId) const {
        return m_poolIds.count(trackId) > 0;
    }
    smartdj::MixLength mixLength() const {
        return m_mixLength;
    }
    void setMixLength(smartdj::MixLength length);

    // ---- library
    void reloadLibrary();
    int libraryCount() const {
        return static_cast<int>(m_library.size());
    }
    const smartdj::LibraryTrack* trackById(int id) const;
    QList<LibraryHit> searchLibrary(const QString& query, int maxResults = 12) const;
    // "title - artist" with the genre/BPM/key shown on the second line.
    QString detailsText(const smartdj::LibraryTrack& track) const;

    // ---- what is playing and what should come next
    NowPlaying nowPlaying() const;
    std::vector<smartdj::Suggestion> suggestions() const;
    // One line about how the blend into the best suggestion would go.
    QString planText() const;
    // Whether the cues come from rules or from the AI model.
    QString aiStatusText() const;

    // ---- decks
    // Loads a library song into a deck that is not playing. Returns the deck
    // group it went to, or an empty string.
    QString loadToFreeDeck(int trackId, bool play = false);

    // ---- the AI engine: takes over the decks (sync, volume faders, EQ, filter,
    // start points from the cues) and blends song into song.
    void setAutoPlay(bool on);
    bool autoPlay() const {
        return m_autoPlay;
    }
    // Quick / Medium / Full blend from the song playing right now, at any
    // moment, into the best next song (loaded for you).
    void requestMix(smartdj::MixLength length);
    // The DJ asks for a song (search result, drag and drop, agent): the AI switches
    // itself on and blends it in as the next song.
    void requestSong(int trackId, smartdj::MixLength length = smartdj::MixLength::Medium);
    // Queues every song without a BPM for analysis (runs in the background).
    int analyzeWholeLibrary();
    // "neural model" or "keyword rules": what the DJ Agent understands requests with.
    QString agentBackendName() const;
    QString engineStatus() const {
        return m_status;
    }

    // ---- the DJ Agent
    // Runs every command found in the request (the same actions as the panel
    // buttons) and returns what the agent says back, one line each. The
    // requested view is returned through `showTab`: "next", "search" or "".
    QStringList handleAgentText(const QString& text, QString* showTab, QString* searchQuery);

  signals:
    void engineChanged();      // status text or auto-play state changed
    void stateChanged();       // mood, energy, genre, stage, mix length or library changed
    void nowPlayingChanged();  // another song is now playing

  private slots:
    void teachTick();
    void poll();
    void engineTick();

  private:
    int freeDeckIndex() const;
    struct Pending {
        bool want = false;
        smartdj::MixLength length = smartdj::MixLength::Medium;
        int toTrackId = -1;
        int loadId = -1;   // the file actually loaded (the stem copy of the song when there is one)
        QString toGroup;
        int ticks = 0;
    };
    struct Blend {
        bool active = false;
        bool incomingStarted = false;
        QString from;
        QString to;
        double startPlayback = 0.0;   // on the outgoing deck, playback seconds
        double length = 0.0;
        double fromDurationPlayback = 0.0;
        bool sync = false;
        // scripted (waveform-planned) transition
        bool scripted = false;
        smartdj::TransitionPlan plan;
        size_t nextEvent = 0;
        QElapsedTimer clock;
        double quantizeA = 0.0;
        double quantizeB = 0.0;
    };
    struct Ramp {
        QString group;
        double start = 0.0;
        int tick = 0;
    };
    void setStatus(const QString& text);
    void prepareMix(const NowPlaying& np);
    void runBlend();
    void finishBlend();
    void resetDeckMixer(const QString& group);
    smartdj::BarFeatures loadBarFeatures(int trackId) const;
    // Songs that were split into stems live in a "DJSharky_stems" folder as a second file of the
    // same song: the AI loads that copy, and reads the waveform data of the original.
    int stemTwinOf(int trackId) const;
    int baseTrackId(int trackId) const;
    std::vector<float> loadVocals(int trackId) const;
    bool armScripted(const NowPlaying& np, const smartdj::LibraryTrack& current, const smartdj::LibraryTrack& next);
    void runScripted();
    void endScripted();

    std::shared_ptr<mixxx::CoreServices> m_pCoreServices;
    UserSettingsPointer m_pConfig;
    smartdj::FloorModel m_floor;
    smartdj::Stage m_stage = smartdj::Stage::DanceFloor;
    smartdj::MixLength m_mixLength = smartdj::MixLength::Medium;
    std::vector<smartdj::LibraryTrack> m_library;
    std::set<int> m_recent;
    // learning
    struct RawDeck {
        smartdj::TeachDeck deck;
        double rate = 1.0;
        int trackId = -1;
        double duration = 0.0;
    };
    struct RawSample {
        double t = 0.0;
        RawDeck d[2];
    };
    struct LastMix {
        bool valid = false;
        bool rated = false;
        smartdj::Technique technique = smartdj::Technique::BassSwapBlend;
        float context[smartdj::kRlFeatures] = {};
        int taughtIndex = -1;
    };
    void loadLearning();
    void savePolicy();
    void finishRecording();
    QString teachFolder() const;
    bool m_arc = false;
    int m_arcStep = 0;
    void advanceArc();
    bool m_teach = false;
    bool m_recording = false;
    int m_outDeck = 0;
    QElapsedTimer m_teachClock;
    QTimer m_teachTimer;
    std::deque<RawSample> m_ring;
    std::vector<RawSample> m_rec;
    int m_recTicksAfterEnd = 0;
    smartdj::TechniquePolicy m_policy;
    std::vector<smartdj::TeachedMix> m_taught;
    std::vector<QString> m_taughtFiles;
    LastMix m_lastMix;
    int m_playlistId = -1;
    std::set<int> m_poolIds;
    int m_lastNowPlayingId = -1;
    QTimer m_timer;
    QTimer m_engineTimer;
    bool m_autoPlay = false;
    int m_cooldown = 0;
    int m_reloadTicks = 0;
    int m_forcedNext = -1;  // a song the DJ asked for
    std::optional<smartdj::nn::Model> m_intentModel;
    std::optional<smartdj::nn::Model> m_transitionModel;
    std::optional<smartdj::Technique> m_lastTechnique;
    Pending m_pending;
    Blend m_blend;
    Ramp m_ramp;
    QString m_status = QStringLiteral("AI engine idle");
};
