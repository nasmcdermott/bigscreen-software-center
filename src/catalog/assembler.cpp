/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include <algorithm>
#include <cstdio>
#include <QHash>
#include <QMultiHash>
#include "assembler.h"

#include "appstreampool.h"
#include "packagereader.h"
#include "packageresolver.h"

#include <QtConcurrent/QtConcurrentRun>

namespace Catalog
{

void mergePackageKitCandidates(
    QVector<AppIdentity> &identities, const QVector<InstalledPackage> &candidates)
{
    QMultiHash<QString, const InstalledPackage *> byName;
    byName.reserve(candidates.size());
    for (const InstalledPackage &candidate : candidates)
        byName.insert(candidate.name, &candidate);

    const auto matchingCandidates = [&byName](const QString &name) {
        auto matches = byName.values(name);
        std::sort(matches.begin(), matches.end(), [](const InstalledPackage *left,
                                                      const InstalledPackage *right) {
            if (left->arch != right->arch)
                return left->arch < right->arch;
            const int versionOrder = compareVersions(left->version, right->version);
            if (versionOrder != 0)
                return versionOrder < 0;
            return left->packageData < right->packageData;
        });
        return matches;
    };

    const auto appendCandidate = [](Artifact &artifact, const InstalledPackage &candidate) {
        Version version;
        version.version = candidate.version;
        version.packageData = candidate.packageData;
        version.updateKind = UpdateKind::Stable;
        if (!artifact.versions.contains(version))
            artifact.versions.append(version);
    };

    for (AppIdentity &identity : identities) {
        // Candidate results can enrich known native artifacts, including
        // weak identities without AppStream coverage.
        for (Artifact &artifact : identity.artifacts) {
            if (artifact.kind != ArtifactKind::PackageKit)
                continue;
            for (const InstalledPackage *candidate : matchingCandidates(artifact.pkgName)) {
                if (!artifact.arch.isEmpty() && !candidate->arch.isEmpty()
                    && candidate->arch != artifact.arch)
                    continue;
                appendCandidate(artifact, *candidate);
            }
        }

        // AppStream package claims may create artifacts only when PackageKit
        // confirms an available package. Package IDs remain exact transaction
        // inputs; the backend-defined fourth field is not repository identity.
        for (const QString &packageName : identity.availablePkgNames) {
            for (const InstalledPackage *candidate : matchingCandidates(packageName)) {
                const QString artifactId = QStringLiteral("package:%1:%2")
                    .arg(packageName, candidate->arch);
                Artifact *artifact = nullptr;
                for (Artifact &existing : identity.artifacts)
                    if (existing.id == artifactId)
                        artifact = &existing;
                if (!artifact) {
                    Artifact created;
                    created.kind = ArtifactKind::PackageKit;
                    created.pkgName = packageName;
                    created.arch = candidate->arch;
                    created.id = artifactId;
                    identity.artifacts.append(created);
                    artifact = &identity.artifacts.last();
                }
                appendCandidate(*artifact, *candidate);
            }
        }
    }
}

CatalogAssembler::CatalogAssembler(CatalogStore *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
    connect(&m_watcher, &QFutureWatcher<Result>::finished, this,
            &CatalogAssembler::onBuildFinished);
    connect(&m_packageReader, &PackageKitReader::packagesReady, this,
            &CatalogAssembler::onPackagesReady);
}

CatalogAssembler::Result CatalogAssembler::buildCatalog(
    const QVector<InstalledPackage> &installedPackages,
    const QVector<InstalledPackage> &availablePackages,
    const QString &candidateError)
{
    Result result;

    // 1. AppStream metadata pool (worker-thread confined)
    AppStreamPool pool;
    if (!pool.load(&result.error))
        return result; // ok=false, error filled

    // 2. Installed Flatpak state (read-only, D3). Native package state was
    // queried asynchronously through PackageKit on the owning thread.
    QVector<InstalledFlatpakRef> flatpakRefs;
    if (!flatpakInstalledRefs(&flatpakRefs, &result.error))
        return result;

    // 3. Resolution into identities (plan §8 matrix)
    const ResolverIndex index = buildResolverIndex(pool.desktopAppEntries());
    result.identities = resolveCatalog(index, installedPackages, flatpakRefs);

    // 4. PackageKit available candidates enrich only AppStream-anchored or
    // already-installed package artifacts. A failed candidate query degrades
    // available actions without discarding successfully enumerated state.
    mergePackageKitCandidates(result.identities, availablePackages);
    if (!candidateError.isEmpty() && result.error.isEmpty())
        result.error = candidateError;

    // available-only synthesis creates artifacts from AppStream <pkgname>/
    // <bundle> relationships before the merge; where no repo/remote actually
    // provides the package the artifact stays version-less — drop it so the
    // detail page never offers an Install with no real source behind it
    // version-less AND unreferenced by any installation (installations live
    // on the identity, keyed by artifact id) ⇒ nothing real backs it
    for (AppIdentity &ai : result.identities) {
        ai.artifacts.removeIf([&ai](const Artifact &a) {
            if (!a.versions.isEmpty())
                return false;
            for (const Installation &i : ai.installations)
                if (i.artifactKey == a.id)
                    return false;
            return true;
        });
    }

    result.ok = true;
    return result;
}

void CatalogAssembler::setBuildFunction(std::function<Result()> fn)
{
    m_buildFn = std::move(fn);
}

void CatalogAssembler::assemble()
{
    if (m_running) {
        m_dirty = true; // coalesce: exactly one follow-up build (plan §6.7)
        return;
    }
    m_running = true;
    Q_EMIT runningChanged();
    m_buildClock.start();
    if (m_buildFn) {
        m_watcher.setFuture(QtConcurrent::run([this]() -> Result {
            return m_buildFn();
        }));
        return;
    }
    m_packageReader.readPackages();
}

void CatalogAssembler::onPackagesReady(bool ok,
                                       const QVector<InstalledPackage> &installedPackages,
                                       const QVector<InstalledPackage> &availablePackages,
                                       const QString &candidateError)
{
    if (!ok) {
        Result result;
        result.error = candidateError;
        finishBuild(result); // preserve the last-good catalog
        return;
    }
    m_watcher.setFuture(QtConcurrent::run(
        [installedPackages, availablePackages, candidateError]() -> Result {
            return buildCatalog(installedPackages, availablePackages, candidateError);
        }));
}

void CatalogAssembler::onBuildFinished()
{
    finishBuild(m_watcher.result());
}

void CatalogAssembler::finishBuild(const Result &result)
{
    m_running = false;
    Q_EMIT runningChanged();
    // plan §6: per-build timing line (query + build phase + swap apply, ms)
    fprintf(stderr, "SCPERF build=%lldms identities=%d ok=%d\n",
            (long long)m_buildClock.elapsed(), result.identities.size(), result.ok ? 1 : 0);
    if (result.ok) {
        // single-state swap diffed into granular change records; store
        // mutation happens here on the GUI thread (plan §6.1/§6.7)
        m_store->swapCatalog(result.identities);
    }
    Q_EMIT finished(result.ok, result.error);
    if (m_dirty) {
        m_dirty = false;
        assemble();
    }
}

} // namespace Catalog
