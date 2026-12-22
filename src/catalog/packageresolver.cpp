/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "packageresolver.h"

#include "snapreader.h"

#include <QSet>

namespace Catalog
{

ResolverIndex buildResolverIndex(const QVector<ComponentIndexEntry> &entries)
{
    ResolverIndex index;
    for (const ComponentIndexEntry &e : entries) {
        index.byId.insert(e.id, e);
        for (const QString &pkg : e.packageNames)
            index.packageToIds.insert(pkg, e.id);
        for (const QString &snap : e.snapNames)
            index.snapToIds.insert(snap, e.id);
        for (const QString &d : e.desktopIds)
            index.desktopIdToIds.insert(d, e.id);
        for (const QString &b : e.binaries)
            index.binaryToIds.insert(b, e.id);
    }
    return index;
}

namespace
{
struct Claim {
    QVector<ComponentIndexEntry> components; // highest-priority tier only
    enum Tier { None, PkgName, DesktopId, Binary } tier = None;
};

// Established-claim priority: explicit pkgname > desktop-file id > binary.
// Only the highest available tier is considered; within a tier all matches
// participate (more than one ⇒ ambiguity, never order-of-return).
Claim claimFor(const ResolverIndex &index, const QString &name)
{
    Claim claim;
    const QList<QString> pkgIds = index.packageToIds.values(name);
    if (!pkgIds.isEmpty()) {
        claim.tier = Claim::PkgName;
        for (const QString &id : pkgIds)
            claim.components.append(index.byId.value(id));
        return claim;
    }
    const QList<QString> desktopIds = index.desktopIdToIds.values(name);
    if (!desktopIds.isEmpty()) {
        claim.tier = Claim::DesktopId;
        for (const QString &id : desktopIds)
            claim.components.append(index.byId.value(id));
        return claim;
    }
    const QList<QString> binaryIds = index.binaryToIds.values(name);
    if (!binaryIds.isEmpty()) {
        claim.tier = Claim::Binary;
        for (const QString &id : binaryIds)
            claim.components.append(index.byId.value(id));
    }
    return claim;
}

Artifact makePackageKitArtifact(const InstalledPackage &pkg)
{
    Artifact a;
    a.kind = ArtifactKind::PackageKit;
    a.pkgName = pkg.name;
    a.arch = pkg.arch;
    a.sizeBytes = pkg.sizeBytes;
    a.id = QStringLiteral("package:%1:%2").arg(pkg.name, pkg.arch);
    return a;
}

Installation makePackageKitInstallation(const InstalledPackage &pkg, const QString &artifactId)
{
    Installation inst;
    inst.kind = ArtifactKind::PackageKit;
    inst.artifactKey = artifactId;
    inst.scope = Scope::System;
    inst.installedVersion = pkg.version;
    inst.installedAt = pkg.installedAt;
    inst.sizeBytes = pkg.sizeBytes;
    return inst;
}

Artifact makeFlatpakArtifact(const InstalledFlatpakRef &ref)
{
    Artifact a;
    a.kind = ArtifactKind::Flatpak;
    a.ref = QStringLiteral("app/%1/%2/%3").arg(ref.name, ref.arch, ref.branch);
    a.branch = ref.branch;
    a.remote = ref.remote;
    a.sizeBytes = ref.sizeBytes;
    a.id = QStringLiteral("flatpak:%1:app/%2/%3/%4")
               .arg(ref.remote, ref.name, ref.arch, ref.branch);
    if (ref.updateCandidate) {
        Version update;
        update.version = ref.updateVersion;
        update.sourceId = ref.remote;
        update.updateCandidate = true;
        update.updateKind = UpdateKind::Stable;
        a.versions.append(update);
    }
    return a;
}

Artifact makeSnapArtifact(const InstalledSnapRef &ref)
{
    Artifact a;
    a.kind = ArtifactKind::Snap;
    a.pkgName = ref.name;
    a.branch = ref.channel;
    a.id = QStringLiteral("snap:%1").arg(ref.name);
    if (ref.updateCandidate) {
        Version update;
        update.version = ref.updateVersion;
        update.sourceId = QStringLiteral("snap-store");
        update.updateCandidate = true;
        update.updateKind = UpdateKind::Stable;
        a.versions.append(update);
    }
    return a;
}

Installation makeSnapInstallation(const InstalledSnapRef &ref, const QString &artifactId)
{
    Installation inst;
    inst.kind = ArtifactKind::Snap;
    inst.artifactKey = artifactId;
    inst.scope = Scope::System;
    inst.installedVersion = ref.version;
    inst.installedAt = ref.installedAt;
    inst.sizeBytes = ref.sizeBytes;
    return inst;
}

Installation makeFlatpakInstallation(const InstalledFlatpakRef &ref, const QString &artifactId)
{
    Installation inst;
    inst.kind = ArtifactKind::Flatpak;
    inst.artifactKey = artifactId;
    inst.scope = ref.scope;
    inst.installedVersion = ref.version;
    inst.installedAt = ref.installedAt;
    inst.sizeBytes = ref.sizeBytes;
    return inst;
}

void addInstallation(AppIdentity &ai, const Installation &inst)
{
    ai.installations.append(inst);
}

// M2 (task 1): copy component metadata into an identity. Only fills EMPTY
// fields (first writer wins): merged identities (PackageKit + Flatpak sharing one
// component) must not have metadata overwritten by a later tier.
void applyComponentMeta(AppIdentity &ai, const ComponentIndexEntry &c)
{
    ai.appstreamCovered = true;
    if (ai.summary.isEmpty())
        ai.summary = c.summary;
    if (ai.categories.isEmpty())
        ai.categories = c.categories;
    if (ai.description.isEmpty())
        ai.description = c.description;
    if (ai.projectLicense.isEmpty())
        ai.projectLicense = c.projectLicense;
    if (ai.homepageUrl.isEmpty())
        ai.homepageUrl = c.homepageUrl;
    if (ai.iconThemeNames.isEmpty())
        ai.iconThemeNames = c.iconThemeNames;
    if (ai.iconFilePaths.isEmpty())
        ai.iconFilePaths = c.iconFilePaths;
    if (ai.screenshots.isEmpty())
        ai.screenshots = c.screenshots;
}

// same artifact id (e.g. one flatpak ref installed system- AND user-wide)
// is ONE artifact carrying several installations — never duplicated
QString appendArtifact(AppIdentity &ai, const Artifact &a)
{
    for (const Artifact &existing : ai.artifacts)
        if (existing.id == a.id)
            return existing.id;
    ai.artifacts.append(a);
    return ai.artifacts.last().id;
}

void attachReleaseCandidate(AppIdentity &ai, const QString &version)
{
    if (version.isEmpty())
        return;
    for (Artifact &a : ai.artifacts) {
        Version v;
        v.version = version;
        v.sourceId = QStringLiteral("appstream");
        if (!a.versions.contains(v))
            a.versions.append(v);
    }
}
} // namespace

QVector<AppIdentity> resolveCatalog(const ResolverIndex &index,
                                    const QVector<InstalledPackage> &installedPackages,
                                    const QVector<InstalledFlatpakRef> &installedFlatpak,
                                    ResolverStats *stats)
{
    return resolveCatalogWithSnaps(index, installedPackages, installedFlatpak, {}, stats);
}

QVector<AppIdentity> resolveCatalogWithSnaps(
    const ResolverIndex &index, const QVector<InstalledPackage> &installedPackages,
    const QVector<InstalledFlatpakRef> &installedFlatpak,
    const QVector<InstalledSnapRef> &installedSnaps, ResolverStats *stats)
{
    ResolverStats localStats;
    // identity id -> identity; stable insertion order via ordered keys
    QVector<QString> order;
    QHash<QString, AppIdentity> merged;

    const auto identityFor = [&](const QString &id, IdentityQuality quality,
                                 const QString &displayName) -> AppIdentity & {
        if (!merged.contains(id)) {
            AppIdentity ai;
            ai.id = id;
            ai.quality = quality;
            ai.name = displayName;
            merged.insert(id, ai);
            order.append(id);
        }
        AppIdentity &ai = merged[id];
        if (quality == IdentityQuality::Strong)
            ai.quality = IdentityQuality::Strong;
        return ai;
    };

    // ---- installed PackageKit packages -> claims -> identities ------------
    // Repeated package IDs share a stable artifact keyed only by package
    // name and architecture; distinct installed versions remain installations.
    QHash<QString, InstalledPackage> byNameArch;
    QVector<QString> packageOrder;
    for (const InstalledPackage &p : installedPackages) {
        const QString key = p.name + QLatin1Char('/') + p.arch
            + QLatin1Char('/') + p.version;
        if (!byNameArch.contains(key)) {
            byNameArch.insert(key, p);
            packageOrder.append(key);
        }
    }

    QSet<QString> claimedComponentIds;
    QSet<QString> ambiguousComponentIds;
    for (const QString &key : packageOrder) {
        const InstalledPackage &p = byNameArch.value(key);
        const Claim claim = claimFor(index, p.name);

        if (claim.components.isEmpty()) {
            // package with no component mapping: weak identity
            AppIdentity &ai = identityFor(QStringLiteral("pkg:") + p.name,
                                          IdentityQuality::Weak, p.name);
            ai.appstreamCovered = false;
            const QString artifactId = appendArtifact(ai, makePackageKitArtifact(p));
            addInstallation(ai, makePackageKitInstallation(p, artifactId));
            ++localStats.weak;
            continue;
        }

        if (claim.components.size() > 1) {
            // one package matching multiple components: NO merge, weak +
            // ambiguous with recorded candidates (plan §8)
            AppIdentity &ai = identityFor(QStringLiteral("pkg:") + p.name,
                                          IdentityQuality::Weak, p.name);
            ai.quality = IdentityQuality::Ambiguous;
            ai.appstreamCovered = true;
            for (const ComponentIndexEntry &c : claim.components) {
                ai.ambiguousCandidates.append(c.id);
                ambiguousComponentIds.insert(c.id);
            }
            const QString artifactId = appendArtifact(ai, makePackageKitArtifact(p));
            addInstallation(ai, makePackageKitInstallation(p, artifactId));
            ++localStats.ambiguous;
            continue;
        }

        // 1 package ↔ 1 component: strong identity
        const ComponentIndexEntry &c = claim.components.first();
        AppIdentity &ai = identityFor(c.id, IdentityQuality::Strong, c.name);
        if (ai.name.isEmpty())
            ai.name = c.name;
        applyComponentMeta(ai, c);
        const QString artifactId = appendArtifact(ai, makePackageKitArtifact(p));
        addInstallation(ai, makePackageKitInstallation(p, artifactId));
        claimedComponentIds.insert(c.id);
        ++localStats.strong;
    }

    // ---- installed Flatpak app refs --------------------------------------
    for (const InstalledFlatpakRef &ref : installedFlatpak) {
        if (ref.kindLabel != QLatin1String("app"))
            continue; // runtimes are not catalog applications
        auto cit = index.byId.constFind(ref.name);
        const ComponentIndexEntry *c = cit != index.byId.constEnd() ? &cit.value() : nullptr;

        Artifact fa = makeFlatpakArtifact(ref);
        if (c) {
            // strong identity; MERGES with PackageKit artifacts if the same
            // component claims a native package (acceptance 1)
            AppIdentity &ai = identityFor(c->id, IdentityQuality::Strong, c->name);
            if (ai.name.isEmpty())
                ai.name = c->name;
            applyComponentMeta(ai, *c);
            appendArtifact(ai, fa);
            addInstallation(ai, makeFlatpakInstallation(ref, fa.id));
            claimedComponentIds.insert(c->id);
            ++localStats.strong;
        } else {
            // installed flatpak with no AppStream coverage: weak identity
            AppIdentity &ai = identityFor(QStringLiteral("flatpak:") + ref.remote
                                              + QLatin1Char(':') + ref.name,
                                          IdentityQuality::Weak, ref.name);
            ai.appstreamCovered = false;
            appendArtifact(ai, fa);
            addInstallation(ai, makeFlatpakInstallation(ref, fa.id));
            ++localStats.weak;
        }
    }

    // ---- installed snaps ----------------------------------------------------
    for (const InstalledSnapRef &snap : installedSnaps) {
        Artifact sa = makeSnapArtifact(snap);
        auto cit = index.snapToIds.constFind(snap.name);
        const QString snapClaimant = cit != index.snapToIds.constEnd() ? cit.value() : QString();
        const ComponentIndexEntry *c = snapClaimant.isEmpty()
            ? nullptr
            : [&index, &snapClaimant]() {
                  auto it = index.byId.constFind(snapClaimant);
                  return it != index.byId.constEnd() ? &it.value() : nullptr;
              }();
        if (c) {
            // strong identity; merges with the component's PackageKit and/or
            // Flatpak artifacts when the same app offers several sources
            AppIdentity &ai = identityFor(c->id, IdentityQuality::Strong, c->name);
            if (ai.name.isEmpty())
                ai.name = c->name;
            applyComponentMeta(ai, *c);
            appendArtifact(ai, sa);
            addInstallation(ai, makeSnapInstallation(snap, sa.id));
            claimedComponentIds.insert(c->id);
            ++localStats.strong;
        } else {
            // installed snap with no AppStream coverage: weak identity
            AppIdentity &ai = identityFor(QStringLiteral("snap:") + snap.name,
                                          IdentityQuality::Weak, snap.name);
            ai.appstreamCovered = false;
            ai.snapIconUrl = snap.iconUrl;
            appendArtifact(ai, sa);
            addInstallation(ai, makeSnapInstallation(snap, sa.id));
            ++localStats.weak;
        }
    }

    // ---- release candidates from AppStream metadata -----------------------
    // AppStream versions are display/install metadata only. Update eligibility
    // must come from the owning package backend, never version-string comparison.
    for (const QString &id : order) {
        AppIdentity &ai = merged[id];
        if (ai.quality == IdentityQuality::Strong) {
            const ComponentIndexEntry &c = index.byId.value(id);
            attachReleaseCandidate(ai, c.latestReleaseVersion);
        }
    }

    // ---- metadata-only components (no package/ref mapping) ---------------
    for (const ComponentIndexEntry &c : index.byId) {
        if (claimedComponentIds.contains(c.id) || ambiguousComponentIds.contains(c.id))
            continue; // claimed identities are handled; ambiguous components
                      // stay recorded in ambiguousCandidates only (plan §8)
        // only desktop applications form catalog listings
        if (c.desktopIds.isEmpty() && c.packageNames.isEmpty())
            continue;
        AppIdentity &ai = identityFor(c.id, IdentityQuality::Strong, c.name);
        if (!claimedComponentIds.contains(c.id)) {
            applyComponentMeta(ai, c);
            ++localStats.metadataOnly;
        }

        // Available-only synthesis (desktop-Discover parity): an uninstalled
        // component with explicit install sources is INSTALLABLE even though
        // nothing on the system references it. Without this, every
        // not-yet-installed app reported "no installable packages".
        // Native package names are recorded here; the assembler adds stable
        // package:name:arch artifacts only when its available-package source
        // confirms that a package exists. Flatpak bundle refs carry their
        // own artifact identity.
        for (const QString &pkg : c.packageNames) {
            if (!pkg.isEmpty() && !ai.availablePkgNames.contains(pkg))
                ai.availablePkgNames.append(pkg);
        }
        // snaps: recorded like package names; the assembler creates snap:
        // artifacts only after the Snap store confirms the snap exists
        for (const QString &snap : c.snapNames) {
            if (!snap.isEmpty() && !ai.availableSnapNames.contains(snap))
                ai.availableSnapNames.append(snap);
        }
        // flatpak: bundle ref + the component's AppStream origin as remote
        for (const QString &ref : c.flatpakBundleRefs) {
            if (ref.isEmpty())
                continue;
            Artifact a;
            a.kind = ArtifactKind::Flatpak;
            a.ref = ref;
            const int slashApp = ref.indexOf(QLatin1String("/app/"));
            const QStringList seg = ref.split(QLatin1Char('/'));
            a.branch = seg.size() >= 4 ? seg.last() : QString();
            a.remote = c.origin;
            a.id = QStringLiteral("flatpak:%1:%2").arg(c.origin, ref);
            if (!c.latestReleaseVersion.isEmpty()) {
                Version v;
                v.version = c.latestReleaseVersion;
                v.sourceId = c.origin;
                v.updateKind = UpdateKind::Stable;
                a.versions.append(v);
            }
            appendArtifact(ai, a);
        }
    }

    if (stats)
        *stats = localStats;

    QVector<AppIdentity> out;
    out.reserve(order.size());
    for (const QString &id : order)
        out.append(merged.value(id));
    return out;
}

} // namespace Catalog
