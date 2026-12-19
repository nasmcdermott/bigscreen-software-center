/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "odrsclient.h"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QUrl>
#include <QNetworkReply>

using namespace Qt::Literals::StringLiterals;

namespace
{
constexpr int kCacheTtlSeconds = 24 * 3600;
// limit=0 is "unlimited" per the API; keep the payload sane for a TV page
constexpr int kReviewLimit = 25;

QUrl ratingsUrl(const QUrl &base, const QString &appId)
{
    return base.resolved(QUrl(QStringLiteral("/1.0/reviews/api/ratings/%1")
                                  .arg(QUrl::toPercentEncoding(appId))));
}

QUrl fetchUrl(const QUrl &base)
{
    return base.resolved(QUrl(QStringLiteral("/1.0/reviews/api/fetch")));
}

QByteArray fetchBody(const QString &appId)
{
    // user_hash: the API requires the field but treats it as an opaque
    // reviewer identity for fetches; a constant anonymous hash (sha1 of
    // empty, from the upstream API docs) keeps this read-only and
    // privacy-free — no machine data leaves the device.
    QJsonObject body;
    body.insert("user_hash"_L1, QStringLiteral("da39a3ee5e6b4b0d3255bfef95601890afd80709"));
    body.insert("app_id"_L1, appId);
    body.insert("locale"_L1, QLocale().name());
    body.insert("distro"_L1, QStringLiteral("Fedora"));
    body.insert("version"_L1, QStringLiteral("unknown"));
    body.insert("limit"_L1, kReviewLimit);
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QVariantMap parseRatings(const QJsonObject &o)
{
    QVariantMap m;
    m.insert("total"_L1, (int)o.value("total"_L1).toDouble());
    m.insert("star0"_L1, (int)o.value("star0"_L1).toDouble());
    m.insert("star1"_L1, (int)o.value("star1"_L1).toDouble());
    m.insert("star2"_L1, (int)o.value("star2"_L1).toDouble());
    m.insert("star3"_L1, (int)o.value("star3"_L1).toDouble());
    m.insert("star4"_L1, (int)o.value("star4"_L1).toDouble());
    m.insert("star5"_L1, (int)o.value("star5"_L1).toDouble());
    return m;
}

QVariantList parseReviews(const QJsonArray &arr)
{
    QVariantList out;
    for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        // unrated apps come back as a stub entry ({app_id, score, user_hash,
        // user_skey}) with no review content — skip those, never render a
        // ghost row
        if (o.value("summary"_L1).toString().isEmpty()
            && o.value("description"_L1).toString().isEmpty())
            continue;
        QVariantMap m;
        m.insert("reviewId"_L1, (int)o.value("review_id"_L1).toDouble());
        m.insert("summary"_L1, o.value("summary"_L1).toString());
        m.insert("text"_L1, o.value("description"_L1).toString());
        m.insert("author"_L1, o.value("user_display"_L1).toString());
        // ODRS ratings are 0..100 — normalize to stars 1..5 for display
        const double rating = o.value("rating"_L1).toDouble();
        m.insert("ratingPercent"_L1, (int)rating);
        m.insert("stars"_L1, qBound(1, (int)qRound(rating / 20.0), 5));
        m.insert("version"_L1, o.value("version"_L1).toString());
        m.insert("karmaUp"_L1, (int)o.value("karma_up"_L1).toDouble());
        m.insert("karmaDown"_L1, (int)o.value("karma_down"_L1).toDouble());
        m.insert("created"_L1, (qint64)o.value("date_created"_L1).toDouble());
        out.append(m);
    }
    return out;
}
}

OdrsClient::OdrsClient(QObject *parent)
    : QObject(parent)
{
}

QString OdrsClient::cacheDir()
{
    // tests redirect this to a temp dir — tests must never touch the
    // user's real review cache
    const QString overrideDir = qEnvironmentVariable("SC_ODRS_CACHE_DIR");
    if (!overrideDir.isEmpty())
        return overrideDir;
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/odrs");
}

QString OdrsClient::cacheFileFor(const QString &appId) const
{
    // app ids are file-safe (letters, digits, dots, dashes)
    return cacheDir() + QLatin1Char('/') + appId + QStringLiteral(".json");
}

