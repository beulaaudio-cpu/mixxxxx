// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjcontroller.h"

#include <QFile>
#include <QSqlQuery>
#include <QString>
#include <algorithm>
#include <cmath>
#include <QDateTime>
#include <QRandomGenerator>
#include <QDir>
#include <QElapsedTimer>
#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>

#include "analyzer/analyzersmartcues.h"
#include "control/controlproxy.h"
#include "coreservices.h"
#include "library/autodj/smartdjlocalsource.h"
#include "library/autodj/smartdjmixprep.h"
#include "library/autodj/smartdjneuralintent.h"
#include "library/autodj/smartdjsearch.h"
#include "analyzer/analyzerscheduledtrack.h"
#include "library/library.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "mixer/playerinfo.h"
#include "mixer/playermanager.h"
#include "moc_smartdjcontroller.cpp"
#include "track/track.h"

namespace {

constexpr int kPollMs = 1000;
constexpr size_t kMaxRecent = 40;

QString clock(double seconds) {
    const int s = std::max(0, static_cast<int>(std::lround(seconds)));
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

} // namespace

SmartDjController::SmartDjController(
        std::shared_ptr<mixxx::CoreServices> pCoreServices, QObject* pParent)
        : QObject(pParent),
          m_pCoreServices(std::move(pCoreServices)),
          m_pConfig(m_pCoreServices->getSettings()) {
    // The agent's neural text model ships in res/smartdj/. Without it the keyword rules are used.
    {
        QFile f(m_pConfig->getResourcePath() + QStringLiteral("smartdj/intent.sdjm"));
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = f.readAll();
            auto model = smartdj::nn::Model::parse(
                    reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                    static_cast<std::size_t>(bytes.size()));
            if (model && smartdj::modelFitsIntent(*model)) {
                m_intentModel = std::move(model);
            }
        }
    }
    // The transition judge (res/smartdj/transition.sdjm), trained on the waveform features.
    {
        QFile f(m_pConfig->getResourcePath() + QStringLiteral("smartdj/transition.sdjm"));
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = f.readAll();
            auto model = smartdj::nn::Model::parse(
                    reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                    static_cast<std::size_t>(bytes.size()));
            if (model && smartdj::modelFitsTransition(*model)) {
                m_transitionModel = std::move(model);
            }
        }
    }
    m_floor.setMood(smartdj::Mood::Build);
    m_floor.snapToGoal();
    m_timer.setInterval(kPollMs);
    connect(&m_timer, &QTimer::timeout, this, &SmartDjController::poll);
    m_timer.start();
    m_teachTimer.setInterval(50);
    connect(&m_teachTimer, &QTimer::timeout, this, &SmartDjController::teachTick);
    loadLearning();
    m_engineTimer.setInterval(100);
    connect(&m_engineTimer, &QTimer::timeout, this, &SmartDjController::engineTick);
    reloadLibrary();
}

void SmartDjController::setStage(smartdj::Stage stage) {
    m_stage = stage;
    emit stateChanged();
}

void SmartDjController::setMixLength(smartdj::MixLength length) {
    m_mixLength = length;
    emit stateChanged();
}

// ------------------------------------------------------------------ library

void SmartDjController::reloadLibrary() {
    const auto pManager = m_pCoreServices->getTrackCollectionManager();
    if (!pManager || !pManager->internalCollection()) {
        return;
    }
    LocalLibraryTrackSource source(pManager->internalCollection()->database(), m_pConfig);
    m_library = source.loadTracks();
    emit stateChanged();
}

QList<QPair<int, QString>> SmartDjController::playlists() const {
    QList<QPair<int, QString>> out;
    const auto pManager = m_pCoreServices->getTrackCollectionManager();
    if (!pManager || !pManager->internalCollection()) {
        return out;
    }
    QSqlQuery query(pManager->internalCollection()->database());
    // hidden = 0: the DJ's own playlists (not Auto DJ, not the history)
    if (query.exec(QStringLiteral("SELECT id, name FROM Playlists WHERE hidden = 0 ORDER BY name"))) {
        while (query.next()) {
            out.append({query.value(0).toInt(), query.value(1).toString()});
        }
    }
    return out;
}

void SmartDjController::setPlaylist(int playlistId) {
    m_poolIds.clear();
    m_playlistId = -1;
    const auto pManager = m_pCoreServices->getTrackCollectionManager();
    if (playlistId >= 0 && pManager && pManager->internalCollection()) {
        QSqlQuery query(pManager->internalCollection()->database());
        query.prepare(QStringLiteral("SELECT track_id FROM PlaylistTracks WHERE playlist_id = :p"));
        query.bindValue(QStringLiteral(":p"), playlistId);
        if (query.exec()) {
            m_playlistId = playlistId;
            while (query.next()) {
                m_poolIds.insert(query.value(0).toInt());
            }
        }
    }
    if (m_playlistId < 0 && m_autoPlay) {
        setAutoPlay(false);
    }
    setStatus(m_playlistId >= 0
                    ? tr("Playlist chosen: %1 songs. The AI only mixes these.").arg(m_poolIds.size())
                    : tr("No playlist chosen: the AI will not mix anything."));
    emit stateChanged();
}

const smartdj::LibraryTrack* SmartDjController::trackById(int id) const {
    for (const smartdj::LibraryTrack& t : m_library) {
        if (t.profile.id == id) {
            return &t;
        }
    }
    return nullptr;
}

QList<LibraryHit> SmartDjController::searchLibrary(const QString& query, int maxResults) const {
    std::vector<smartdj::SearchEntry> entries;
    entries.reserve(m_library.size());
    for (const smartdj::LibraryTrack& t : m_library) {
        entries.push_back({t.profile.id, t.profile.artist, t.profile.title});
    }
    QList<LibraryHit> hits;
    for (const smartdj::SearchResult& r :
            smartdj::searchTracks(query.toStdString(), entries, static_cast<size_t>(maxResults))) {
        const smartdj::LibraryTrack* t = trackById(r.id);
        if (!t) {
            continue;
        }
        LibraryHit h;
        h.trackId = r.id;
        h.title = qs(t->profile.title);
        h.artist = qs(t->profile.artist);
        h.score = r.score;
        hits.append(h);
    }
    return hits;
}

QString SmartDjController::detailsText(const smartdj::LibraryTrack& t) const {
    QStringList parts;
    if (t.profile.bpm > 0.0) {
        parts << QStringLiteral("%1 BPM").arg(t.profile.bpm, 0, 'f', 0);
    }
    if (t.profile.key) {
        const auto c = smartdj::toCamelot(*t.profile.key);
        parts << QStringLiteral("%1%2").arg(c.number).arg(QChar::fromLatin1(c.letter));
    }
    if (t.profile.genre != smartdj::Genre::Unknown) {
        parts << qs(smartdj::genreProfile(t.profile.genre).name);
    }
    if (t.profile.energy >= 0.0) {
        parts << QStringLiteral("energy %1").arg(t.profile.energy, 0, 'f', 2);
    }
    return parts.join(QStringLiteral("  ·  "));
}

// ------------------------------------------------------------- now playing

