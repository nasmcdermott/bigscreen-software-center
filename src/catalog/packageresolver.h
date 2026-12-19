/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "packagereader.h"
#include "catalogtypes.h"

#include <QHash>
#include <QMultiHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace Catalog
{

/*
    Package↔component resolution (M1 plan §8).

    The resolver works on plain-struct component index entries — deliberately
    decoupled from AppStream types so the full ambiguity matrix is unit
    testable. AppStreamPool (task 4 adapter) builds entries from real
    components; tests build them by hand.

    Outcome matrix (binding, M1 plan §8):
      1 pkg ↔ 1 component        → strong identity (component id)
      1 pkg ↔ many components    → WEAK "pkg:<name>" identity, quality
                                    Ambiguous, candidate ids recorded in
                                    ambiguousCandidates — never a merge
      many pkgs ↔ 1 component    → ONE strong identity, one artifact per pkg
      component ↔ no package     → metadata-only identity (no artifacts),
                                    appstreamCovered, listed as available
      package ↔ no component     → WEAK "pkg:<name>" identity
    "Strong" requires an established claim with priority:
      explicit <pkgname> match > desktop-file id > provided binary.
    Ambiguity never resolves by order-of-return.
*/

struct ComponentIndexEntry {
    QString id;                 // AppStream component id
    QString name;
    QString summary;
    QStringList categories;
    QStringList packageNames;   // explicit <pkgname> relationships
    QStringList desktopIds;     // launchable desktop-file ids
    QStringList binaries;       // provided binaries
    QString latestReleaseVersion;
    QString origin;             // AppStream origin (flatpak remote id, e.g. "flathub")
    QStringList flatpakBundleRefs; // <bundle type="flatpak"> refs (app/<name>/<arch>/<branch>)

    // M2 (task 1): identity metadata, all extracted from LOCAL pool state
    QString description;        // AppStream markup text
    QString projectLicense;
    QString homepageUrl;
    QStringList iconThemeNames; // stock/theme icon names (QIcon lookup)
    QStringList iconFilePaths;  // local/cached icon files (direct load)
};

struct ResolverIndex {
    QHash<QString, ComponentIndexEntry> byId;
    QMultiHash<QString, QString> packageToIds; // pkg name -> component ids
    QMultiHash<QString, QString> desktopIdToIds;
    QMultiHash<QString, QString> binaryToIds;
};

ResolverIndex buildResolverIndex(const QVector<ComponentIndexEntry> &entries);

struct ResolverStats {
    int strong = 0;
    int weak = 0;
    int ambiguous = 0;
    int metadataOnly = 0;
};

QVector<AppIdentity> resolveCatalog(const ResolverIndex &index,
                                    const QVector<InstalledPackage> &installedPackages,
                                    const QVector<InstalledFlatpakRef> &installedFlatpak,
                                    ResolverStats *stats = nullptr);

} // namespace Catalog
