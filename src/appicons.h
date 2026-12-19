/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    AppIcons (M2 plan task 2) — image provider for identity icons.

    `image://catalog/<identityId>` resolves an identity's icon from LOCAL
    state only (M2 plan §3, no network):
      1. icon file paths from AppStream Local/Cached icons (repo caches,
         flatpak appstream branches) — first existing file wins
      2. theme icon names from AppStream Stock icons (QIcon::fromTheme)
      3. an empty image — QML keeps the letter tile visible as fallback

    Data feeding: `setIconIndex()` swaps in an immutable snapshot (shared
    pointer) built from the catalog's identities; the snapshot is replaced
    (never mutated) when the store changes, so requestImage() can safely
    run on the provider's worker thread (QQuickImageProvider::Image type).
*/

#pragma once

#include <QQuickImageProvider>
#include <QHash>
#include <QMutex>
#include <memory>

#include "catalog/catalogtypes.h"

class CatalogIconProvider : public QQuickImageProvider
{
public:
    // per-identity icon candidates (resolution inputs)
    struct IconSource {
        QStringList filePaths;   // local files, tried in order
        QStringList themeNames;  // theme icon names, tried in order
        QString name;            // display name (diagnostics)
    };

    explicit CatalogIconProvider(QObject *parent = nullptr);

    // replace the whole index atomically (GUI thread, on store swap)
    void setIconIndex(QHash<QString, IconSource> index);

    // build a snapshot index from catalog identities (id → candidates)
    static QHash<QString, IconSource> indexFromIdentities(
        const QVector<Catalog::AppIdentity> &identities);

    // pure resolution helper — unit-testable without the image engine
    static QImage resolveImage(const IconSource &source, int requestHeight);

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    QMutex m_mutex;
    std::shared_ptr<const QHash<QString, IconSource>> m_index;
};