NowPlaying SmartDjController::nowPlaying() const {
    NowPlaying best;
    const int decks = PlayerInfo::instance().numDecks();
    for (int i = 0; i < decks; ++i) {
        const QString group = PlayerManager::groupForDeck(i);
        const TrackPointer pTrack = PlayerInfo::instance().getTrackInfo(group);
        if (!pTrack) {
            continue;
        }
        ControlProxy play(group, QStringLiteral("play"));
        const bool playing = play.toBool();
        // A playing deck wins over a loaded one; the first of equals wins.
        if (best.valid && (best.playing || !playing)) {
            continue;
        }
        best.valid = true;
        best.playing = playing;
        best.group = group;
        best.trackId = pTrack->getId().isValid() ? pTrack->getId().toVariant().toInt() : -1;
        best.title = pTrack->getTitle();
        best.artist = pTrack->getArtist();
        best.bpm = pTrack->getBpm();
        best.durationSeconds = pTrack->getDuration();
        ControlProxy rate(group, QStringLiteral("rate_ratio"));
        best.rate = rate.get() > 0.0 ? rate.get() : 1.0;
        ControlProxy pos(group, QStringLiteral("playposition"));
        best.positionSeconds = pos.get() * best.durationSeconds;
    }
    return best;
}

std::vector<smartdj::Suggestion> SmartDjController::suggestions() const {
    smartdj::RecommendOptions options;
    options.targetEnergy = m_floor.goalEnergy();
    options.allowedGenres = m_floor.allowedGenres();
    options.recentTrackIds = m_recent;
    // Songs already on a deck are not "next" songs.
    const int decks = PlayerInfo::instance().numDecks();
    for (int i = 0; i < decks; ++i) {
        const TrackPointer p = PlayerInfo::instance().getTrackInfo(PlayerManager::groupForDeck(i));
        if (p && p->getId().isValid()) {
            options.recentTrackIds.insert(p->getId().toVariant().toInt());
        }
    }

    // The same song under another file (copies, different folders) is not a new song.
    {
        const auto key = [](const smartdj::TrackProfile& p) {
            std::string k;
            const std::string& t = p.title;
            const size_t cut = t.find(" - ");
            for (size_t i = 0; i < (cut == std::string::npos ? t.size() : cut); ++i) {
                const unsigned char c = static_cast<unsigned char>(t[i]);
                if (std::isalnum(c)) {
                    k += static_cast<char>(std::tolower(c));
                }
            }
            return k;
        };
        std::set<std::string> played;
        for (const smartdj::LibraryTrack& t : m_library) {
            if (options.recentTrackIds.count(t.profile.id)) {
                played.insert(key(t.profile));
            }
        }
        const NowPlaying now = nowPlaying();
        if (const smartdj::LibraryTrack* cur = now.valid ? trackById(now.trackId) : nullptr) {
            played.insert(key(cur->profile));
        }
        played.erase(std::string());
        for (const smartdj::LibraryTrack& t : m_library) {
            if (played.count(key(t.profile))) {
                options.recentTrackIds.insert(t.profile.id);
            }
        }
    }

    if (m_playlistId < 0) {
        return {}; // no playlist, no suggestions: the AI only works inside a playlist
    }
    std::vector<smartdj::TrackProfile> profiles;
    profiles.reserve(m_poolIds.size());
    for (const smartdj::LibraryTrack& t : m_library) {
        if (m_poolIds.count(t.profile.id)) {
            profiles.push_back(t.profile);
        }
    }

    const NowPlaying np = nowPlaying();
    const smartdj::LibraryTrack* current = np.valid ? trackById(np.trackId) : nullptr;
    if (current) {
        smartdj::TrackProfile cur = current->profile;
        cur.bpm = np.bpm > 0.0 ? np.bpm * np.rate : cur.bpm;
        return smartdj::recommend(cur, profiles, options, 5);
    }

    // Nothing playing: rank by the mood's energy and the genre filter only.
    std::vector<smartdj::Suggestion> out;
    for (const smartdj::TrackProfile& p : profiles) {
        if (options.recentTrackIds.count(p.id) ||
                (!options.allowedGenres.empty() && options.allowedGenres.count(p.genre) == 0)) {
            continue;
        }
        const double e = p.energy >= 0.0 ? p.energy : smartdj::genreProfile(p.genre).energy;
        smartdj::Suggestion s;
        s.trackId = p.id;
        s.score = std::max(0.0, 1.0 - std::abs(e - options.targetEnergy));
        s.reason = "energy " + QString::number(e, 'f', 2).toStdString() + " (nothing playing yet)";
        out.push_back(s);
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
    if (out.size() > 5) {
        out.resize(5);
    }
    return out;
}

QString SmartDjController::planText() const {
    const NowPlaying np = nowPlaying();
    const smartdj::LibraryTrack* current = np.valid ? trackById(np.trackId) : nullptr;
    const auto sugg = suggestions();
    if (!current || sugg.empty() || !(np.bpm > 0.0)) {
        return tr("Play a song with a known BPM to see the blend plan.");
    }
    const smartdj::LibraryTrack* next = trackById(sugg.front().trackId);
    if (!next || !(next->profile.bpm > 0.0)) {
        return tr("No suitable next song yet.");
    }

    const auto startOf = [](const smartdj::LibraryTrack& t) {
        const auto it = t.hotcueSeconds.find(smartdj::kCueStart);
        return it != t.hotcueSeconds.end() ? it->second : 0.0;
    };
    smartdj::OutgoingState out;
    out.positionSeconds = np.positionSeconds;
    out.durationSeconds = np.durationSeconds;
    out.effectiveBpm = np.bpm * np.rate;
    out.firstBeatSeconds = startOf(*current);
    out.outroStartSeconds = current->outroStartSeconds;
    smartdj::IncomingTrack in;
    in.bpm = next->profile.bpm;
    in.durationSeconds = next->profile.durationSeconds;
    in.firstBeatSeconds = startOf(*next);
    in.introEndSeconds = next->introEndSeconds;
    in.dropSeconds = next->dropSeconds;

    smartdj::MixRequest req;
    req.length = m_mixLength;
    req.trigger = smartdj::MixTrigger::Auto;
    req.entry = m_mixLength == smartdj::MixLength::Full ? smartdj::MixEntry::Start : smartdj::MixEntry::Drop;
    const smartdj::MixPlan plan = smartdj::planMix(out, in, req);
    if (!plan.valid) {
        return tr("Cannot plan a blend yet: %1").arg(qs(plan.note));
    }
    const char* names[] = {"Quick", "Medium", "Full"};
    QString text = tr("%1 blend into \"%2\": starts at %3 (in %4 s), %5 bars (%6 s), "
                      "enters at %7")
                           .arg(QString::fromLatin1(names[static_cast<int>(m_mixLength)]),
                                   qs(next->profile.title),
                                   clock(plan.blendStartSeconds),
                                   QString::number(std::max(0.0, plan.blendStartSeconds - np.positionSeconds), 'f', 0),
                                   QString::number(plan.blendBars),
                                   QString::number(plan.blendLengthSeconds, 'f', 0),
                                   clock(plan.incomingStartSeconds));
    if (plan.syncWithinLimit) {
        text += tr(", pitch %1%").arg((plan.incomingRate - 1.0) * 100.0, 0, 'f', 1);
    } else {
        text += tr(", tempo gap too large for sync");
    }
    return text;
}

QString SmartDjController::aiStatusText() const {
    const bool modelExists = QFile::exists(AnalyzerSmartCues::modelPath(m_pConfig));
    const bool aiOn = AnalyzerSmartCues::isAiCuesEnabled(m_pConfig);
    if (modelExists && aiOn) {
        return tr("Cues: AI model (beta)");
    }
    if (modelExists) {
        return tr("Cues: rule-based (AI model installed, switched off)");
    }
    return tr("Cues: rule-based (AI model not trained yet)");
}

// ------------------------------------------------------------------- decks

int SmartDjController::freeDeckIndex() const {
    const int decks = std::min(2, PlayerInfo::instance().numDecks());
    int stoppedLoaded = -1;
    for (int i = 0; i < decks; ++i) {
        const QString group = PlayerManager::groupForDeck(i);
        ControlProxy play(group, QStringLiteral("play"));
        if (play.toBool()) {
            continue;
        }
        if (!PlayerInfo::instance().getTrackInfo(group)) {
            return i; // empty and stopped: best
        }
        if (stoppedLoaded < 0) {
            stoppedLoaded = i;
        }
    }
    return stoppedLoaded;
}

QString SmartDjController::loadToFreeDeck(int trackId, bool play) {
    const smartdj::LibraryTrack* t = trackById(trackId);
    const int deck = freeDeckIndex();
    if (!t || deck < 0 || t->location.empty()) {
        return QString();
    }
    const QString group = PlayerManager::groupForDeck(deck);
    m_pCoreServices->getPlayerManager()->slotLoadLocationToPlayer(qs(t->location), group, play);
    return group;
}

// ------------------------------------------------------------------- agent

QStringList SmartDjController::handleAgentText(
        const QString& text, QString* showTab, QString* searchQuery) {
    QStringList replies;
    std::vector<smartdj::Intent> intents;
    if (m_intentModel) {
        intents = smartdj::neuralIntents(*m_intentModel, text.toStdString());
        // the network says WHAT is asked; the song name itself is cut out by the rules
        for (smartdj::Intent& i : intents) {
            if (i.type == smartdj::IntentType::Search) {
                for (const smartdj::Intent& r : smartdj::parseAgentCommands(text.toStdString())) {
                    if (r.type == smartdj::IntentType::Search) {
                        i.query = r.query;
                        i.reply = smartdj::describeIntent(i);
                    }
                }
            }
        }
    }
    if (intents.empty()) {
        intents = smartdj::parseAgentCommands(text.toStdString());
    }
    if (showTab) {
        showTab->clear();
    }
    for (const smartdj::Intent& i : intents) {
        using T = smartdj::IntentType;
        switch (i.type) {
        case T::SetMood:
            m_floor.setMood(i.mood);
            break;
        case T::ToggleGenre:
            m_floor.toggleGenre(i.genre);
            break;
        case T::ClearGenres:
            m_floor.clearGenres();
            break;
        case T::EnergyUp:
            m_floor.energyUp();
            break;
        case T::EnergyDown:
            m_floor.energyDown();
            break;
        case T::SetStage:
            m_stage = i.stage;
            break;
        case T::MixQuick:
            m_mixLength = smartdj::MixLength::Quick;
            break;
        case T::MixMedium:
            m_mixLength = smartdj::MixLength::Medium;
            break;
        case T::MixFull:
            m_mixLength = smartdj::MixLength::Full;
            break;
        case T::Suggest:
            if (showTab) {
                *showTab = QStringLiteral("next");
            }
            break;
        case T::Search:
            if (showTab) {
                *showTab = QStringLiteral("search");
            }
            if (searchQuery) {
                *searchQuery = qs(i.query);
            }
            break;
        case T::Help:
        case T::Unknown:
            break;
        }
        replies << qs(i.reply).split(QLatin1Char('\n'));

        if (i.type == T::Search) {
            const QList<LibraryHit> hits = searchLibrary(qs(i.query), 3);
            if (hits.isEmpty()) {
                replies << tr("No match in your library. Try the Online tab.");
            } else {
                for (const LibraryHit& h : hits) {
                    replies << tr("  • %1 – %2").arg(h.title, h.artist);
                }
            }
        } else if (i.type == T::Suggest) {
            const auto sugg = suggestions();
            if (sugg.empty()) {
                replies << tr("Nothing fits yet. Analyze more songs or clear the genre filter.");
            } else if (const smartdj::LibraryTrack* t = trackById(sugg.front().trackId)) {
                replies << tr("  Best: %1 – %2 (%3)")
                                   .arg(qs(t->profile.title), qs(t->profile.artist), qs(sugg.front().reason));
            }
        }
    }
    if (!intents.empty()) {
        emit stateChanged();
    }
    return replies;
}

// -------------------------------------------------------------------- poll

void SmartDjController::poll() {
    // pick up songs added by a library scan or finished analysis
    if (++m_reloadTicks >= 30) {
        m_reloadTicks = 0;
        reloadLibrary();
    }
    m_floor.update(kPollMs / 1000.0);
    const NowPlaying np = nowPlaying();
    const int id = np.valid ? np.trackId : -1;
    if (id != m_lastNowPlayingId) {
        m_lastNowPlayingId = id;
        if (id >= 0) {
            m_recent.insert(id);
            if (m_recent.size() > kMaxRecent) {
                m_recent.erase(m_recent.begin());
            }
        }
        emit nowPlayingChanged();
    }
}

// ---------------------------------------------------------------------------
// The AI engine. It drives the decks itself: it loads the next song, cues it at
// its planned start (from the cues), turns sync on, then during the blend moves
// the channel volumes (equal-power), swaps the bass between the songs and
// sweeps a high-pass filter on the outgoing song, and finally stops and resets
// the outgoing deck and eases the new song back to its own tempo.
// ---------------------------------------------------------------------------
namespace {

double ctl(const QString& group, const char* item) {
    ControlProxy p(group, QString::fromLatin1(item));
    return p.get();
}

void setCtl(const QString& group, const char* item, double v) {
    ControlProxy p(group, QString::fromLatin1(item));
    p.set(v);
}

QString eqGroup(const QString& channel) {
    return QStringLiteral("[EqualizerRack1_") + channel + QStringLiteral("_Effect1]");
}

QString filterGroup(const QString& channel) {
    return QStringLiteral("[QuickEffectRack1_") + channel + QStringLiteral("]");
}

// One stem of a deck ([Channel1_Stem1] ...): 1 Drums, 2 Bass, 3 Melody, 4 Vocals.
void setStem(const QString& channel, int stem, double v) {
    if (ctl(channel, "stem_count") < 4.0) {
        return; // not a stem file
    }
    const QString g = channel.chopped(1) + QStringLiteral("_Stem") + QChar('0' + stem) + QChar(']');
    setCtl(g, "volume", std::clamp(v, 0.0, 1.0));
}

double ramp01(double x, double a, double b) {
    return std::clamp((x - a) / (b - a), 0.0, 1.0);
}

} // namespace

void SmartDjController::setStatus(const QString& text) {
    if (text != m_status) {
        m_status = text;
        emit engineChanged();
    }
}

void SmartDjController::setAutoPlay(bool on) {
    if (on && m_playlistId < 0) {
        m_autoPlay = false;
        setStatus(tr("Choose a playlist first: the AI only mixes songs of a playlist."));
        emit engineChanged();
        return;
    }
    m_autoPlay = on;
    if (on) {
        // The DJ switched the AI on: this is what allows it to touch the decks.
        m_pConfig->setValue(ConfigKey(QStringLiteral("[SmartDJ]"), QStringLiteral("enabled")), true);
        m_engineTimer.start();
        setStatus(tr("AI Auto-Play is on: the AI is in control of the decks."));
    } else {
        if (!m_pending.want && !m_blend.active) {
            m_engineTimer.stop();
        }
        setStatus(tr("AI Auto-Play is off."));
    }
    emit engineChanged();
}

void SmartDjController::requestMix(smartdj::MixLength length) {
    m_mixLength = length;
    if (m_playlistId < 0) {
        setStatus(tr("Choose a playlist first: the AI only mixes songs of a playlist."));
        return;
    }
    if (m_blend.active) {
        setStatus(tr("A blend is already running."));
        return;
    }
    const NowPlaying np = nowPlaying();
    if (!np.valid || !np.playing) {
        setStatus(tr("Nothing is playing. Start a song, or switch on AI Auto-Play."));
        return;
    }
    m_pConfig->setValue(ConfigKey(QStringLiteral("[SmartDJ]"), QStringLiteral("enabled")), true);
    m_pending = Pending();
    m_pending.want = true;
    m_pending.length = length;
    const char* names[] = {"Quick", "Medium", "Full"};
    setStatus(tr("%1 mix requested: finding the best next song…").arg(QString::fromLatin1(names[static_cast<int>(length)])));
    m_engineTimer.start();
    emit stateChanged();
}

void SmartDjController::resetDeckMixer(const QString& group) {
    setCtl(group, "volume", 1.0);
    setCtl(eqGroup(group), "parameter1", 1.0);
    setCtl(eqGroup(group), "parameter2", 1.0);
    setCtl(eqGroup(group), "parameter3", 1.0);
    setCtl(filterGroup(group), "super1", 0.5);
    for (int s = 1; s <= 4; ++s) {
        setStem(group, s, 1.0);
    }
}

void SmartDjController::prepareMix(const NowPlaying& np) {
    const smartdj::LibraryTrack* current = trackById(np.trackId);
    if (!current || !(np.bpm > 0.0)) {
        setStatus(tr("The playing song has no BPM yet: analyze it first."));
        m_pending = Pending();
        return;
    }
    ++m_pending.ticks;
    if (m_pending.toTrackId < 0) {
        auto sugg = suggestions();
        if (m_forcedNext >= 0 && trackById(m_forcedNext)) {
            smartdj::Suggestion forced;
            forced.trackId = m_forcedNext;
            sugg.insert(sugg.begin(), forced);
        }
        if (sugg.empty()) {
            setStatus(tr("No suitable next song (tempo/genre filter). Clear the genre filter or analyze more songs."));
            m_pending = Pending();
            return;
        }
        m_pending.toTrackId = sugg.front().trackId;
        {
            const int twin = stemTwinOf(m_pending.toTrackId);
            m_pending.loadId = twin >= 0 ? twin : m_pending.toTrackId;
        }
        if (sugg.front().trackId == m_forcedNext) {
            m_forcedNext = -1;
        }
        m_pending.toGroup = loadToFreeDeck(m_pending.loadId, false);
        if (m_pending.toGroup.isEmpty()) {
            setStatus(tr("No free deck for the next song."));
            m_pending = Pending();
        }
        return;
    }
    if (m_pending.ticks > 150) {
        setStatus(tr("The next song did not load in time."));
        m_pending = Pending();
        return;
    }
    // wait until the other deck really holds the chosen song
    const TrackPointer loaded = PlayerInfo::instance().getTrackInfo(m_pending.toGroup);
    if (!loaded || !loaded->getId().isValid() ||
            loaded->getId().toVariant().toInt() != m_pending.loadId) {
        return;
    }
    const smartdj::LibraryTrack* next = trackById(m_pending.toTrackId);
    if (!next) {
        m_pending = Pending();
        return;
    }
    // The waveform-planned transition (loops, EQ moves, filter, cuts) when both
    // songs have been analyzed; otherwise the plain tempo blend below.
    if (armScripted(np, *current, *next)) {
        return;
    }
    smartdj::DeckSnapshot snap;
    snap.positionNorm = ctl(np.group, "playposition");
    snap.fileDurationSeconds = np.durationSeconds;
    snap.rate = np.rate;
    snap.libraryBpm = np.bpm;
    const smartdj::MixPlan plan = smartdj::planBlend(snap, *current, *next, m_pending.length);
    if (!plan.valid) {
        setStatus(tr("Cannot blend now: %1").arg(qs(plan.note)));
        m_pending = Pending();
        return;
    }

    // Cue the incoming song at its planned start (a cue point or the drop run-up),
    // with the bass cut so it does not clash with the outgoing bass.
    const QString to = m_pending.toGroup;
    const double dur = next->profile.durationSeconds;
    setCtl(to, "playposition", std::clamp(plan.incomingStartSeconds / dur, 0.0, 0.99));
    setCtl(to, "volume", 0.0);
    setCtl(eqGroup(to), "parameter1", 0.0);
    setCtl(filterGroup(to), "super1", 0.5);
    setCtl(to, "sync_enabled", plan.syncWithinLimit ? 1.0 : 0.0);
    setCtl(QStringLiteral("[Master]"), "crossfader", 0.0);

    m_blend = Blend();
    m_blend.active = true;
    m_blend.from = np.group;
    m_blend.to = to;
    m_blend.startPlayback = plan.blendStartSeconds;
    m_blend.length = plan.blendLengthSeconds;
    m_blend.fromDurationPlayback = np.durationSeconds / (np.rate > 0 ? np.rate : 1.0);
    m_blend.sync = plan.syncWithinLimit;
    m_pending = Pending();
    setStatus(tr("Armed: blending into \"%1\" in %2 s (%3 bars%4).")
                    .arg(qs(next->profile.title),
                            QString::number(std::max(0.0, plan.blendStartSeconds - np.positionSeconds), 'f', 0),
                            QString::number(plan.blendBars),
                            plan.syncWithinLimit ? tr(", synced") : tr(", no sync: tempo gap")));
}

// ------------------------------------------------------------ teach + learn
QString SmartDjController::teachFolder() const {
    return QDir(m_pConfig->getSettingsPath()).filePath(QStringLiteral("smartdj/teach"));
}

void SmartDjController::loadLearning() {
    // the policy (reinforcement learning)
    const QString saved = m_pConfig->getValueString(
            ConfigKey(QStringLiteral("[SmartDJ]"), QStringLiteral("policy")));
    if (!saved.isEmpty()) {
        m_policy.parse(saved.toStdString());
    }
    // the mixes the DJ taught
    m_taught.clear();
    m_taughtFiles.clear();
    const QDir dir(teachFolder());
    for (const QString& name : dir.entryList({QStringLiteral("mix_*.sdjt")}, QDir::Files, QDir::Name)) {
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        if (auto mix = smartdj::parseTeachedMix(f.readAll().toStdString())) {
            m_taught.push_back(std::move(*mix));
            m_taughtFiles.push_back(dir.filePath(name));
        }
    }
}

void SmartDjController::savePolicy() {
    m_pConfig->set(ConfigKey(QStringLiteral("[SmartDJ]"), QStringLiteral("policy")),
            ConfigValue(QString::fromStdString(m_policy.serialize())));
}

void SmartDjController::rateLastMix(bool good) {
    if (!m_lastMix.valid || m_lastMix.rated) {
        setStatus(tr("There is no new AI mix to rate."));
        return;
    }
    m_lastMix.rated = true;
    m_policy.update(m_lastMix.technique, m_lastMix.context, good ? 1.0f : -1.0f);
    savePolicy();
    // a recorded mix of the DJ is liked or disliked as well
    const int i = m_lastMix.taughtIndex;
    if (i >= 0 && i < static_cast<int>(m_taught.size())) {
        float& r = m_taught[i].rating;
        r = std::clamp(good ? r * 1.15f : r * 0.5f, 0.05f, 2.0f);
        QFile f(m_taughtFiles[i]);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(QByteArray::fromStdString(smartdj::serializeTeachedMix(m_taught[i])));
        }
    }
    setStatus(good ? tr("Thanks: the AI learned that this mix was good (%1 ratings so far).").arg(m_policy.updates())
                   : tr("Thanks: the AI learned that this mix was bad (%1 ratings so far).").arg(m_policy.updates()));
    emit stateChanged();
}

