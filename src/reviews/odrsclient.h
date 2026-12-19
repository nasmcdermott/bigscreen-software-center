/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>

/*
    OdrsClient — M3.5 reviews/ratings (docs/M3_PLAN.md task 5).

    Read-only ODRS v1 client (odrs.gnome.org — the live host of the API
    family Discover's OdrsApi targets; the old odrs.opendesktop.org host no
    longer resolves). One GET for the star histogram
    (/1.0/reviews/api/ratings/<app_id>) and one POST for the review list
    (/1.0/reviews/api/fetch) per app. "Write review" is deferred per plan.

    Offline-degrades: responses are cached in
    QStandardPaths::CacheLocation/odrs/<appid>.json (24 h TTL); when the
    network is down the cache is served with stale=true, and with no cache
    the client reports unavailable instead of inventing data.
*/
class OdrsClient : public QObject
{
    Q_OBJECT
    // state of the last fetch: "idle" | "loading" | "ok" | "stale" | "unavailable"
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantList reviews READ reviews NOTIFY reviewsChanged)
    Q_PROPERTY(QVariantMap ratings READ ratings NOTIFY ratingsChanged)
    // the appid the current data belongs to (identity anchor)
    Q_PROPERTY(QString appId READ appId NOTIFY appIdChanged)
    // service root — injectable for tests (a local HTTP stub keeps the
    // client behavior deterministic without touching the network)
    Q_PROPERTY(QUrl baseUrl READ baseUrl WRITE setBaseUrl NOTIFY baseUrlChanged)

public:
    explicit OdrsClient(QObject *parent = nullptr);

    QString state() const { return m_state; }
    QVariantList reviews() const { return m_reviews; }
    QVariantMap ratings() const { return m_ratings; }
    QString appId() const { return m_appId; }
    QUrl baseUrl() const { return m_baseUrl; }
    void setBaseUrl(const QUrl &url) { m_baseUrl = url; Q_EMIT baseUrlChanged(); }

    // 24 h cache TTL (exposed for tests)
    static constexpr int cacheTtlSeconds() { return 24 * 3600; }

    Q_INVOKABLE void fetch(const QString &appId);

    // cache path seam for tests (SC_ODRS_CACHE_DIR overrides CacheLocation)
    static QString cacheDir();

private:
    void applyFetched(const QString &appId, const QVariantMap &ratings,
                      const QVariantList &reviews, bool fromCache);
    void loadCache(const QString &appId, bool allowStale);
    QString cacheFileFor(const QString &appId) const;

    QString m_state = QStringLiteral("idle");
    QVariantList m_reviews;
    QVariantMap m_ratings;
    QString m_appId;
    QUrl m_baseUrl = QUrl(QStringLiteral("https://odrs.gnome.org"));
    bool m_requestInFlight = false;

    Q_SIGNALS:
    void baseUrlChanged();
    void stateChanged();
    void reviewsChanged();
    void ratingsChanged();
    void appIdChanged();
};
