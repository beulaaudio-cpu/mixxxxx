// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/dlgsmartdj.h"

#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <functional>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

#include "library/autodj/smartdjagent.h"
#include "library/autodj/smartdjcontroller.h"
#include "moc_dlgsmartdj.cpp"

namespace {

using smartdj::Genre;
using smartdj::Mood;

const char* const kStyle = R"(
DlgSmartDj, QWidget#SmartDjRoot { background: #0b0b0b; color: #e4e4e4; }
QLabel { color: #e4e4e4; }
QLabel#Title { font-size: 18px; font-weight: bold; color: #ffffff; }
QLabel#Dim { color: #8a8a8a; font-size: 11px; }
QLabel#Plan { color: #b5d9f5; font-size: 12px; }
QLabel#Section { color: #1f8fe0; font-size: 11px; font-weight: bold; }
QPushButton { background: #151a21; color: #cfcfcf; border: 1px solid #2a2a2a; border-radius: 3px;
              padding: 6px 4px; min-height: 26px; font-weight: bold; }
QPushButton:hover { border-color: #1f8fe0; }
QPushButton:checked { background: #1f8fe0; color: #ffffff; border-color: #3aa5f2; }
QPushButton:pressed { background: #176aa6; }
QLineEdit, QComboBox { background: #111111; color: #ffffff; border: 1px solid #2a2a2a; border-radius: 3px;
                       padding: 6px; min-height: 24px; selection-background-color: #1a5fb4; }
QLineEdit:focus { border-color: #1f8fe0; }
QListWidget, QTextEdit { background: #060606; color: #e4e4e4; border: 1px solid #1e1e1e;
                         alternate-background-color: #0d0d0d; selection-background-color: #1a5fb4; }
QListWidget::item { padding: 5px 4px; border-bottom: 1px solid #141414; }
QTabWidget::pane { border: 1px solid #1e1e1e; }
QTabBar::tab { background: #101010; color: #9a9a9a; padding: 7px 10px; border: 1px solid #1e1e1e; font-weight: bold; }
QTabBar::tab:selected { background: #1f8fe0; color: #ffffff; }
)";

// A list whose items can be dragged out as plain text (the song name).
class DragList : public QListWidget {
  public:
    using QListWidget::QListWidget;

  protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
        auto* mime = new QMimeData();
        if (!items.isEmpty()) {
            mime->setText(items.first()->data(Qt::UserRole + 1).toString());
        }
        return mime;
    }
};

// Accepts a dropped song name and hands it to the callback.
class DropZone : public QLabel {
  public:
    DropZone(const QString& text, std::function<void(const QString&)> onDrop)
            : QLabel(text),
              m_onDrop(std::move(onDrop)) {
        setAcceptDrops(true);
        setAlignment(Qt::AlignCenter);
        setWordWrap(true);
        setMinimumHeight(54);
        setStyleSheet(QStringLiteral("QLabel { border: 2px dashed #1f8fe0; border-radius: 4px; color: #b5d9f5; font-weight: bold; padding: 6px; }"));
    }

  protected:
    void dragEnterEvent(QDragEnterEvent* e) override {
        if (e->mimeData()->hasText()) {
            e->acceptProposedAction();
        }
    }
    void dropEvent(QDropEvent* e) override {
        if (e->mimeData()->hasText()) {
            m_onDrop(e->mimeData()->text());
            e->acceptProposedAction();
        }
    }

  private:
    std::function<void(const QString&)> m_onDrop;
};

struct GenreButton {
    Genre genre;
    const char* text;
};
const GenreButton kGenres[] = {
        {Genre::Kuthu, "Kuthu"},
        {Genre::TamilBeat, "Tamil Beat"},
        {Genre::Gaana, "Gaana"},
        {Genre::Folk, "Folk"},
        {Genre::Melody, "Melody"},
        {Genre::Retro, "Retro"},
        {Genre::Remix, "Remix"},
};

QString minutes(int seconds) {
    return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QLabel* section(const QString& text) {
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("Section"));
    return l;
}

} // namespace

QPushButton* DlgSmartDj::makeButton(const QString& text, bool checkable) {
    auto* b = new QPushButton(text);
    b->setCheckable(checkable);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

DlgSmartDj::DlgSmartDj(SmartDjController* pController, QWidget* pParent)
        : QWidget(pParent),
          m_pController(pController),
          m_pOnline(std::make_unique<OnlineSearch>(std::make_shared<ITunesProvider>())) {
    setObjectName(QStringLiteral("SmartDjRoot"));
    setStyleSheet(QString::fromUtf8(kStyle));
    setMinimumWidth(360);

    // The whole panel scrolls when the window is small, so the lists never get squeezed.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget();
    content->setObjectName(QStringLiteral("SmartDjRoot"));
    scroll->setWidget(content);
    outer->addWidget(scroll);
    auto* root = new QVBoxLayout(content);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // ---- header
    auto* title = new QLabel(tr("SmartDJ  ·  AI DJ Agent"));
    title->setObjectName(QStringLiteral("Title"));
    root->addWidget(title);
    m_pAiStatus = new QLabel();
    m_pAiStatus->setObjectName(QStringLiteral("Dim"));
    root->addWidget(m_pAiStatus);
    m_pNowPlaying = new QLabel();
    m_pNowPlaying->setWordWrap(true);
    root->addWidget(m_pNowPlaying);

    // The AI only works inside one playlist the DJ picks.
    {
        auto* row = new QHBoxLayout();
        auto* label = new QLabel(tr("Playlist"));
        row->addWidget(label);
        m_pPlaylist = new QComboBox();
        m_pPlaylist->setToolTip(tr("The AI only plays and mixes songs of this playlist"));
        row->addWidget(m_pPlaylist, 1);
        root->addLayout(row);
        refreshPlaylists();
        connect(m_pPlaylist, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DlgSmartDj::slotPlaylistChanged);
    }

    // The big switch: the AI takes over the decks (load, sync, faders, EQ, filter, cues).
    m_pAutoPlay = makeButton(tr("AI AUTO-PLAY  (AI controls the decks)"));
    m_pAutoPlay->setMinimumHeight(44);
    m_pAutoPlay->setStyleSheet(QStringLiteral("QPushButton { font-size: 14px; } QPushButton:checked { background: #e5282e; border-color: #ff6a6f; }"));
    root->addWidget(m_pAutoPlay);
    connect(m_pAutoPlay, &QPushButton::toggled, this, &DlgSmartDj::slotAutoPlayToggled);
    // Teach mode (the DJ mixes by hand and the AI copies the style) and the thumbs that train the AI.
    m_pTeach = makeButton(tr("TEACH MODE  (learn from my own mixing)"));
    m_pTeach->setToolTip(tr("Mix by hand: every transition you do is recorded and the AI copies your style on similar songs"));
    root->addWidget(m_pTeach);
    connect(m_pTeach, &QPushButton::toggled, this, &DlgSmartDj::slotTeachToggled);
    m_pArc = makeButton(tr("ENERGY ARC  (warm-up, build, peak, cool-down)"));
    m_pArc->setToolTip(tr("After every mix the AI moves the mood along a set that builds up, peaks and cools down"));
    root->addWidget(m_pArc);
    connect(m_pArc, &QPushButton::toggled, this, [this](bool on) { m_pController->setEnergyArc(on); });
    {
        auto* row = new QHBoxLayout();
        m_pGood = makeButton(tr("Good mix"));
        m_pBad = makeButton(tr("Bad mix"));
        m_pGood->setCheckable(false);
        m_pBad->setCheckable(false);
        row->addWidget(m_pGood);
        row->addWidget(m_pBad);
        root->addLayout(row);
        connect(m_pGood, &QPushButton::clicked, this, [this]() { m_pController->rateLastMix(true); });
        connect(m_pBad, &QPushButton::clicked, this, [this]() { m_pController->rateLastMix(false); });
    }
    // Stem pads like Serato Stems: mute the vocals, drums, bass or melody of a deck.
    m_pStemInfo = new QLabel(tr("STEMS (press to mute a part; works on songs split into stems)"));
    m_pStemInfo->setObjectName(QStringLiteral("Plan"));
    m_pStemInfo->setWordWrap(true);
    root->addWidget(m_pStemInfo);
    {
        static const char* kNames[4] = {"Vocals", "Drums", "Bass", "Melody"};
        static const int kStemIndex[4] = {4, 1, 2, 3};
        for (int d = 0; d < 2; ++d) {
            auto* row = new QHBoxLayout();
            row->addWidget(new QLabel(tr("Deck %1").arg(d + 1)));
            for (int k = 0; k < 4; ++k) {
                QPushButton* b = makeButton(tr(kNames[k]));
                b->setEnabled(false);
                b->setStyleSheet(QStringLiteral("QPushButton:checked { background: #e5282e; border-color: #ff6a6f; }"));
                m_pStemPad[d][k] = b;
                row->addWidget(b);
                connect(b, &QPushButton::toggled, this, [this, d, k]() {
                    m_pController->setStemMuted(d, kStemIndex[k], m_pStemPad[d][k]->isChecked());
                });
            }
            root->addLayout(row);
        }
    }
    m_pLearnInfo = new QLabel();
    m_pLearnInfo->setWordWrap(true);
    root->addWidget(m_pLearnInfo);
    m_pEngineStatus = new QLabel(m_pController->engineStatus());
    m_pEngineStatus->setObjectName(QStringLiteral("Plan"));
    m_pEngineStatus->setWordWrap(true);
    root->addWidget(m_pEngineStatus);
    connect(m_pController, &SmartDjController::engineChanged, this, [this]() {
        m_pEngineStatus->setText(m_pController->engineStatus());
    });

    // ---- mood
    root->addWidget(section(tr("MOOD OF THE FLOOR")));
    auto* moodRow = new QHBoxLayout();
    m_pMoodGroup = new QButtonGroup(this);
    m_pMoodGroup->setExclusive(true);
    const char* moodTexts[] = {"Warm-up", "Build", "Peak", "Cool-down"};
    for (int i = 0; i < smartdj::kMoodCount; ++i) {
        QPushButton* b = makeButton(tr(moodTexts[i]));
        m_pMoodGroup->addButton(b, i);
        moodRow->addWidget(b);
    }
    root->addLayout(moodRow);
    connect(m_pMoodGroup, &QButtonGroup::idClicked, this, &DlgSmartDj::slotMoodClicked);

    // ---- energy and stage
    auto* energyRow = new QHBoxLayout();
    QPushButton* down = makeButton(QStringLiteral("−  Energy"), false);
    QPushButton* up = makeButton(QStringLiteral("Energy  +"), false);
    m_pEnergy = new QLabel();
    m_pEnergy->setAlignment(Qt::AlignCenter);
    energyRow->addWidget(down);
    energyRow->addWidget(m_pEnergy, 1);
    energyRow->addWidget(up);
    root->addLayout(energyRow);
    connect(down, &QPushButton::clicked, this, &DlgSmartDj::slotEnergyDown);
    connect(up, &QPushButton::clicked, this, &DlgSmartDj::slotEnergyUp);

    auto* stageRow = new QHBoxLayout();
    stageRow->addWidget(new QLabel(tr("Stage")));
    m_pStage = new QComboBox();
    for (int i = 0; i < smartdj::kStageCount; ++i) {
        m_pStage->addItem(QString::fromLatin1(smartdj::stageName(static_cast<smartdj::Stage>(i))));
    }
    stageRow->addWidget(m_pStage, 1);
    root->addLayout(stageRow);
    connect(m_pStage, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &DlgSmartDj::slotStageChanged);

    // ---- genres
    root->addWidget(section(tr("GENRE (none selected = all)")));
    auto* genreGrid = new QGridLayout();
    auto* genreGroup = new QButtonGroup(this);
    genreGroup->setExclusive(false);
    int n = 0;
    for (const GenreButton& g : kGenres) {
        QPushButton* b = makeButton(tr(g.text));
        genreGroup->addButton(b, static_cast<int>(g.genre));
        m_genreButtons[static_cast<int>(g.genre)] = b;
        genreGrid->addWidget(b, n / 4, n % 4);
        ++n;
    }
    root->addLayout(genreGrid);
    connect(genreGroup, &QButtonGroup::idClicked, this, &DlgSmartDj::slotGenreClicked);

    // ---- mix length
    root->addWidget(section(tr("MIX")));
    auto* mixRow = new QHBoxLayout();
    m_pMixGroup = new QButtonGroup(this);
    m_pMixGroup->setExclusive(true);
    const char* mixTexts[] = {"Quick", "Medium", "Full"};
    for (int i = 0; i < 3; ++i) {
        QPushButton* b = makeButton(tr(mixTexts[i]));
        m_pMixGroup->addButton(b, i);
        mixRow->addWidget(b);
    }
    root->addLayout(mixRow);
    connect(m_pMixGroup, &QButtonGroup::idClicked, this, &DlgSmartDj::slotMixClicked);
    m_pPlan = new QLabel();
    m_pPlan->setObjectName(QStringLiteral("Plan"));
    m_pPlan->setWordWrap(true);
    root->addWidget(m_pPlan);

    // ---- tabs
    m_pTabs = new QTabWidget();
    m_pTabs->setMinimumHeight(340);
    root->addWidget(m_pTabs, 1);

    // Agent
    auto* agentPage = new QWidget();
    auto* agentLayout = new QVBoxLayout(agentPage);
    m_pAgentLog = new QTextEdit();
    m_pAgentLog->setReadOnly(true);
    m_pAgentInput = new QLineEdit();
    m_pAgentInput->setPlaceholderText(tr("Tell the agent: peak, kuthu, next song, play vaathi coming…"));
    agentLayout->addWidget(m_pAgentLog, 1);
    agentLayout->addWidget(m_pAgentInput);
    m_pTabs->addTab(agentPage, tr("Agent"));
    connect(m_pAgentInput, &QLineEdit::returnPressed, this, &DlgSmartDj::slotAgentSend);

    // Next songs
    auto* nextPage = new QWidget();
    auto* nextLayout = new QVBoxLayout(nextPage);
    m_pNextList = new DragList();
    m_pNextList->setAlternatingRowColors(true);
    m_pNextList->setWordWrap(true);
    QPushButton* loadButton = makeButton(tr("Load selected to a free deck"), false);
    nextLayout->addWidget(m_pNextList, 1);
    nextLayout->addWidget(loadButton);
    m_pTabs->addTab(nextPage, tr("Next songs"));
    connect(loadButton, &QPushButton::clicked, this, &DlgSmartDj::slotLoadSelectedSuggestion);
    connect(m_pNextList, &QListWidget::itemActivated, this, &DlgSmartDj::slotSuggestionActivated);

    // Library search
    auto* searchPage = new QWidget();
    auto* searchLayout = new QVBoxLayout(searchPage);
    m_pSearchInput = new QLineEdit();
    m_pSearchInput->setPlaceholderText(tr("Song or artist (Vaathi = Vathi, Koothu = Kuthu)"));
    m_pSearchList = new DragList();
    m_pSearchList->setAlternatingRowColors(true);
    searchLayout->addWidget(m_pSearchInput);
    searchLayout->addWidget(m_pSearchList, 1);
    auto* searchHint = new QLabel(tr("Double-click a song to load it to a free deck."));
    searchHint->setObjectName(QStringLiteral("Dim"));
    searchLayout->addWidget(searchHint);
    m_pTabs->addTab(searchPage, tr("Search"));
    connect(m_pSearchInput, &QLineEdit::textChanged, this, &DlgSmartDj::slotSearchTextChanged);
    connect(m_pSearchList, &QListWidget::itemActivated, this, &DlgSmartDj::slotSearchActivated);

    // Online search
    auto* onlinePage = new QWidget();
    auto* onlineLayout = new QVBoxLayout(onlinePage);
    auto* onlineRow = new QHBoxLayout();
    m_pOnlineInput = new QLineEdit();
    m_pOnlineInput->setPlaceholderText(tr("Search iTunes / Apple Music…"));
    QPushButton* onlineGo = makeButton(tr("Search"), false);
    onlineRow->addWidget(m_pOnlineInput, 1);
    onlineRow->addWidget(onlineGo);
    m_pOnlineList = new DragList();
    m_pOnlineList->setAlternatingRowColors(true);
    m_pOnlineList->setWordWrap(true);
    m_pOnlineStatus = new QLabel(tr("Search only: nothing is downloaded. Double-click to open a song in the "
                                    "service. More services (Spotify, SoundCloud) need your own API key "
                                    "and are not connected yet."));
    m_pOnlineStatus->setObjectName(QStringLiteral("Dim"));
    m_pOnlineStatus->setWordWrap(true);
    onlineLayout->addLayout(onlineRow);
    onlineLayout->addWidget(m_pOnlineList, 1);
    onlineLayout->addWidget(m_pOnlineStatus);
    m_pTabs->addTab(onlinePage, tr("Online"));
    connect(m_pOnlineInput, &QLineEdit::returnPressed, this, &DlgSmartDj::slotOnlineSearch);
    connect(onlineGo, &QPushButton::clicked, this, &DlgSmartDj::slotOnlineSearch);
    connect(m_pOnlineList, &QListWidget::itemActivated, this, &DlgSmartDj::slotOnlineActivated);
    connect(m_pOnline.get(), &OnlineSearch::resultsReady, this, &DlgSmartDj::slotOnlineResults);
    connect(m_pOnline.get(), &OnlineSearch::failed, this, &DlgSmartDj::slotOnlineFailed);

    for (QListWidget* l : {m_pNextList, m_pSearchList, m_pOnlineList}) {
        l->setDragEnabled(true);
        l->setDragDropMode(QAbstractItemView::DragOnly);
    }
    // Drop a song (from Search, Online or Next songs) here: the AI switches on and mixes it in next.
    auto* dropZone = new DropZone(tr("Drop a song here to REQUEST it (AI mixes it in next)"),
            [this](const QString& text) {
                const QList<LibraryHit> hits = m_pController->searchLibrary(text, 1);
                if (hits.isEmpty()) {
                    m_pFooter->setText(tr("\"%1\" is not in your library, so I cannot play it.").arg(text));
                } else {
                    m_pController->requestSong(hits.first().trackId);
                }
            });
    root->addWidget(dropZone);
    QPushButton* analyzeButton = makeButton(tr("Analyze whole library (BPM, key, cues)"), false);
    root->addWidget(analyzeButton);
    connect(analyzeButton, &QPushButton::clicked, this, [this]() {
        const int n = m_pController->analyzeWholeLibrary();
        m_pFooter->setText(tr("Queued %1 songs for analysis.").arg(n));
    });

    m_pFooter = new QLabel();
    m_pFooter->setObjectName(QStringLiteral("Dim"));
    m_pFooter->setWordWrap(true);
    root->addWidget(m_pFooter);

    // ---- wiring to the controller
    connect(m_pController, &SmartDjController::stateChanged, this, &DlgSmartDj::refresh);
    connect(m_pController, &SmartDjController::nowPlayingChanged, this, &DlgSmartDj::refresh);
    m_planTimer.setInterval(2000);
    connect(&m_planTimer, &QTimer::timeout, this, &DlgSmartDj::refreshPlan);
    m_planTimer.start();

    say(tr("Agent"),
            tr("Hi! I am your DJ agent (%1). I understand English, Tanglish and Tamil. Type \"help\" to see "
               "what I can do.").arg(m_pController->agentBackendName()));
    refresh();
}

// ------------------------------------------------------------------- refresh

void DlgSmartDj::refresh() {
    {
        static const int kStemIndex[4] = {4, 1, 2, 3};
        for (int d = 0; d < 2; ++d) {
            const bool has = m_pController->deckHasStems(d);
            for (int k = 0; k < 4; ++k) {
                QPushButton* b = m_pStemPad[d][k];
                b->setEnabled(has);
                const QSignalBlocker blocker(b); // show the real state, do not send it back
                b->setChecked(has && m_pController->stemMuted(d, kStemIndex[k]));
            }
        }
    }
    m_pLearnInfo->setText(tr("Taught mixes: %1   Ratings learned from: %2%3")
                                  .arg(m_pController->taughtCount())
                                  .arg(m_pController->policyUpdates())
                                  .arg(m_pController->lastMixText().isEmpty()
                                                  ? QString()
                                                  : tr("   Last AI mix: %1").arg(m_pController->lastMixText())));
    // playlists the DJ made meanwhile (not while the list is open)
    if (!m_pPlaylist->view()->isVisible() &&
            m_pController->playlists().size() != m_pPlaylist->count() - 1) {
        refreshPlaylists();
    }
    const smartdj::FloorModel& floor = m_pController->floor();

    m_pAiStatus->setText(m_pController->aiStatusText() + QStringLiteral("   ·   ") +
            tr("%1 songs in library").arg(m_pController->libraryCount()));

    const int mood = static_cast<int>(floor.mood());
    if (QAbstractButton* b = m_pMoodGroup->button(mood)) {
        b->setChecked(true);
    }
    for (auto& [genre, button] : m_genreButtons) {
        button->setChecked(!floor.allowedGenres().empty() &&
                floor.allowedGenres().count(static_cast<Genre>(genre)) > 0);
    }
    const double nudge = floor.nudge();
    m_pEnergy->setText(tr("Energy goal %1 %2")
                               .arg(QString::number(qRound(floor.goalEnergy() * 100)) + QLatin1Char('%'),
                                       nudge > 0 ? tr("(up)") : nudge < 0 ? tr("(down)") : QString()));
    {
        const QSignalBlocker blocker(m_pStage);
        m_pStage->setCurrentIndex(static_cast<int>(m_pController->stage()));
    }
    if (QAbstractButton* b = m_pMixGroup->button(static_cast<int>(m_pController->mixLength()))) {
        b->setChecked(true);
    }

    const NowPlaying np = m_pController->nowPlaying();
    if (np.valid) {
        m_pNowPlaying->setText(tr("%1: %2 – %3")
                                       .arg(np.playing ? tr("Playing") : tr("Loaded"),
                                               np.title.isEmpty() ? tr("(untitled)") : np.title,
                                               np.artist));
    } else {
        m_pNowPlaying->setText(tr("Nothing loaded. Load a song, then I will suggest the next one."));
    }

    // Next songs
    m_pNextList->clear();
    for (const smartdj::Suggestion& s : m_pController->suggestions()) {
        const smartdj::LibraryTrack* t = m_pController->trackById(s.trackId);
        if (!t) {
            continue;
        }
        const QString text = QStringLiteral("%1 – %2\n%3\n%4")
                                     .arg(QString::fromStdString(t->profile.title),
                                             QString::fromStdString(t->profile.artist),
                                             m_pController->detailsText(*t),
                                             QString::fromStdString(s.reason));
        auto* item = new QListWidgetItem(text, m_pNextList);
        item->setData(Qt::UserRole, s.trackId);
        item->setData(Qt::UserRole + 1, QString::fromStdString(t->profile.title + " " + t->profile.artist));
    }
    if (m_pNextList->count() == 0) {
        auto* item = new QListWidgetItem(
                tr("No suggestion yet. Analyze more songs (load them in a deck), or clear the genre filter."),
                m_pNextList);
        item->setFlags(Qt::NoItemFlags);
    }

    // keep the search list in step with a changed library
    slotSearchTextChanged(m_pSearchInput->text());
    refreshPlan();
}

void DlgSmartDj::refreshPlan() {
    m_pPlan->setText(m_pController->planText());
}

// -------------------------------------------------------------------- buttons

void DlgSmartDj::slotMoodClicked(int id) {
    m_pController->floor().setMood(static_cast<Mood>(id));
    emit m_pController->stateChanged();
}

void DlgSmartDj::slotGenreClicked(int id) {
    m_pController->floor().toggleGenre(static_cast<Genre>(id));
    emit m_pController->stateChanged();
}

void DlgSmartDj::slotEnergyUp() {
    m_pController->floor().energyUp();
    emit m_pController->stateChanged();
}

void DlgSmartDj::slotEnergyDown() {
    m_pController->floor().energyDown();
    emit m_pController->stateChanged();
}

void DlgSmartDj::slotStageChanged(int index) {
    m_pController->setStage(static_cast<smartdj::Stage>(index));
}

void DlgSmartDj::slotMixClicked(int id) {
    // Quick / Medium / Full: blend into the best next song from wherever the song is now.
    m_pController->requestMix(static_cast<smartdj::MixLength>(id));
}

void DlgSmartDj::refreshPlaylists() {
    const QSignalBlocker blocker(m_pPlaylist);
    const int chosen = m_pController->playlistId();
    m_pPlaylist->clear();
    m_pPlaylist->addItem(tr("— choose a playlist —"), -1);
    int select = 0;
    for (const auto& p : m_pController->playlists()) {
        m_pPlaylist->addItem(p.second, p.first);
        if (p.first == chosen) {
            select = m_pPlaylist->count() - 1;
        }
    }
    m_pPlaylist->setCurrentIndex(select);
}

void DlgSmartDj::slotPlaylistChanged(int index) {
    m_pController->setPlaylist(m_pPlaylist->itemData(index).toInt());
    if (!m_pController->autoPlay()) {
        const QSignalBlocker blocker(m_pAutoPlay);
        m_pAutoPlay->setChecked(false);
    }
}

void DlgSmartDj::slotTeachToggled(bool on) {
    if (on && m_pController->autoPlay()) { // the AI and the DJ cannot both mix
        m_pController->setAutoPlay(false);
        const QSignalBlocker blocker(m_pAutoPlay);
        m_pAutoPlay->setChecked(false);
    }
    m_pController->setTeachMode(on);
}

void DlgSmartDj::slotAutoPlayToggled(bool on) {
    if (on && m_pController->teachMode()) {
        const QSignalBlocker blocker(m_pTeach);
        m_pTeach->setChecked(false);
        m_pController->setTeachMode(false);
    }
    m_pController->setAutoPlay(on);
    if (on && !m_pController->autoPlay()) { // refused: no playlist
        const QSignalBlocker blocker(m_pAutoPlay);
        m_pAutoPlay->setChecked(false);
    }
}

// --------------------------------------------------------------------- decks

void DlgSmartDj::loadTrack(int trackId) {
    const QString group = m_pController->loadToFreeDeck(trackId);
    const smartdj::LibraryTrack* t = m_pController->trackById(trackId);
    if (group.isEmpty()) {
        m_pFooter->setText(tr("No free deck: stop one of the two decks first."));
    } else {
        m_pFooter->setText(tr("Loaded \"%1\" to %2.")
                                   .arg(t ? QString::fromStdString(t->profile.title) : QString(), group));
    }
}

void DlgSmartDj::slotLoadSelectedSuggestion() {
    if (QListWidgetItem* item = m_pNextList->currentItem()) {
        const QVariant id = item->data(Qt::UserRole);
        if (id.isValid()) {
            loadTrack(id.toInt());
        }
    }
}

void DlgSmartDj::slotSuggestionActivated(QListWidgetItem* pItem) {
    const QVariant id = pItem->data(Qt::UserRole);
    if (id.isValid()) {
        loadTrack(id.toInt());
    }
}

// -------------------------------------------------------------------- search

void DlgSmartDj::slotSearchTextChanged(const QString& text) {
    m_pSearchList->clear();
    if (text.trimmed().isEmpty()) {
        return;
    }
    const QList<LibraryHit> hits = m_pController->searchLibrary(text, 20);
    for (const LibraryHit& h : hits) {
        const smartdj::LibraryTrack* t = m_pController->trackById(h.trackId);
        auto* item = new QListWidgetItem(
                QStringLiteral("%1 – %2\n%3")
                        .arg(h.title, h.artist, t ? m_pController->detailsText(*t) : QString()),
                m_pSearchList);
        item->setData(Qt::UserRole, h.trackId);
        item->setData(Qt::UserRole + 1, QString(h.title + QLatin1Char(' ') + h.artist));
    }
    if (hits.isEmpty()) {
        auto* item = new QListWidgetItem(tr("No match in your library. Try the Online tab."), m_pSearchList);
        item->setFlags(Qt::NoItemFlags);
    }
}

void DlgSmartDj::slotSearchActivated(QListWidgetItem* pItem) {
    const QVariant id = pItem->data(Qt::UserRole);
    if (id.isValid()) {
        m_pController->requestSong(id.toInt());
    }
}

// -------------------------------------------------------------------- online

void DlgSmartDj::slotOnlineSearch() {
    const QString q = m_pOnlineInput->text().trimmed();
    if (q.isEmpty()) {
        return;
    }
    m_pOnlineList->clear();
    m_pOnlineStatus->setText(tr("Searching %1…").arg(m_pOnline->provider()->name()));
    m_pOnline->search(q);
}

void DlgSmartDj::slotOnlineResults(const QString& query, const QList<OnlineResult>& results) {
    Q_UNUSED(query);
    m_pOnlineList->clear();
    for (const OnlineResult& r : results) {
        // Is it already in the DJ's library? A search for its title and artist finds it if so.
        const bool owned = !m_pController->searchLibrary(r.title + QLatin1Char(' ') + r.artist, 1).isEmpty();
        QString line = QStringLiteral("%1 – %2").arg(r.title, r.artist);
        QStringList details;
        if (!r.album.isEmpty()) {
            details << r.album;
        }
        if (r.durationSeconds > 0) {
            details << minutes(r.durationSeconds);
        }
        if (!r.genre.isEmpty()) {
            details << r.genre;
        }
        line += QStringLiteral("\n") + details.join(QStringLiteral("  ·  "));
        if (owned) {
            line += tr("\n✓ already in your library");
        }
        auto* item = new QListWidgetItem(line, m_pOnlineList);
        item->setData(Qt::UserRole, r.link);
        item->setData(Qt::UserRole + 1, QString(r.title + QLatin1Char(' ') + r.artist));
    }
    m_pOnlineStatus->setText(results.isEmpty()
                    ? tr("Nothing found online for that. Try another spelling.")
                    : tr("%1 songs. Double-click to open one in the service (nothing is downloaded).")
                              .arg(results.size()));
}

void DlgSmartDj::slotOnlineFailed(const QString& query, const QString& message) {
    Q_UNUSED(query);
    m_pOnlineList->clear();
    m_pOnlineStatus->setText(message);
}

void DlgSmartDj::slotOnlineActivated(QListWidgetItem* pItem) {
    // If you own the song, the AI requests your copy; otherwise open it in the service.
    const QList<LibraryHit> own = m_pController->searchLibrary(pItem->data(Qt::UserRole + 1).toString(), 1);
    if (!own.isEmpty()) {
        m_pController->requestSong(own.first().trackId);
        return;
    }
    const QString link = pItem->data(Qt::UserRole).toString();
    if (!link.isEmpty()) {
        QDesktopServices::openUrl(QUrl(link));
    }
}

// --------------------------------------------------------------------- agent

void DlgSmartDj::say(const QString& who, const QString& text) {
    m_pAgentLog->append(QStringLiteral("<b style='color:%1'>%2</b>  %3")
                                .arg(who == tr("You") ? QStringLiteral("#8a8a8a") : QStringLiteral("#1f8fe0"),
                                        who.toHtmlEscaped(),
                                        text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
}

void DlgSmartDj::slotAgentSend() {
    const QString text = m_pAgentInput->text().trimmed();
    if (text.isEmpty()) {
        return;
    }
    m_pAgentInput->clear();
    say(tr("You"), text);

    QString tab;
    QString query;
    const QStringList replies = m_pController->handleAgentText(text, &tab, &query);
    say(tr("Agent"), replies.isEmpty() ? tr("Say something like: peak, kuthu, next song.") : replies.join(QLatin1Char('\n')));

    if (tab == QLatin1String("next")) {
        m_pTabs->setCurrentIndex(kNextTab);
    } else if (tab == QLatin1String("search")) {
        m_pTabs->setCurrentIndex(kSearchTab);
        m_pSearchInput->setText(query);
    }
}