QString SmartDjController::lastMixText() const {
    if (!m_lastMix.valid) {
        return QString();
    }
    return QString::fromLatin1(smartdj::techniqueName(m_lastMix.technique));
}

void SmartDjController::setEnergyArc(bool on) {
    m_arc = on;
    m_arcStep = 0;
    if (on) {
        m_floor.setMood(smartdj::Mood::WarmUp);
        setStatus(tr("Energy arc on: the set starts with a warm-up, builds, peaks, then cools down."));
    } else {
        setStatus(tr("Energy arc off: the mood stays where you set it."));
    }
    emit stateChanged();
}

void SmartDjController::advanceArc() {
    if (!m_arc) {
        return;
    }
    using M = smartdj::Mood;
    static const M kArc[] = {M::WarmUp, M::Build, M::Build, M::Peak, M::Peak, M::Peak, M::CoolDown};
    m_arcStep = (m_arcStep + 1) % static_cast<int>(sizeof(kArc) / sizeof(kArc[0]));
    m_floor.setMood(kArc[m_arcStep]);
    emit stateChanged();
}

void SmartDjController::setTeachMode(bool on) {
    m_teach = on;
    m_ring.clear();
    m_rec.clear();
    m_recording = false;
    if (on) {
        m_teachClock.start();
        m_teachTimer.start();
        setStatus(tr("Teach mode: mix by hand (mouse or controller). The AI records each transition and learns your style."));
    } else {
        m_teachTimer.stop();
        setStatus(tr("Teach mode is off."));
    }
    emit stateChanged();
}

