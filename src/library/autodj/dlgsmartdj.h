// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// The SmartDJ box on the right side of the main window: mood / energy / genre
// / stage / mix-length buttons, the DJ Agent chat, the next-song suggestions,
// library search and online search. Big touch targets, dark and high contrast.
#pragma once

#include <QButtonGroup>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QWidget>
#include <map>
#include <memory>

#include "library/autodj/smartdjonline.h"

class SmartDjController;

class DlgSmartDj : public QWidget {
    Q_OBJECT
  public:
    explicit DlgSmartDj(SmartDjController* pController, QWidget* pParent = nullptr);

    // Tab positions, also used by tests.
    enum Tab { kAgentTab = 0, kNextTab, kSearchTab, kOnlineTab };

    QTabWidget* tabs() const {
        return m_pTabs;
    }

  private slots:
    void refresh();
    void refreshPlan();
    void slotMoodClicked(int id);
    void slotGenreClicked(int id);
    void slotEnergyUp();
    void slotEnergyDown();
    void slotStageChanged(int index);
    void slotMixClicked(int id);
    void slotAutoPlayToggled(bool on);
    void slotLoadSelectedSuggestion();
    void slotSuggestionActivated(QListWidgetItem* pItem);
    void slotSearchTextChanged(const QString& text);
    void slotSearchActivated(QListWidgetItem* pItem);
    void slotOnlineSearch();
    void slotOnlineResults(const QString& query, const QList<OnlineResult>& results);
    void slotOnlineFailed(const QString& query, const QString& message);
    void slotOnlineActivated(QListWidgetItem* pItem);
    void slotAgentSend();

  private:
    void say(const QString& who, const QString& text);
    void loadTrack(int trackId);
    QPushButton* makeButton(const QString& text, bool checkable = true);

    SmartDjController* m_pController;

    QLabel* m_pAiStatus;
    QLabel* m_pNowPlaying;
    QLabel* m_pEnergy;
    QLabel* m_pPlan;
    QLabel* m_pFooter;
    QPushButton* m_pAutoPlay;
    QLabel* m_pEngineStatus;
    QButtonGroup* m_pMoodGroup;
    QButtonGroup* m_pMixGroup;
    std::map<int, QPushButton*> m_genreButtons;  // Genre enum value -> button
    QComboBox* m_pStage;
    QComboBox* m_pPlaylist;
    QPushButton* m_pTeach;
    QPushButton* m_pArc;
    QPushButton* m_pStemPad[2][4];   // per deck: Vocals, Drums, Bass, Melody
    QLabel* m_pStemInfo;
    QPushButton* m_pGood;
    QPushButton* m_pBad;
    QLabel* m_pLearnInfo;
    void refreshPlaylists();
    void slotPlaylistChanged(int index);
    void slotTeachToggled(bool on);
    QTabWidget* m_pTabs;

    QTextEdit* m_pAgentLog;
    QLineEdit* m_pAgentInput;
    QListWidget* m_pNextList;
    QLineEdit* m_pSearchInput;
    QListWidget* m_pSearchList;
    QLineEdit* m_pOnlineInput;
    QListWidget* m_pOnlineList;
    QLabel* m_pOnlineStatus;

    std::unique_ptr<OnlineSearch> m_pOnline;
    QTimer m_planTimer;
    int m_shownNowPlaying = -2;
};
