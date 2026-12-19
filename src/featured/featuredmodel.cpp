/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "featuredmodel.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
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

// "appstream://org.kde.kate.desktop" -> "org.kde.kate.desktop"
QString idFromUri(const QString &uri)
{
    QString id = uri;
    if (id.startsWith(QStringLiteral("appstream://"))) {
        id.remove(0, QStringLiteral("appstream://").length());
    }
    return id;
}

QStringList idsFromJson(const QJsonArray &arr)
{
    QStringList ids;
    for (const auto &v : arr) {
        const QString id = idFromUri(v.toString());
        if (!id.isEmpty()) {
            ids.append(id);
        }
    }
    return ids;
}
}

FeaturedModel::FeaturedModel(QObject *parent)
    : QObject(parent)
{
}

QString FeaturedModel::cacheDir()
{
    // tests redirect this to a temp dir — tests must never touch the
    // user's real featured cache
    const QString overrideDir = qEnvironmentVariable("SC_FEATURED_CACHE_DIR");
    if (!overrideDir.isEmpty())
        return overrideDir;
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/featured");
}

QString FeaturedModel::cachePath() const
{
    // one fixed file: the upstream payload is one global JSON document
    // (featured-5.9.json), not per-app content
    return cacheDir() + QStringLiteral("/featured-5.9.json");
}

void FeaturedModel::refresh()
{
    if (m_requestInFlight) {
        return;
    }

    // serve a fresh cache without hitting the network (same policy as the
    // ODRS client: instant paint, no fetch storm)
    QFile f(cachePath());
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject store = QJsonDocument::fromJson(f.readAll()).object();
        const qint64 fetchedAt = (qint64)store.value("fetchedAt"_L1).toDouble();
        const bool fresh = fetchedAt > 0
            && QDateTime::currentSecsSinceEpoch() - fetchedAt < kCacheTtlSeconds;
        if (fresh) {
            applyIds(idsFromJson(store.value("ids"_L1).toArray()),
                     /*fromCache=*/false);
            return;
        }
    }

    m_requestInFlight = true;
    if (m_state != QStringLiteral("loading")) {
        m_state = QStringLiteral("loading");
        Q_EMIT stateChanged();
    }

    auto *nam = new QNetworkAccessManager(this);
    QUrl url = m_baseUrl.resolved(QUrl(QStringLiteral("featured-5.9.json")));
    auto *reply = nam->get(QNetworkRequest(url));

    connect(reply, &QNetworkReply::finished, this, [this, nam, reply]() {
        m_requestInFlight = false;
        const bool failed = reply->error() != QNetworkReply::NoError
            || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() >= 400;
        if (failed) {
            nam->deleteLater();
            reply->deleteLater();
            // stale cache if any; otherwise report unavailable — the home
            // page falls back to local picks, nothing is invented here
            QFile f(cachePath());
            bool servedStale = false;
            if (f.open(QIODevice::ReadOnly)) {
                const QJsonObject store =
                    QJsonDocument::fromJson(f.readAll()).object();
                if ((qint64)store.value("fetchedAt"_L1).toDouble() > 0) {
                    applyIds(idsFromJson(store.value("ids"_L1).toArray()),
                             /*fromCache=*/true);
                    servedStale = true;
                }
            }
            if (!servedStale && m_state != QStringLiteral("unavailable")) {
                m_state = QStringLiteral("unavailable");
                Q_EMIT stateChanged();
            }
            return;
        }

        const QStringList ids =
            idsFromJson(QJsonDocument::fromJson(reply->readAll()).array());

        QDir().mkpath(cacheDir());
        QJsonObject store;
        store.insert("fetchedAt"_L1, QDateTime::currentSecsSinceEpoch());
        store.insert("ids"_L1, QJsonArray::fromStringList(ids));
        QFile f(cachePath());
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(QJsonDocument(store).toJson(QJsonDocument::Compact));

        nam->deleteLater();
        reply->deleteLater();
        applyIds(ids, false);
    });
}

void FeaturedModel::applyIds(const QStringList &ids, bool fromCache)
{
    QVariantList out;
    for (const QString &id : ids) {
        if (!id.isEmpty())
            out.append(id);
    }
    if (m_ids != out) {
        m_ids = out;
        Q_EMIT idsChanged();
    }
    // the state reflects the SERVE SOURCE, independent of whether the ids
    // changed (a repeated stale fetch must still report "stale")
    const QString newState = fromCache ? QStringLiteral("stale") : QStringLiteral("ok");
    if (m_state != newState) {
        m_state = newState;
        Q_EMIT stateChanged();
    }
}