void SmartDjController::teachTick() {
    if (!m_teach) {
        return;
    }
    // the AI mixing itself is not the DJ's style
    if (m_autoPlay || m_blend.active || m_pending.want) {
        m_ring.clear();
        m_rec.clear();
        m_recording = false;
        return;
    }
    RawSample s;
    s.t = m_teachClock.nsecsElapsed() / 1e9;
    for (int i = 0; i < 2; ++i) {
        const QString g = PlayerManager::groupForDeck(i);
        RawDeck& d = s.d[i];
        d.deck.playing = ctl(g, "play") > 0.5;
        d.deck.sync = ctl(g, "sync_enabled") > 0.5;
        d.deck.loop = ctl(g, "loop_enabled") > 0.5;
        d.deck.loopBeats = std::clamp(static_cast<int>(std::lround(ctl(g, "beatloop_size"))), 1, 512);
        d.deck.vol = ctl(g, "volume");
        d.deck.low = ctl(eqGroup(g), "parameter1");
        d.deck.mid = ctl(eqGroup(g), "parameter2");
        d.deck.high = ctl(eqGroup(g), "parameter3");
        d.deck.filter = ctl(filterGroup(g), "super1");
        d.rate = ctl(g, "rate_ratio");
        const TrackPointer p = PlayerInfo::instance().getTrackInfo(g);
        if (p && p->getId().isValid()) {
            d.trackId = p->getId().toVariant().toInt();
            d.duration = p->getDuration();
            d.deck.positionFileSeconds = ctl(g, "playposition") * d.duration;
        }
    }
    if (!m_recording) {
        m_ring.push_back(s);
        while (!m_ring.empty() && s.t - m_ring.front().t > 30.0) {
            m_ring.pop_front();
        }
        if (m_ring.size() >= 2) {
            const RawSample& prev = m_ring[m_ring.size() - 2];
            for (int in = 0; in < 2; ++in) {
                const int out = 1 - in;
                if (!prev.d[in].deck.playing && s.d[in].deck.playing && s.d[out].deck.playing &&
                        s.d[in].trackId >= 0 && s.d[out].trackId >= 0) {
                    m_recording = true; // the DJ started the second song: record this mix
                    m_outDeck = out;
                    m_rec.assign(m_ring.begin(), m_ring.end());
                    m_recTicksAfterEnd = 0;
                    setStatus(tr("Teach mode: recording your transition…"));
                    return;
                }
            }
        }
        return;
    }
    m_rec.push_back(s);
    const RawDeck& out = s.d[m_outDeck];
    const RawDeck& in = s.d[1 - m_outDeck];
    if (!in.deck.playing && out.deck.playing) { // the DJ took the new song back: not a transition
        m_rec.clear();
        m_recording = false;
        m_ring.clear();
        setStatus(tr("Teach mode: that was not a transition, waiting for the next one."));
        return;
    }
    if (s.t - m_rec.front().t > 240.0) {
        m_rec.clear();
        m_recording = false;
        m_ring.clear();
        return;
    }
    if (!out.deck.playing || out.deck.vol < 0.03) {
        if (++m_recTicksAfterEnd >= 20) { // a second after the old song left
            finishRecording();
        }
    } else {
        m_recTicksAfterEnd = 0;
    }
}

