// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QUrl>
#include <QVariantList>

/*
    OdrsRankModel — Discover's global ODRS ratings snapshot, read-only.
    Mirrors Discover's OdrsReviewsBackend source: /1.0/reviews/api/ratings,
    24 h cache, top 25 by rating count for Most Popular, Wilson-score order
    for category-specific Highest-Rated rails.
*/
class OdrsRankModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantList popularIds READ popularIds NOTIFY popularIdsChanged)
    Q_PROPERTY(QVariantList ratedIds READ ratedIds NOTIFY ratedIdsChanged)
    Q_PROPERTY(QUrl baseUrl READ baseUrl WRITE setBaseUrl NOTIFY baseUrlChanged)

public:
    explicit OdrsRankModel(QObject *parent = nullptr);

    QString state() const { return m_state; }
    QVariantList popularIds() const { return m_popularIds; }
    QVariantList ratedIds() const { return m_ratedIds; }
    QUrl baseUrl() const { return m_baseUrl; }
    void setBaseUrl(const QUrl &url) { m_baseUrl = url; Q_EMIT baseUrlChanged(); }

    static constexpr int cacheTtlSeconds() { return 24 * 3600; }
    static QString cacheDir();
    Q_INVOKABLE void refresh();

Q_SIGNALS:
    void stateChanged();
    void popularIdsChanged();
    void ratedIdsChanged();
    void baseUrlChanged();

private:
    void applyRatings(const QByteArray &json, bool stale);
    bool serveCache(bool allowStale);
    void setState(const QString &state);

    QString m_state = QStringLiteral("idle");
    QVariantList m_popularIds;
    QVariantList m_ratedIds;
    QUrl m_baseUrl = QUrl(QStringLiteral("https://odrs.gnome.org"));
    bool m_requestInFlight = false;
};
