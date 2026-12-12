// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
#include "library/autodj/smartdjonline.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrlQuery>

#include "moc_smartdjonline.cpp"

// ------------------------------------------------------------------- iTunes

ITunesProvider::ITunesProvider(QString baseUrl, QString country)
        : m_baseUrl(std::move(baseUrl)),
          m_country(std::move(country)) {
}

QUrl ITunesProvider::searchUrl(const QString& query, int limit) const {
    QUrl url(m_baseUrl);
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("term"), query.trimmed());
    q.addQueryItem(QStringLiteral("media"), QStringLiteral("music"));
    q.addQueryItem(QStringLiteral("entity"), QStringLiteral("song"));
    q.addQueryItem(QStringLiteral("country"), m_country);
    q.addQueryItem(QStringLiteral("limit"), QString::number(qBound(1, limit, 50)));
    url.setQuery(q);
    return url;
}

QList<OnlineResult> ITunesProvider::parse(const QByteArray& body, QString* error) const {
    QList<OnlineResult> out;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) {
            *error = QStringLiteral("The service sent an answer I could not read.");
        }
        return out;
    }
    const QJsonValue results = doc.object().value(QStringLiteral("results"));
    if (!results.isArray()) {
        if (error) {
            *error = QStringLiteral("The service answer had no results list.");
        }
        return out;
    }
    for (const QJsonValue& v : results.toArray()) {
        const QJsonObject o = v.toObject();
        // Only songs: skip artists, albums and anything without a title.
        if (o.value(QStringLiteral("wrapperType")).toString() != QLatin1String("track") &&
                o.value(QStringLiteral("kind")).toString() != QLatin1String("song")) {
            continue;
        }
        OnlineResult r;
        r.provider = name();
        r.title = o.value(QStringLiteral("trackName")).toString();
        if (r.title.isEmpty()) {
            continue;
        }
        r.artist = o.value(QStringLiteral("artistName")).toString();
        r.album = o.value(QStringLiteral("collectionName")).toString();
        r.genre = o.value(QStringLiteral("primaryGenreName")).toString();
        r.link = o.value(QStringLiteral("trackViewUrl")).toString();
        r.artworkUrl = o.value(QStringLiteral("artworkUrl100")).toString();
        r.durationSeconds = qRound(o.value(QStringLiteral("trackTimeMillis")).toDouble() / 1000.0);
        out.append(r);
    }
    return out;
}

// ------------------------------------------------------------------- search

OnlineSearch::OnlineSearch(std::shared_ptr<OnlineProvider> provider, QObject* parent)
        : QObject(parent),
          m_pProvider(std::move(provider)) {
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, &OnlineSearch::slotTimeout);
}

void OnlineSearch::search(const QString& query, int limit) {
    // A newer search replaces the one in flight.
    if (m_pReply) {
        m_pReply->disconnect(this);
        m_pReply->abort();
        m_pReply->deleteLater();
        m_pReply.clear();
    }
    m_timeout.stop();
    m_query = query;
    ++m_serial;

    if (query.trimmed().isEmpty() || !m_pProvider) {
        emit failed(query, tr("Type a song name to search online."));
        return;
    }
    QNetworkRequest request(m_pProvider->searchUrl(query, limit));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("DJSharky"));
    m_pReply = m_network.get(request);
    connect(m_pReply, &QNetworkReply::finished, this, &OnlineSearch::slotFinished);
    m_timeout.start(m_timeoutMs);
}

void OnlineSearch::slotFinished() {
    m_timeout.stop();
    QNetworkReply* reply = m_pReply;
    if (!reply) {
        return;
    }
    m_pReply.clear();
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        emit failed(m_query,
                tr("Could not reach %1: %2").arg(m_pProvider->name(), reply->errorString()));
        return;
    }
    QString error;
    const QList<OnlineResult> results = m_pProvider->parse(reply->readAll(), &error);
    if (!error.isEmpty()) {
        emit failed(m_query, error);
        return;
    }
    emit resultsReady(m_query, results);
}

void OnlineSearch::slotTimeout() {
    if (!m_pReply) {
        return;
    }
    QNetworkReply* reply = m_pReply;
    m_pReply.clear();
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    emit failed(m_query, tr("%1 did not answer in time.").arg(m_pProvider->name()));
}
