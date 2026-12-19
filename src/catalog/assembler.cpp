/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include <cstdio>
#include <QFile>
#include <QRegularExpression>
#include "assembler.h"

#include "appstreampool.h"
#include "packagereader.h"
#include "packageresolver.h"
#include "rpmmcachereader.h"

#include <QtConcurrent/QtConcurrentRun>

namespace Catalog
{

namespace
{
// rpm-md cache candidates enrich the identities' rpm artifacts with real
// available versions per repository (M1 plan §4: AppStream is not a package
// inventory). Candidates never CREATE listings — they only add versions to
// artifacts of already-resolved identities. Update kind: conservative
// Stable (plan §3; security tagging arrives with release urgency).
void mergeRpmMdCandidates(QVector<AppIdentity> &identities, QString *error)
{
    QVector<RpmCandidate> candidates = rpmMdCandidates(defaultRpmMdCacheDirs(), error);
    if (candidates.isEmpty())
        return;

    // libsolv cache generations are append-only: old-release builds (e.g.
    // "1.28.9-1.fc44" in the updates cache of a system upgraded to 45)
    // survive next to current entries. A package built for an older Fedora
    // release is a downgrade on this system — never a candidate.
    QString osRelease;
    QFile osFile(QStringLiteral("/etc/os-release"));
    if (osFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        while (!osFile.atEnd()) {
            const QString line = QString::fromUtf8(osFile.readLine());
            if (line.startsWith(QLatin1String("VERSION_ID="))) {
                osRelease = line.mid(QLatin1String("VERSION_ID=").size())
                                .trimmed()
                                .remove(QLatin1Char('"'));
                break;
            }
        }
    }
    bool ok = false;
    const int osId = osRelease.toInt(&ok);
    if (ok && osId > 0) {
        static const QRegularExpression distTag(QStringLiteral("\\.fc(\\d+)\\b"));
        candidates.removeIf([&](const RpmCandidate &c) {
            const auto m = distTag.match(c.version);
            const int tagId = m.hasMatch() ? m.captured(1).toInt() : osId;
            return tagId < osId;
        });
        if (candidates.isEmpty())
            return;
    }

    QMultiHash<QString, const RpmCandidate *> byName;
    byName.reserve(candidates.size());
    for (const RpmCandidate &c : candidates)
        byName.insert(c.name, &c);

    for (AppIdentity &ai : identities) {
        for (Artifact &a : ai.artifacts) {
            if (a.kind != ArtifactKind::Rpm)
                continue;
            const auto matched = byName.values(a.pkgName);
            for (const RpmCandidate *c : matched) {
                if (!a.arch.isEmpty() && !c->arch.isEmpty() && c->arch != a.arch)
                    continue;
                Version v;
                v.version = c->version;
                v.sourceId = c->repo;
                v.updateKind = UpdateKind::Stable;
                bool exists = false;
                for (const Version &existing : a.versions)
                    if (existing.version == v.version && existing.sourceId == v.sourceId)
                        exists = true;
                if (!exists)
                    a.versions.append(v);
            }
        }

        // Available-only synthesis (desktop-Discover parity): AppStream
        // <pkgname> sources of uninstalled identities become exact
        // rpm:name:arch:repo artifacts where a repo actually provides the
        // package — exact NEVRA so the PackageKit install id is the same one
        // the update flow uses. Identities with NO artifact for the package
        // get a new one; identities whose existing rpm artifact lacks a
        // version for this candidate get the version appended.
        for (const QString &pkg : ai.availablePkgNames) {
            const auto matched = byName.values(pkg);
            for (const RpmCandidate *c : matched) {
                const QString aid =
                    QStringLiteral("rpm:%1:%2:%3").arg(pkg, c->arch, c->repo);
                Artifact *target = nullptr;
                for (Artifact &a : ai.artifacts)
                    if (a.id == aid || (a.kind == ArtifactKind::Rpm
                                        && a.pkgName == pkg && a.arch.isEmpty()))
                        target = &a;
                if (!target) {
                    Artifact a;
                    a.kind = ArtifactKind::Rpm;
                    a.pkgName = pkg;
                    a.arch = c->arch;
                    a.repoId = c->repo;
                    a.id = aid;
                    ai.artifacts.append(a);
                    target = &ai.artifacts.last();
                }
                Version v;
                v.version = c->version;
                v.sourceId = c->repo;
                v.updateKind = UpdateKind::Stable;
                bool exists = false;
                for (const Version &existing : target->versions)
                    if (existing.version == v.version && existing.sourceId == v.sourceId)
                        exists = true;
                if (!exists)
                    target->versions.append(v);
            }
        }
    }
}
} // namespace

CatalogAssembler::CatalogAssembler(CatalogStore *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
    connect(&m_watcher, &QFutureWatcher<Result>::finished, this,
            &CatalogAssembler::onBuildFinished);
}

CatalogAssembler::Result CatalogAssembler::buildCatalog()
{
    Result result;

    // 1. AppStream metadata pool (worker-thread confined)
    AppStreamPool pool;
    if (!pool.load(&result.error))
        return result; // ok=false, error filled

    // 2. Installed system state (read-only, D3)
    QVector<InstalledPackage> rpm;
    if (!rpmInstalledPackages(&rpm, &result.error))
        return result;
    QVector<InstalledFlatpakRef> flatpakRefs;
    if (!flatpakInstalledRefs(&flatpakRefs, &result.error))
        return result;

    // 3. Resolution into identities (plan §8 matrix)
    const ResolverIndex index = buildResolverIndex(pool.desktopAppEntries());
    result.identities = resolveCatalog(index, rpm, flatpakRefs);

    // 4. Available rpm candidates from the local rpm-md caches (per-repo
    // failures are tolerated inside the reader; availability unknown stays
    // unknown per plan §7)
    QString candidateError;
    mergeRpmMdCandidates(result.identities, &candidateError);
    if (!candidateError.isEmpty() && result.error.isEmpty())
        result.error = candidateError; // still ok=true — degraded, not failed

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
    m_watcher.setFuture(QtConcurrent::run([this]() -> Result {
        return m_buildFn ? m_buildFn() : buildCatalog();
    }));
}

void CatalogAssembler::onBuildFinished()
{
    m_running = false;
    Q_EMIT runningChanged();
    const Result result = m_watcher.result();
    // plan §6: per-build timing line (build phase + swap apply, ms)
    fprintf(stderr, "SCPERF build=%lldms identities=%d ok=%d\n",
            (long long)m_buildClock.elapsed(),
            result.identities.size(), result.ok ? 1 : 0);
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
