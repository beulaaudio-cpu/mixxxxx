// DJSharky - AI Automated DJ Software (a fork of Mixxx)
// Developer: Sanjay C
// AI-assisted code (Claude).
// Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
//
// Online song search. It only FINDS songs on music services (title, artist,
// album, length, a link): it never downloads or plays them, because Mixxx can
// only play files and services do not allow ripping. The DJ opens the link in
// the service, or buys/imports the file and it appears in the library.
//
// Providers: iTunes/Apple Music search (free, no key). More providers
// (Spotify, SoundCloud ...) need the DJ's own API key and plug into the same
// OnlineProvider interface.
#pragma once

#include <QByteArray>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <memory>

struct OnlineResult {
    QString provider;
    QString title;
    QString artist;
    QString album;
    QString genre;
    QString link;        // page to open in the browser
    QString artworkUrl;
    int durationSeconds = 0;
};
Q_DECLARE_METATYPE(OnlineResult)

class OnlineProvider {
  public:
    virtual ~OnlineProvider() = default;
    virtual QString name() const = 0;
    // True if the provider needs an API key from the DJ before it works.
    virtual bool needsKey() const {
        return false;
    }
    virtual QUrl searchUrl(const QString& query, int limit) const = 0;
    // Parses a response. Returns an empty list and fills `error` for anything
    // that is not valid JSON of the expected shape.
    virtual QList<OnlineResult> parse(const QByteArray& body, QString* error) const = 0;
};

class ITunesProvider : public OnlineProvider {
  public:
    // `baseUrl` is only changed in tests.
    explicit ITunesProvider(QString baseUrl = QStringLiteral("https://itunes.apple.com/search"),
            QString country = QStringLiteral("IN"));
    QString name() const override {
        return QStringLiteral("iTunes / Apple Music");
    }
    QUrl searchUrl(const QString& query, int limit) const override;
    QList<OnlineResult> parse(const QByteArray& body, QString* error) const override;

  private:
    QString m_baseUrl;
    QString m_country;
};

// Runs one search at a time; a newer search replaces an older one (the old
// answer is ignored). Emits exactly one of resultsReady / failed per search.
class OnlineSearch : public QObject {
    Q_OBJECT
  public:
    explicit OnlineSearch(std::shared_ptr<OnlineProvider> provider, QObject* parent = nullptr);

    static constexpr int kTimeoutMs = 10000;
    // Tests use a short timeout.
    void setTimeoutMs(int ms) {
        m_timeoutMs = ms;
    }
    static constexpr int kDefaultLimit = 15;

    OnlineProvider* provider() const {
        return m_pProvider.get();
    }
    void search(const QString& query, int limit = kDefaultLimit);
    bool isBusy() const {
        return !m_pReply.isNull();
    }

  signals:
    void resultsReady(const QString& query, const QList<OnlineResult>& results);
    void failed(const QString& query, const QString& message);

  private slots:
    void slotFinished();
    void slotTimeout();

  private:
    std::shared_ptr<OnlineProvider> m_pProvider;
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_pReply;
    QTimer m_timeout;
    QString m_query;
    quint64 m_serial = 0;
    int m_timeoutMs = kTimeoutMs;
};
