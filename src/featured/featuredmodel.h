/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QUrl>
#include <QVariantList>

namespace Catalog { class CatalogStore; }

/*
    FeaturedModel — desktop-Discover home parity, synced.

    Plasma Discover's featured carousel pulls its app list at runtime from
      https://autoconfig.kde.org/discover/featured-5.9.json
    (a plain JSON array of "appstream://<id>" URIs). This model consumes the
    SAME URL, caches it (24 h TTL, stale-served offline, like OdrsClient),
    and exposes the ids in JSON order. The home page resolves the ids
    against the catalog (rowForIdentityId) and reorders its featured picks —
    when KDE updates the featured content, this app's home follows
    automatically. Offline with no cache: ids is empty and home falls back
    to its deterministic local picks; nothing is invented here.
*/
class FeaturedModel : public QObject
{
    Q_OBJECT
    // "idle" | "loading" | "ok" | "stale" (served from cache) |
    // "unavailable" (offline, no cache)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // ordered identity ids (appstream:// prefix stripped), JSON order
    Q_PROPERTY(QVariantList ids READ ids NOTIFY idsChanged)
    // service root — injectable for tests (local HTTP stub keeps the
    // behavior deterministic without touching the network)
    Q_PROPERTY(QUrl baseUrl READ baseUrl WRITE setBaseUrl NOTIFY baseUrlChanged)

public:
    explicit FeaturedModel(QObject *parent = nullptr);

    QString state() const { return m_state; }
    QVariantList ids() const { return m_ids; }
    QUrl baseUrl() const { return m_baseUrl; }
    void setBaseUrl(const QUrl &url) { m_baseUrl = url; Q_EMIT baseUrlChanged(); }

    static constexpr int cacheTtlSeconds() { return 24 * 3600; }

    Q_INVOKABLE void refresh();

    // cache path seam for tests (SC_FEATURED_CACHE_DIR overrides
    // CacheLocation)
    static QString cacheDir();

private:
    void applyIds(const QStringList &ids, bool fromCache);
    QString cachePath() const;

    QString m_state = QStringLiteral("idle");
    QVariantList m_ids;
    QUrl m_baseUrl = QUrl(QStringLiteral("https://autoconfig.kde.org/discover/"));
    bool m_requestInFlight = false;

    Q_SIGNALS:
    void baseUrlChanged();
    void stateChanged();
    void idsChanged();
};