void SmartDjController::finishRecording() {
    const int o = m_outDeck;
    const int n = 1 - o;
    std::vector<RawSample> rec = std::move(m_rec);
    m_rec.clear();
    m_recording = false;
    m_ring.clear();
    if (rec.size() < 10) {
        return;
    }
    const RawSample& last = rec.back();
    const smartdj::BarFeatures fa = loadBarFeatures(last.d[o].trackId);
    const smartdj::BarFeatures fb = loadBarFeatures(last.d[n].trackId);
    if (!fa.valid || !fb.valid) {
        setStatus(tr("Teach mode: these songs are not analyzed yet, so this mix could not be learned. Analyze the library first."));
        return;
    }
    std::vector<smartdj::TeachSample> samples;
    samples.reserve(rec.size());
    double rate = 1.0;
    for (const RawSample& r : rec) {
        smartdj::TeachSample t;
        t.t = r.t;
        t.out = r.d[o].deck;
        t.in = r.d[n].deck;
        samples.push_back(t);
        if (r.d[o].deck.playing && r.d[o].rate > 0.0) {
            rate = r.d[o].rate;
        }
    }
    smartdj::TeachSong a;
    a.shape = smartdj::analyzeShape(fa);
    a.barPlaybackSeconds = fa.barSeconds / rate;
    a.durationFileSeconds = last.d[o].duration;
    smartdj::TeachSong b;
    b.shape = smartdj::analyzeShape(fb);
    b.barPlaybackSeconds = fb.barSeconds;
    b.durationFileSeconds = last.d[n].duration;
    const auto mix = smartdj::convertRecording(samples, a, b);
    if (!mix) {
        setStatus(tr("Teach mode: that was not a clear transition (too short, too long, or a song never left)."));
        return;
    }
    QDir().mkpath(teachFolder());
    const QString path = QDir(teachFolder()).filePath(
            QStringLiteral("mix_%1.sdjt").arg(QDateTime::currentMSecsSinceEpoch()));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        setStatus(tr("Teach mode: could not save the mix."));
        return;
    }
    f.write(QByteArray::fromStdString(smartdj::serializeTeachedMix(*mix)));
    m_taught.push_back(*mix);
    m_taughtFiles.push_back(path);
    setStatus(tr("Teach mode: learned your transition #%1 (%2 bars). The AI will use your style on similar songs.")
                    .arg(m_taught.size())
                    .arg(QString::number(mix->totalBars, 'f', 1)));
    emit stateChanged();
}

