/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "catalogtypes.h"

#include <QString>
#include <QVector>

/*
    Snap state enumeration through snapd-qt (QSnapdClient) — the same
    library KDE Discover's snap backend uses. No snap CLI shell-outs.

    Threading: the assembler invokes these on its worker thread; each
    request runs a bounded local event loop, so a wedged snapd cannot
    stall the pipeline indefinitely.

    Failure contract (plan §6.7): on failure the function returns an empty
    set and fills `error` with a human-readable message; the last good
    catalog is preserved upstream.
*/

namespace Catalog
{

struct InstalledSnapRef {
    QString name;           // snap name, e.g. "firefox"
    QString title;
    QString summary;
    QString publisher;      // verified publisher display name, empty if unknown
    QString version;        // installed version
    QString channel;        // tracking channel, e.g. "latest/stable"
    QString revision;       // installed revision
    QString iconUrl;        // snapd-provided icon (local relay URL), empty if none
    QStringList categories;
    QString updateVersion;  // store candidate version, set when refreshable
    QString updateRevision; // store candidate revision, set when refreshable
    bool updateCandidate = false; // installed revision differs from the store
    qint64 sizeBytes = 0;   // installed size, 0 = unknown
    qint64 installedAt = 0; // install timestamp epoch seconds, 0 = unknown
};

// Installed snaps and backend-authoritative refreshable candidates from
// snapd's bulk findRefreshable request. A refresh discovery failure is
// separate from installed state, which remains usable offline.
bool snapInstalledRefs(QVector<InstalledSnapRef> *out, QString *error,
                       QString *updateError = nullptr);

// Store search/browse for Snap Store listings. Empty query requests the
// backend's default browse set. Results are capped to keep the catalog
// bounded; there is no fabricated AppStream identity.
bool snapStoreSearch(const QString &query, QVector<InstalledSnapRef> *out,
                     QString *error, int limit = 100);

// Store lookup for one snap name (AppStream-claimed install source).
// Returns false with `error` filled when snapd reports no such snap.
bool snapStoreFind(const QString &name, InstalledSnapRef *out, QString *error);

} // namespace Catalog
