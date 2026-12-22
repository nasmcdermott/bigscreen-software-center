/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QObject>
#include <QSet>
#include <QUrl>

#include "catalogtypes.h"

class QNetworkAccessManager;

namespace Catalog
{

class CatalogStore;

class SnapIconFetcher : public QObject
{
    Q_OBJECT

public:
    explicit SnapIconFetcher(QObject *parent = nullptr);

    // fetching follows the store's own signal stream; the store must live
    // on the fetcher's thread
    void setStore(CatalogStore *store);

    // writable icon cache directory (defaults to CacheLocation/snap-icons)
    QString cacheDir() const;
    void setCacheDir(const QString &dir);

Q_SIGNALS:
    // an identity gained a local icon file; the owner must refresh the QML
    // image provider snapshot (and bump the visual revision once, coalesced)
    void identityIconChanged(const QString &id);

private Q_SLOTS:
    void onIdentityChanged(const QString &id);

private:
    void sweep();
    QString cachePath(const QUrl &url) const;
    void maybeFetch(const QString &id);
    void applyIcon(const QString &id, const QString &path);

    CatalogStore *m_store = nullptr;
    QNetworkAccessManager *m_nam = nullptr;
    QSet<QString> m_fetching;
    QString m_cacheDir;
};

} // namespace Catalog