namespace {

bool inStemFolder(const std::string& location) {
    std::string l = location;
    std::replace(l.begin(), l.end(), '\\', '/');
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return std::tolower(c); });
    return l.find("/djsharky_stems/") != std::string::npos;
}

std::string songKey(const std::string& title) {
    std::string k;
    const size_t cut = title.find(" - ");
    for (size_t i = 0; i < (cut == std::string::npos ? title.size() : cut); ++i) {
        const unsigned char c = static_cast<unsigned char>(title[i]);
        if (std::isalnum(c)) {
            k += static_cast<char>(std::tolower(c));
        }
    }
    return k;
}

} // namespace

int SmartDjController::stemTwinOf(int trackId) const {
    const smartdj::LibraryTrack* t = trackById(trackId);
    if (!t || inStemFolder(t->location)) {
        return -1;
    }
    const std::string key = songKey(t->profile.title);
    if (key.empty()) {
        return -1;
    }
    for (const smartdj::LibraryTrack& o : m_library) {
        // only a twin that was analyzed (has a tempo) can be mixed
        if (o.profile.id != trackId && inStemFolder(o.location) && o.profile.bpm > 0.0 &&
                songKey(o.profile.title) == key) {
            return o.profile.id;
        }
    }
    return -1;
}

int SmartDjController::baseTrackId(int trackId) const {
    const smartdj::LibraryTrack* t = trackById(trackId);
    if (!t || !inStemFolder(t->location)) {
        return trackId;
    }
    const std::string key = songKey(t->profile.title);
    for (const smartdj::LibraryTrack& o : m_library) {
        if (o.profile.id != trackId && !inStemFolder(o.location) && songKey(o.profile.title) == key) {
            return o.profile.id;
        }
    }
    return trackId;
}

std::vector<float> SmartDjController::loadVocals(int trackId) const {
    std::vector<float> out;
    QFile f(QDir(m_pConfig->getSettingsPath())
                    .filePath(QStringLiteral("smartdj/vocals/track_%1.sdjv").arg(trackId)));
    if (!f.open(QIODevice::ReadOnly)) {
        return out;
    }
    const QList<QByteArray> parts = f.readAll().simplified().split(' ');
    if (parts.size() < 3 || parts[0] != "SDJV1") {
        return out;
    }
    const int n = parts[1].toInt();
    if (n <= 0 || parts.size() != n + 2) {
        return out;
    }
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.push_back(parts[i + 2].toFloat());
    }
    return out;
}

