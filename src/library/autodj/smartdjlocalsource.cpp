// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjlocalsource.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <map>

#include "analyzer/analyzersmartcues.h"
#include "track/cueinfo.h"
#include "track/trackid.h"
#include "util/logger.h"

namespace {

const mixxx::Logger kLogger("LocalLibraryTrackSource");

// The database stores cue types as numbers; keep our copy in sync.
static_assert(smartdj::kRawCueHotCue == static_cast<int>(mixxx::CueType::HotCue));
static_assert(smartdj::kRawCueIntro == static_cast<int>(mixxx::CueType::Intro));
static_assert(smartdj::kRawCueOutro == static_cast<int>(mixxx::CueType::Outro));

} // namespace

LocalLibraryTrackSource::LocalLibraryTrackSource(
        const QSqlDatabase& database, UserSettingsPointer pConfig)
        : m_database(database),
          m_pConfig(std::move(pConfig)) {
}

std::vector<smartdj::LibraryTrack> LocalLibraryTrackSource::loadTracks() {
    std::vector<smartdj::LibraryTrack> result;
    if (!m_database.isOpen()) {
        kLogger.warning() << "Database is not open";
        return result;
    }

    // --- cues, grouped by track
    std::map<int, std::vector<smartdj::RawCue>> cuesByTrack;
    {
        QSqlQuery query(m_database);
        if (!query.exec(QStringLiteral(
                    "SELECT track_id, type, position, length, hotcue, label FROM cues"))) {
            kLogger.warning() << "Cue query failed:" << query.lastError();
        } else {
            while (query.next()) {
                smartdj::RawCue cue;
                cue.type = query.value(1).toInt();
                cue.positionSamples = query.value(2).isNull() ? -1.0 : query.value(2).toDouble();
                cue.lengthSamples = query.value(3).isNull() ? 0.0 : query.value(3).toDouble();
                cue.hotcue = query.value(4).isNull() ? -1 : query.value(4).toInt();
                cue.label = query.value(5).toString().toStdString();
                cuesByTrack[query.value(0).toInt()].push_back(std::move(cue));
            }
        }
    }

    // --- tracks
    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral(
                "SELECT library.id, library.artist, library.title, library.genre, "
                "library.key, library.key_id, library.bpm, library.duration, "
                "library.samplerate, library.timesplayed, library.last_played_at, "
                "track_locations.location "
                "FROM library INNER JOIN track_locations "
                "ON library.location = track_locations.id "
                "WHERE library.mixxx_deleted = 0 "
                "AND track_locations.fs_deleted = 0 "
                "AND library.duration > 0 "
                "ORDER BY library.id"))) {
        kLogger.warning() << "Track query failed:" << query.lastError();
        return result;
    }

    static const std::vector<smartdj::RawCue> kNoCues;
    while (query.next()) {
        smartdj::RawTrackRow row;
        row.id = query.value(0).toInt();
        row.artist = query.value(1).toString().toStdString();
        row.title = query.value(2).toString().toStdString();
        row.genre = query.value(3).toString().toStdString();
        row.keyText = query.value(4).toString().toStdString();
        row.keyId = query.value(5).toInt();
        row.bpm = query.value(6).toDouble();
        row.durationSeconds = query.value(7).toDouble();
        row.sampleRate = query.value(8).toInt();
        row.timesPlayed = query.value(9).toInt();
        row.lastPlayedAt = query.value(10).toString().toStdString();
        row.location = query.value(11).toString().toStdString();

        const auto it = cuesByTrack.find(row.id);
        const std::vector<smartdj::RawCue>& cues = it != cuesByTrack.end() ? it->second : kNoCues;
        const double energy =
                AnalyzerSmartCues::storedEnergy(m_pConfig, TrackId(QVariant(row.id)));
        result.push_back(smartdj::makeLibraryTrack(row, cues, energy, name()));
    }
    return result;
}