void OdrsClient::fetch(const QString &appId)
{
    if (m_requestInFlight) {
        return;
    }
    m_appId = appId;
    Q_EMIT appIdChanged();

    // serve the cache first (instant paint), then refresh in the background
    loadCache(appId, /*allowStale=*/false);

    m_requestInFlight = true;
    if (m_state != QStringLiteral("loading")) {
        m_state = QStringLiteral("loading");
        Q_EMIT stateChanged();
    }

    auto *nam = new QNetworkAccessManager(this);
    // ratings + reviews in parallel; the payload is applied once BOTH have
    // finished (either failing degrades to the cache)
    auto *ratingsReply = nam->get(QNetworkRequest(ratingsUrl(m_baseUrl, appId)));
    QNetworkRequest fetchReq(fetchUrl(m_baseUrl));
    fetchReq.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reviewsReply = nam->post(fetchReq, fetchBody(appId));

    auto remaining = QSharedPointer<int>::create(2);
    const auto finish = [this, appId, nam, ratingsReply, reviewsReply, remaining]() {
        // join gate: proceed once BOTH replies have finished
        if (--*remaining > 0)
            return;
        // HTTP-level failures (400/404/5xx) leave error() == NoError —
        // the status code is the real signal
        const auto httpError = [](QNetworkReply *reply) {
            if (reply->error() != QNetworkReply::NoError)
                return true;
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            return status >= 400;
        };
        if (httpError(ratingsReply) || httpError(reviewsReply)) {
            // network down (or service down): serve the stale cache if any
            m_requestInFlight = false;
            nam->deleteLater();
            ratingsReply->deleteLater();
            reviewsReply->deleteLater();
            loadCache(appId, /*allowStale=*/true);
            if (m_state == QStringLiteral("loading")) {
                m_state = QStringLiteral("unavailable");
                Q_EMIT stateChanged();
            }
            return;
        }
        const QVariantMap ratings = parseRatings(
            QJsonDocument::fromJson(ratingsReply->readAll()).object());
        const QVariantList reviews = parseReviews(
            QJsonDocument::fromJson(reviewsReply->readAll()).array());
        m_requestInFlight = false;
        nam->deleteLater();
        ratingsReply->deleteLater();
        reviewsReply->deleteLater();
        // persist (fetched-at + payload) for offline runs
        QDir().mkpath(cacheDir());
        QJsonObject store;
        store.insert("fetchedAt"_L1, QDateTime::currentSecsSinceEpoch());
        store.insert("ratings"_L1, QJsonObject::fromVariantMap(ratings));
        store.insert("reviews"_L1, QJsonArray::fromVariantList(reviews));
        QFile f(cacheFileFor(appId));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(QJsonDocument(store).toJson(QJsonDocument::Compact));

        applyFetched(appId, ratings, reviews, false);
    };
    connect(ratingsReply, &QNetworkReply::finished, this, finish);
    connect(reviewsReply, &QNetworkReply::finished, this, finish);
}

void OdrsClient::applyFetched(const QString &appId, const QVariantMap &ratings,
                              const QVariantList &reviews, bool fromCache)
{
    if (appId != m_appId)
        return; // a newer fetch superseded this response
    m_ratings = ratings;
    m_reviews = reviews;
    const QString newState = fromCache ? QStringLiteral("stale") : QStringLiteral("ok");
    if (m_state != newState) {
        m_state = newState;
        Q_EMIT stateChanged();
    }
    Q_EMIT ratingsChanged();
    Q_EMIT reviewsChanged();
}

static bool reviewHasContent(const QVariant &v)
{
    const QVariantMap m = v.toMap();
    return !(m.value("summary"_L1).toString().isEmpty()
             && m.value("text"_L1).toString().isEmpty());
}

void OdrsClient::loadCache(const QString &appId, bool allowStale)
{
    QFile f(cacheFileFor(appId));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject store = QJsonDocument::fromJson(f.readAll()).object();
    const qint64 fetchedAt = (qint64)store.value("fetchedAt"_L1).toDouble();
    const bool fresh =
        fetchedAt > 0
        && QDateTime::currentSecsSinceEpoch() - fetchedAt < kCacheTtlSeconds;
    if (!fresh && !allowStale)
        return;
    QVariantList reviews = store.value("reviews"_L1).toArray().toVariantList();
    reviews.erase(std::remove_if(reviews.begin(), reviews.end(),
                                 [](const QVariant &v) { return !reviewHasContent(v); }),
                  reviews.end());
    applyFetched(appId,
                 store.value("ratings"_L1).toObject().toVariantMap(),
                 reviews,
                 /*fromCache=*/!fresh);
}
