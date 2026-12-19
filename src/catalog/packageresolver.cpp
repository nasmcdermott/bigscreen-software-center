/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "packageresolver.h"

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

Artifact makeRpmArtifact(const InstalledPackage &pkg)
{
    Artifact a;
    a.kind = ArtifactKind::Rpm;
    a.pkgName = pkg.name;
    a.arch = pkg.arch;
    // rpmdb does not say which repository an installed package came from;
    // repo-sourced candidates arrive with the rpm-md reader (task 5)
    a.repoId.clear();
    a.sizeBytes = pkg.sizeBytes;
    a.id = QStringLiteral("rpm:%1:%2:%3").arg(pkg.name, pkg.arch, a.repoId);
    return a;
}

Installation makeRpmInstallation(const InstalledPackage &pkg, const QString &artifactId)
{
    Installation inst;
    inst.kind = ArtifactKind::Rpm;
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
    return a;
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
// fields (first writer wins): merged identities (rpm + flatpak sharing one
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
}

// same artifact id (e.g. one flatpak ref installed system- AND user-wide)
// is ONE artifact carrying several installations — never duplicated
void appendArtifact(AppIdentity &ai, const Artifact &a)
{
    for (const Artifact &existing : ai.artifacts)
        if (existing.id == a.id)
            return;
    ai.artifacts.append(a);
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
                                    const QVector<InstalledPackage> &installedRpm,
                                    const QVector<InstalledFlatpakRef> &installedFlatpak,
                                    ResolverStats *stats)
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

    // ---- installed RPM packages -> claims -> identities -------------------
    // dedupe exact rpmdb repeats per (name, arch, version): one artifact +
    // one installation per distinct EVR. Multiple installed VERSIONS of one
    // package (kernels!) are real parallel state — collapsing them made the
    // identity look older than the system and offered already-installed
    // versions as updates.
    QHash<QString, InstalledPackage> byNameArch;
    QVector<QString> rpmOrder;
    for (const InstalledPackage &p : installedRpm) {
        const QString key = p.name + QLatin1Char('/') + p.arch
            + QLatin1Char('/') + p.version;
        if (!byNameArch.contains(key)) {
            byNameArch.insert(key, p);
            rpmOrder.append(key);
        }
    }

    QSet<QString> claimedComponentIds;
    QSet<QString> ambiguousComponentIds;
    for (const QString &key : rpmOrder) {
        const InstalledPackage &p = byNameArch.value(key);
        const Claim claim = claimFor(index, p.name);

        if (claim.components.isEmpty()) {
            // package with no component mapping: weak identity
            AppIdentity &ai = identityFor(QStringLiteral("pkg:") + p.name,
                                          IdentityQuality::Weak, p.name);
            ai.appstreamCovered = false;
            appendArtifact(ai, makeRpmArtifact(p));
            addInstallation(ai, makeRpmInstallation(p, ai.artifacts.last().id));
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
            appendArtifact(ai, makeRpmArtifact(p));
            addInstallation(ai, makeRpmInstallation(p, ai.artifacts.last().id));
            ++localStats.ambiguous;
            continue;
        }

        // 1 package ↔ 1 component: strong identity
        const ComponentIndexEntry &c = claim.components.first();
        AppIdentity &ai = identityFor(c.id, IdentityQuality::Strong, c.name);
        if (ai.name.isEmpty())
            ai.name = c.name;
        applyComponentMeta(ai, c);
        appendArtifact(ai, makeRpmArtifact(p));
        addInstallation(ai, makeRpmInstallation(p, ai.artifacts.last().id));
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
            // strong identity; MERGES with rpm artifacts if the same
            // component claimed an rpm package (acceptance 1)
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

    // ---- release candidates from AppStream metadata -----------------------
    // attach the component's latest release version as a candidate of every
    // artifact of covered identities; equality with the installed version
    // means "no update" (hasUpdate() handles comparison)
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
        // rpm: pkgNames are recorded, not synthesized as artifacts — the
        // assembler's rpm-md merge creates exact rpm:name:arch:repo artifacts
        // only where a repo really provides the package (exact NEVRA for
        // PackageKit ids). flatpak: bundle refs carry everything needed.
        for (const QString &pkg : c.packageNames) {
            if (!pkg.isEmpty() && !ai.availablePkgNames.contains(pkg))
                ai.availablePkgNames.append(pkg);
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