smartdj::BarFeatures SmartDjController::loadBarFeatures(int trackId) const {
    smartdj::FeatureFile file;
    const QString path = AnalyzerSmartCues::featureFilePath(m_pConfig, TrackId(QVariant(trackId)));
    QFile f(path);
    if (path.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray bytes = f.readAll();
    if (!smartdj::parseFeatureFile(reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                static_cast<std::size_t>(bytes.size()), &file)) {
        return {};
    }
    return file.features;
}

namespace {

// Where each script control lives on the decks.
void applyControl(smartdj::Control c, const QString& a, const QString& b, double v) {
    using C = smartdj::Control;
    switch (c) {
    case C::AVol: setCtl(a, "volume", v); break;
    case C::ALow: setCtl(eqGroup(a), "parameter1", v); break;
    case C::AMid: setCtl(eqGroup(a), "parameter2", v); break;
    case C::AHigh: setCtl(eqGroup(a), "parameter3", v); break;
    case C::AFilter: setCtl(filterGroup(a), "super1", v); break;
    case C::BVol: setCtl(b, "volume", v); break;
    case C::BLow: setCtl(eqGroup(b), "parameter1", v); break;
    case C::BMid: setCtl(eqGroup(b), "parameter2", v); break;
    case C::BHigh: setCtl(eqGroup(b), "parameter3", v); break;
    case C::BFilter: setCtl(filterGroup(b), "super1", v); break;
    case C::ADrums: setStem(a, 1, v); break;
    case C::ABass: setStem(a, 2, v); break;
    case C::AMelody: setStem(a, 3, v); break;
    case C::AVocal: setStem(a, 4, v); break;
    case C::BDrums: setStem(b, 1, v); break;
    case C::BBass: setStem(b, 2, v); break;
    case C::BMelody: setStem(b, 3, v); break;
    case C::BVocal: setStem(b, 4, v); break;
    case C::Count: break;
    }
}

} // namespace

bool SmartDjController::armScripted(const NowPlaying& np,
        const smartdj::LibraryTrack& current,
        const smartdj::LibraryTrack& next) {
    smartdj::TransitionInput in;
    const int outBase = baseTrackId(np.trackId);
    in.outgoingFeatures = loadBarFeatures(outBase);
    in.incomingFeatures = loadBarFeatures(next.profile.id);
    if (!in.outgoingFeatures.valid || !in.incomingFeatures.valid) {
        return false; // not analyzed yet: the plain blend takes over
    }
    const std::vector<float> outVocal = loadVocals(outBase);
    const std::vector<float> inVocal = loadVocals(next.profile.id);
    in.outgoing = smartdj::analyzeShape(in.outgoingFeatures, outVocal.empty() ? nullptr : &outVocal);
    in.incoming = smartdj::analyzeShape(in.incomingFeatures, inVocal.empty() ? nullptr : &inVocal);
    in.outgoingStems = ctl(np.group, "stem_count") >= 4.0;
    in.incomingStems = ctl(m_pending.toGroup, "stem_count") >= 4.0;
    in.outgoingBpm = np.bpm;
    in.incomingBpm = next.profile.bpm;
    in.outgoingRate = np.rate > 0.0 ? np.rate : 1.0;
    in.positionSeconds = np.positionSeconds / in.outgoingRate;
    in.durationFileSeconds = np.durationSeconds;
    in.length = m_pending.length;
    in.avoid = m_lastTechnique;
    // what the DJ taught, and what reinforcement learning made of their thumbs
    in.taught = m_taught;
    in.policyValue = [this](smartdj::Technique t, const float* context) { return m_policy.value(t, context); };
    in.explore = 0.1f;
    in.randomUnit = static_cast<float>(QRandomGenerator::global()->generateDouble());
    in.randomUnit2 = static_cast<float>(QRandomGenerator::global()->generateDouble());
    // The trained network judges how naturally the two songs continue into each other.
    std::unordered_map<long long, float> cache;
    if (m_transitionModel) {
        const smartdj::nn::Model* model = &*m_transitionModel;
        const smartdj::BarFeatures* fa = &in.outgoingFeatures;
        const smartdj::BarFeatures* fb = &in.incomingFeatures;
        in.pairScore = [model, fa, fb, &cache](int aJoin, int bBar) {
            const long long k = static_cast<long long>(aJoin) * 100000 + bBar;
            const auto it = cache.find(k);
            if (it != cache.end()) {
                return it->second;
            }
            const float v = smartdj::transitionFit(*model, *fa, aJoin, *fb, bBar);
            cache.emplace(k, v);
            return v;
        };
    }
    const smartdj::TransitionPlan plan = smartdj::planTransition(in);
    if (!plan.valid) {
        return false;
    }

    m_lastMix = LastMix();
    m_lastMix.valid = true;
    m_lastMix.technique = plan.technique;
    m_lastMix.taughtIndex = plan.taughtIndex;
    for (int k = 0; k < smartdj::kRlFeatures; ++k) {
        m_lastMix.context[k] = plan.context[k];
    }
    const QString to = m_pending.toGroup;
    const double dur = next.profile.durationSeconds;
    m_blend = Blend();
    m_blend.active = true;
    m_blend.scripted = true;
    m_blend.plan = plan;
    m_blend.from = np.group;
    m_blend.to = to;
    m_blend.startPlayback = plan.startPlaybackSeconds;
    m_blend.length = plan.totalBars * plan.barPlaybackSeconds;
    m_blend.fromDurationPlayback = np.durationSeconds / in.outgoingRate;
    m_blend.sync = plan.sync;
    m_blend.quantizeA = ctl(np.group, "quantize");
    m_blend.quantizeB = ctl(to, "quantize");
    setCtl(np.group, "quantize", 1.0);
    setCtl(to, "quantize", 1.0);

    // The new song waits on its start bar with the script's opening mix.
    setCtl(to, "playposition", std::clamp(plan.incomingStartSeconds / dur, 0.0, 0.99));
    setCtl(to, "sync_enabled", plan.sync ? 1.0 : 0.0);
    setCtl(QStringLiteral("[Master]"), "crossfader", 0.0);
    for (int c = static_cast<int>(smartdj::Control::BVol); c < static_cast<int>(smartdj::Control::Count); ++c) {
        applyControl(static_cast<smartdj::Control>(c), np.group, to,
                smartdj::evaluate(plan.tracks, static_cast<smartdj::Control>(c), -1.0));
    }
    m_pending = Pending();
    m_engineTimer.setInterval(25); // loops and cuts must land on the beat
    setStatus(tr("Armed: %1 into \"%2\" in %3 s. %4.")
                    .arg(QString::fromLatin1(smartdj::techniqueName(plan.technique)),
                            qs(next.profile.title),
                            QString::number(std::max(0.0, plan.startPlaybackSeconds - in.positionSeconds), 'f', 0),
                            qs(plan.description)));
    Q_UNUSED(current);
    return true;
}

void SmartDjController::runScripted() {
    const smartdj::TransitionPlan& plan = m_blend.plan;
    const double pos = ctl(m_blend.from, "playposition") * m_blend.fromDurationPlayback;
    if (!m_blend.incomingStarted) {
        if (ctl(m_blend.from, "play") < 0.5) { // the DJ stopped the song: hands off
            if (m_lastMix.valid && !m_lastMix.rated) { // stopping the AI mix is a bad sign
                m_policy.update(m_lastMix.technique, m_lastMix.context, -0.5f);
                m_lastMix.rated = true;
                savePolicy();
            }
            endScripted();
            setStatus(tr("Blend cancelled: the playing song was stopped."));
            return;
        }
        if (pos < m_blend.startPlayback) {
            return;
        }
        m_blend.incomingStarted = true; // bar 0 of the script
        m_blend.clock.start();
        setStatus(tr("%1: %2").arg(QString::fromLatin1(smartdj::techniqueName(plan.technique)), qs(plan.description)));
    }
    const double bars = (m_blend.clock.nsecsElapsed() / 1e9) / plan.barPlaybackSeconds;
    while (m_blend.nextEvent < plan.events.size() && plan.events[m_blend.nextEvent].bar <= bars + 1e-9) {
        const smartdj::ScriptEvent& e = plan.events[m_blend.nextEvent++];
        using T = smartdj::EventType;
        switch (e.type) {
        case T::PlayB:
            setCtl(m_blend.to, "play", 1.0);
            break;
        case T::StopA:
            setCtl(m_blend.from, "loop_enabled", 0.0);
            setCtl(m_blend.from, "play", 0.0);
            break;
        case T::LoopA:
            setCtl(m_blend.from, QStringLiteral("beatloop_%1_activate").arg(e.beats).toLatin1().constData(), 1.0);
            break;
        case T::LoopOffA:
            setCtl(m_blend.from, "loop_enabled", 0.0);
            break;
        case T::LoopB:
            setCtl(m_blend.to, QStringLiteral("beatloop_%1_activate").arg(e.beats).toLatin1().constData(), 1.0);
            break;
        case T::LoopOffB:
            setCtl(m_blend.to, "loop_enabled", 0.0);
            break;
        }
    }
    for (int c = 0; c < static_cast<int>(smartdj::Control::Count); ++c) {
        applyControl(static_cast<smartdj::Control>(c), m_blend.from, m_blend.to,
                smartdj::evaluate(plan.tracks, static_cast<smartdj::Control>(c), bars));
    }
    if (bars >= plan.totalBars) {
        endScripted();
        setCtl(m_blend.to, "volume", 1.0);
        m_lastTechnique = plan.technique;
        advanceArc();
        setStatus(tr("Mix done (%1). The new song plays on its own now.")
                        .arg(QString::fromLatin1(smartdj::techniqueName(plan.technique))));
    }
}

void SmartDjController::endScripted() {
    const QString from = m_blend.from;
    const QString to = m_blend.to;
    setCtl(from, "loop_enabled", 0.0);
    setCtl(to, "loop_enabled", 0.0);
    setCtl(from, "play", 0.0);
    resetDeckMixer(from);
    resetDeckMixer(to);
    setCtl(from, "quantize", m_blend.quantizeA);
    setCtl(to, "quantize", m_blend.quantizeB);
    if (m_blend.sync) {
        setCtl(to, "sync_enabled", 0.0);
        m_ramp.group = to;
        m_ramp.start = ctl(to, "rate");
        m_ramp.tick = 0;
    }
    m_blend = Blend();
    m_engineTimer.setInterval(100);
    m_cooldown = 30;
}

void SmartDjController::runBlend() {
    if (m_blend.scripted) {
        runScripted();
        return;
    }
    const double pos = ctl(m_blend.from, "playposition") * m_blend.fromDurationPlayback;
    const bool fromPlaying = ctl(m_blend.from, "play") > 0.5;
    if (!m_blend.incomingStarted) {
        if (!fromPlaying) { // the DJ stopped the playing song: cancel, leave decks alone
            resetDeckMixer(m_blend.to);
            m_blend = Blend();
            setStatus(tr("Blend cancelled: the playing song was stopped."));
            return;
        }
        if (pos >= m_blend.startPlayback) {
            setCtl(m_blend.to, "play", 1.0);
            m_blend.incomingStarted = true;
            setStatus(tr("Blending…"));
        }
        return;
    }
    const double p = std::clamp((pos - m_blend.startPlayback) / std::max(0.1, m_blend.length), 0.0, 1.0);
    constexpr double kHalfPi = 1.5707963267948966;
    // equal-power fade with the channel volume faders
    setCtl(m_blend.from, "volume", std::cos(p * kHalfPi));
    setCtl(m_blend.to, "volume", std::sin(p * kHalfPi));
    // bass swap around the middle: only one song carries the low end at a time
    const double swap = ramp01(p, 0.45, 0.60);
    setCtl(eqGroup(m_blend.from), "parameter1", 1.0 - swap);
    setCtl(eqGroup(m_blend.to), "parameter1", swap);
    // the outgoing song thins out with a rising high-pass filter
    setCtl(filterGroup(m_blend.from), "super1", 0.5 + 0.3 * ramp01(p, 0.5, 1.0));
    if (p >= 1.0 || !fromPlaying) {
        finishBlend();
    }
}

void SmartDjController::finishBlend() {
    advanceArc();
    setCtl(m_blend.from, "play", 0.0);
    resetDeckMixer(m_blend.from);
    setCtl(m_blend.to, "volume", 1.0);
    setCtl(eqGroup(m_blend.to), "parameter1", 1.0);
    setCtl(filterGroup(m_blend.to), "super1", 0.5);
    if (m_blend.sync) {
        setCtl(m_blend.to, "sync_enabled", 0.0);
        m_ramp.group = m_blend.to;
        m_ramp.start = ctl(m_blend.to, "rate");
        m_ramp.tick = 0;
    }
    m_blend = Blend();
    m_cooldown = 30;
    setStatus(tr("Mix done. The new song plays on its own now."));
}

void SmartDjController::engineTick() {
    // ease the new song back to its own tempo after sync was released (4 s)
    if (!m_ramp.group.isEmpty()) {
        ++m_ramp.tick;
        const double t = std::min(1.0, m_ramp.tick / 40.0);
        setCtl(m_ramp.group, "rate", m_ramp.start * (1.0 - t));
        if (t >= 1.0) {
            m_ramp = Ramp();
        }
    }
    if (m_blend.active) {
        runBlend();
        return;
    }
    if (m_cooldown > 0) {
        --m_cooldown;
        return;
    }
    const NowPlaying np = nowPlaying();
    if (m_pending.want) {
        if (!np.valid || !np.playing) {
            m_pending = Pending();
            setStatus(tr("Mix cancelled: nothing is playing."));
            return;
        }
        prepareMix(np);
        return;
    }
    if (!m_autoPlay) {
        if (m_ramp.group.isEmpty()) {
            m_engineTimer.stop();
        }
        return;
    }
    // ---- AI Auto-Play
    if (!np.valid || !np.playing) {
        // nothing playing: start the best song for the mood
        auto sugg = suggestions();
        if (m_forcedNext >= 0 && trackById(m_forcedNext)) {
            smartdj::Suggestion forced;
            forced.trackId = m_forcedNext;
            sugg.insert(sugg.begin(), forced);
        }
        if (!sugg.empty()) {
            if (!loadToFreeDeck(sugg.front().trackId, true).isEmpty()) {
                if (sugg.front().trackId == m_forcedNext) {
                    m_forcedNext = -1;
                }
                setStatus(tr("Auto-Play: starting the first song."));
                m_cooldown = 40;
            }
        } else {
            setStatus(tr("Auto-Play: no song fits yet. Add songs or clear the genre filter."));
            m_cooldown = 30;
        }
        return;
    }
    // near the end of the song: start a full blend into the next one
    const double playbackDuration = np.durationSeconds / (np.rate > 0 ? np.rate : 1.0);
    const double remaining = playbackDuration - np.positionSeconds / (np.rate > 0 ? np.rate : 1.0);
    if (remaining <= 50.0) {
        requestMix(smartdj::MixLength::Full);
    }
}

void SmartDjController::requestSong(int trackId, smartdj::MixLength length) {
    const smartdj::LibraryTrack* t = trackById(trackId);
    if (!t) {
        setStatus(tr("That song is not in your library."));
        return;
    }
    if (m_playlistId < 0 || !inPool(trackId)) {
        setStatus(tr("\"%1\" is not in the chosen playlist: add it to the playlist first.").arg(qs(t->profile.title)));
        return;
    }
    m_forcedNext = trackId;
    // Asking for a song hands the decks to the AI.
    if (!m_autoPlay) {
        setAutoPlay(true);
    }
    const NowPlaying np = nowPlaying();
    if (np.valid && np.playing) {
        requestMix(length);
        setStatus(tr("Requested \"%1\": the AI will blend it in next.").arg(qs(t->profile.title)));
    } else {
        setStatus(tr("Requested \"%1\": the AI will start it.").arg(qs(t->profile.title)));
    }
}

int SmartDjController::analyzeWholeLibrary() {
    const auto pManager = m_pCoreServices->getTrackCollectionManager();
    if (!pManager || !pManager->internalCollection()) {
        return 0;
    }
    QSqlQuery query(pManager->internalCollection()->database());
    if (!query.exec(QStringLiteral(
                "SELECT id FROM library WHERE mixxx_deleted = 0 AND (bpm IS NULL OR bpm = 0 OR id NOT IN (SELECT track_id FROM cues WHERE type = 1 AND hotcue = 1))"))) {
        return 0;
    }
    QList<AnalyzerScheduledTrack> tracks;
    while (query.next()) {
        tracks.append(AnalyzerScheduledTrack(TrackId(query.value(0))));
    }
    if (!tracks.isEmpty()) {
        emit m_pCoreServices->getLibrary()->analyzeTracks(tracks);
    }
    setStatus(tr("Analyzing %1 songs in the background (BPM, key, cues). This takes a while.").arg(tracks.size()));
    return static_cast<int>(tracks.size());
}

QString SmartDjController::agentBackendName() const {
    return m_intentModel ? tr("neural model") : tr("keyword rules");
}

// ------------------------------------------------------------------- stems
bool SmartDjController::deckHasStems(int deck) const {
    return ctl(PlayerManager::groupForDeck(deck), "stem_count") >= 4.0;
}

bool SmartDjController::stemMuted(int deck, int stem) const {
    const QString ch = PlayerManager::groupForDeck(deck);
    const QString g = ch.chopped(1) + QStringLiteral("_Stem") + QChar('0' + stem) + QChar(']');
    return ctl(g, "volume") < 0.5;
}

void SmartDjController::setStemMuted(int deck, int stem, bool muted) {
    setStem(PlayerManager::groupForDeck(deck), stem, muted ? 0.0 : 1.0);
}
