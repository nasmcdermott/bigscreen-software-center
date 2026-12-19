// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "odrsrankmodel.h"

#include <algorithm>
#include <cmath>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

using namespace Qt::Literals::StringLiterals;

namespace
{
constexpr int kCacheTtlSeconds = 24 * 3600;
constexpr double kWilsonZ = 1.6448536269514722; // Discover power=0.1

struct AppRating
{
    QString id;
    int total = 0;
    double sortableRating = 0;
};

double wilsonLowerBound(int positives, int count)
{
    if (count <= 0)
        return 0;
    const double n = count;
    const double p = static_cast<double>(positives) / n;
    const double z2 = kWilsonZ * kWilsonZ;
    return (p + z2 / (2 * n) - kWilsonZ
            * std::sqrt((p * (1 - p) + z2 / (4 * n)) / n))
        / (1 + z2 / n);
}

double sortableRating(const QJsonObject &o)
{
    const int total = o.value("total"_L1).toInt();
    const int stars[] = {
        o.value("star0"_L1).toInt(), o.value("star1"_L1).toInt(),
        o.value("star2"_L1).toInt(), o.value("star3"_L1).toInt(),
        o.value("star4"_L1).toInt(), o.value("star5"_L1).toInt(),
    };
    Q_UNUSED(total);
    double score = 0;
    for (int i = 0; i < 6; ++i)
        score += (i - 2) * wilsonLowerBound(stars[i],
                                             stars[0] + stars[1] + stars[2]
                                                 + stars[3] + stars[4] + stars[5]);
    return (score + 3) * 2;
}

QByteArray ratingsUrlPath()
{
    return QByteArrayLiteral("/1.0/reviews/api/ratings");
}
}

OdrsRankModel::OdrsRankModel(QObject *parent)
    : QObject(parent)
{
}

QString OdrsRankModel::cacheDir()
{
    const QString overrideDir = qEnvironmentVariable("SC_ODRS_RANK_CACHE_DIR");
    if (!overrideDir.isEmpty())
        return overrideDir;
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/odrs-rank");
}

void OdrsRankModel::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    Q_EMIT stateChanged();
}

bool OdrsRankModel::serveCache(bool allowStale)
{
    QFile f(cacheDir() + QStringLiteral("/ratings.json"));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject store = QJsonDocument::fromJson(f.readAll()).object();
    const qint64 fetchedAt = static_cast<qint64>(store.value("fetchedAt"_L1).toDouble());
    const bool fresh = fetchedAt > 0
        && QDateTime::currentSecsSinceEpoch() - fetchedAt < kCacheTtlSeconds;
    if (!fresh && !allowStale)
        return false;
    applyRatings(QJsonDocument(store.value("ratings"_L1).toObject()).toJson(), !fresh);
    return true;
}

void OdrsRankModel::refresh()
{
    if (m_requestInFlight)
        return;
    if (serveCache(false))
        return;

    m_requestInFlight = true;
    setState(QStringLiteral("loading"));
    auto *nam = new QNetworkAccessManager(this);
    const QUrl url = m_baseUrl.resolved(QUrl(QString::fromLatin1(ratingsUrlPath())));
    auto *reply = nam->get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, nam, reply]() {
        m_requestInFlight = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || status >= 400) {
            nam->deleteLater();
            reply->deleteLater();
            if (!serveCache(true))
                setState(QStringLiteral("unavailable"));
            return;
        }

        const QByteArray payload = reply->readAll();
        const QJsonDocument document = QJsonDocument::fromJson(payload);
        if (!document.isObject()) {
            nam->deleteLater();
            reply->deleteLater();
            if (!serveCache(true))
                setState(QStringLiteral("unavailable"));
            return;
        }

        QDir().mkpath(cacheDir());
        QJsonObject cache;
        cache.insert("fetchedAt"_L1, QDateTime::currentSecsSinceEpoch());
        cache.insert("ratings"_L1, document.object());
        QFile f(cacheDir() + QStringLiteral("/ratings.json"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(QJsonDocument(cache).toJson(QJsonDocument::Compact));

        nam->deleteLater();
        reply->deleteLater();
        applyRatings(payload, false);
    });
}

void OdrsRankModel::applyRatings(const QByteArray &json, bool stale)
{
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    QVector<AppRating> ratings;
    ratings.reserve(object.size());
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QJsonObject rating = it.value().toObject();
        AppRating row;
        row.id = it.key().toLower();
        row.total = rating.value("total"_L1).toInt();
        row.sortableRating = ::sortableRating(rating);
        ratings.append(row);
    }

    QVector<AppRating> popular = ratings;
    std::stable_sort(popular.begin(), popular.end(), [](const AppRating &a, const AppRating &b) {
        return a.total > b.total;
    });
    if (popular.size() > 25)
        popular.resize(25);

    std::stable_sort(ratings.begin(), ratings.end(), [](const AppRating &a, const AppRating &b) {
        return a.sortableRating > b.sortableRating;
    });

    QVariantList popularIds;
    for (const AppRating &row : popular)
        popularIds.append(row.id);
    QVariantList ratedIds;
    for (const AppRating &row : ratings)
        ratedIds.append(row.id);

    if (m_popularIds != popularIds) {
        m_popularIds = popularIds;
        Q_EMIT popularIdsChanged();
    }
    if (m_ratedIds != ratedIds) {
        m_ratedIds = ratedIds;
        Q_EMIT ratedIdsChanged();
    }
    setState(stale ? QStringLiteral("stale") : QStringLiteral("ok"));
}
