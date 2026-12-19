/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QString>
#include <QVector>

/*
    RpmMdCacheReader (M1 plan §4/§5) — explicit source of AVAILABLE rpm
    candidates and versions.

    AppStream is NOT a package inventory (binding M1-plan correction): the
    available-candidate source is the locally cached rpm-md metadata that
    the package manager already downloaded: /var/cache/dnf and
    /var/cache/libdnf5/<repoid>-<hash>/repodata/primary.xml.gz.

    D3 boundary: pure local file reads. Nothing here refreshes, downloads
    or invokes the package manager. A repo directory without a cached
    primary.xml contributes nothing (availability unknown — plan §7);
    stale timestamps are surfaced by the returned per-repo metadata age
    (Sources page display, task 8).

    The reader runs on the assembler's worker thread only.
*/

namespace Catalog
{

struct RpmCandidate {
    QString name;
    QString arch;
    QString repo;    // derived from the cache directory name
    QString version; // EVR: epoch:ver-rel (epoch omitted when 0/absent)
};

// repo dir -> cached primary.xml candidate list; a single failed/unparseable
// repo is skipped and reported in `errors` (per-repo), not fatal.
QVector<RpmCandidate> rpmMdCandidates(const QStringList &cacheDirs, QString *error);

struct RpmRepoCacheState {
    QString repoId;      // hash-suffixed dnf5 dir name stripped
    bool primaryCached = false;
};

// enumerate locally cached rpm repositories (Sources page, plan §7 row 3);
// pure directory read — a repo appears here only when its primary metadata
// is locally cached (cache presence ⇒ enabled repo for dnf5)
QVector<RpmRepoCacheState> rpmRepoCacheStates(const QStringList &cacheDirs);

// convenience: the standard locations on Fedora
QStringList defaultRpmMdCacheDirs();

} // namespace Catalog
