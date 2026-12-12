// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// ITrackSource for the local Mixxx library: reads the `library`,
// `track_locations` and `cues` tables read-only.
#pragma once

#include <QSqlDatabase>

#include "library/autodj/smartdjtracksource.h"
#include "preferences/usersettings.h"

class LocalLibraryTrackSource : public smartdj::ITrackSource {
  public:
    // `database` must be a connection that belongs to the thread calling
    // loadTracks() (use DbConnectionPooled for worker threads).
    LocalLibraryTrackSource(const QSqlDatabase& database, UserSettingsPointer pConfig);

    std::string name() const override {
        return "Local library";
    }

    // Tracks that are not deleted from the library and whose file exists, with
    // a known duration. Tracks without BPM are included (the recommender skips
    // them); an empty vector means the library is empty or the query failed.
    std::vector<smartdj::LibraryTrack> loadTracks() override;

  private:
    QSqlDatabase m_database;
    UserSettingsPointer m_pConfig;
};
