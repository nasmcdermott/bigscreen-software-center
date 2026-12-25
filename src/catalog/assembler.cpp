/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include <algorithm>
#include <QHash>
#include <QMultiHash>
#include <QSet>
#include "assembler.h"

#include "appstreampool.h"
#include "packagereader.h"
#include "packageresolver.h"

#include <QtConcurrent/QtConcurrentRun>

namespace Catalog
{

namespace
{
constexpr int ResolveChunkSize = 500;
constexpr int ChunkTimeoutMs = 60000;
}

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
            if (left->version != right->version)
                return left->version < right->version;
            return left->packageId < right->packageId;
        });
        return matches;
    };

    // A resolve/getUpdates result whose package-ID data field starts with
    // "installed:" reflects real installed state from the backend; only
    // those create installations (getUpdates carries the update type
    // instead and is never an installation marker).
    const auto isInstalled = [](const InstalledPackage *candidate) {
        return PackageKitReader::isInstalled(*candidate);
    };

    // Resolve twins carry the REAL installed EVR per name+arch; update
    // candidates only carry the available version. A candidate at or below
    // the installed EVR is a stale snapshot (applied out-of-band), not an
    // update.
    QHash<QString, QString> installedEvr;
    installedEvr.reserve(candidates.size());
    for (const InstalledPackage &r : candidates) {
        if (PackageKitReader::isInstalled(r)) {
            installedEvr.insert(r.name + u'/' + r.arch, r.version);
        }
    }

    const auto ensureInstallation = [](AppIdentity &identity, const QString &artifactId,
                                       const InstalledPackage *candidate) {
        Installation installation;
        installation.kind = ArtifactKind::PackageKit;
        installation.artifactKey = artifactId;
        installation.scope = Scope::System;
        installation.installedVersion = candidate->version;
        if (!identity.installations.contains(installation))
            identity.installations.append(installation);
    };

    const auto appendCandidate = [&installedEvr](Artifact &artifact, const InstalledPackage &candidate) {
        const QString instVersion = installedEvr.value(candidate.name + u'/' + candidate.arch);
        const bool genuineUpdate = candidate.updateCandidate
            && (instVersion.isEmpty() || rpmEvrCompare(candidate.version, instVersion) > 0);
        Version version;
        version.version = candidate.version;
        version.packageData = candidate.packageData;
        version.updateCandidate = genuineUpdate;
        version.updateKind = genuineUpdate ? candidate.updateKind : UpdateKind::None;
        auto existing = std::find_if(artifact.versions.begin(), artifact.versions.end(),
                                     [&version](const Version &item) {
            return item.version == version.version && item.packageData == version.packageData;
        });
        if (existing == artifact.versions.end()) {
            artifact.versions.append(version);
        } else if (genuineUpdate) {
            existing->updateCandidate = true;
            existing->updateKind = version.updateKind;
        } else if (existing->updateCandidate) {
            // self-heal: a rebuild's fresh resolve shows the update was
            // applied out-of-band — drop the stale flag
            existing->updateCandidate = false;
            existing->updateKind = UpdateKind::None;
        }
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
                if (isInstalled(candidate))
                    ensureInstallation(identity, artifact.id, candidate);
            }
        }

        // AppStream package claims may create artifacts only when PackageKit
        // confirms the package resolves; an "installed:" match also creates
        // the native installation. Package IDs remain exact transaction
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
                if (isInstalled(candidate))
                    ensureInstallation(identity, artifactId, candidate);
            }
        }
    }
}

// Snap resolve results behave like PackageKit candidates: they enrich known
// snap artifacts or confirm AppStream snap claims. A store snap with no
// installed instance creates an installable snap:<name> artifact.
void mergeSnapCandidates(QVector<AppIdentity> &identities,
                         const QVector<InstalledSnapRef> &candidates)
{
    QHash<QString, const InstalledSnapRef *> byName;
    byName.reserve(candidates.size());
    for (const InstalledSnapRef &candidate : candidates)
        byName.insert(candidate.name, &candidate);

    for (AppIdentity &identity : identities) {
        // enrich installed snap artifacts (available version/channel data)
        for (Artifact &artifact : identity.artifacts) {
            if (artifact.kind != ArtifactKind::Snap)
                continue;
            const auto it = byName.constFind(artifact.pkgName);
            if (it == byName.constEnd() || !it.value()->updateCandidate)
                continue;
            Version v;
            v.version = it.value()->updateVersion;
            v.sourceId = QStringLiteral("snap-store");
            v.updateCandidate = true;
            v.updateKind = UpdateKind::Stable;
            bool existing = false;
            for (Version &item : artifact.versions) {
                if (item.version == v.version) {
                    item.updateCandidate = true;
                    item.updateKind = v.updateKind;
                    existing = true;
                    break;
                }
            }
            if (!existing)
                artifact.versions.append(v);
        }

        // confirm AppStream snap claims
        for (const QString &snapName : identity.availableSnapNames) {
            const auto it = byName.constFind(snapName);
            if (it == byName.constEnd())
                continue;
            const InstalledSnapRef *candidate = it.value();
            const QString artifactId = QStringLiteral("snap:%1").arg(snapName);
            Artifact *artifact = nullptr;
            for (Artifact &existing : identity.artifacts)
                if (existing.id == artifactId)
                    artifact = &existing;
            if (!artifact) {
                Artifact created;
                created.kind = ArtifactKind::Snap;
                created.pkgName = snapName;
                created.branch = candidate->channel;
                created.id = artifactId;
                identity.artifacts.append(created);
                artifact = &identity.artifacts.last();
            }
            Version v;
            v.version = candidate->version;
            v.sourceId = QStringLiteral("snap-store");
            bool existing = false;
            for (Version &item : artifact->versions) {
                if (item.version == v.version) {
                    existing = true;
                    break;
                }
            }
            if (!existing)
                artifact->versions.append(v);
        }
    }
}

CatalogAssembler::CatalogAssembler(CatalogStore *store, QObject *parent)
    : QObject(parent)
    , m_store(store)
{
    connect(&m_watcher, &QFutureWatcher<LoadStage>::finished, this,
            &CatalogAssembler::onLoadFinished);
    connect(&m_candidateWatcher, &QFutureWatcher<Result>::finished, this,
            &CatalogAssembler::onCandidatesBuildFinished);
    connect(&m_packageReader, &PackageKitReader::updatesReady, this,
            &CatalogAssembler::onUpdateCandidatesReady);
    connect(&m_packageReader, &PackageKitReader::candidatesReady, this,
            &CatalogAssembler::onCandidatesReady);
}

CatalogAssembler::LoadStage CatalogAssembler::loadCatalog(
    const QVector<InstalledPackage> &updateCandidates)
{
    LoadStage stage;

    // 1. AppStream metadata pool (worker-thread confined)
    AppStreamPool pool;
    if (!pool.load(&stage.result.error))
        return stage; // ok=false, error filled

    // 2. Installed Flatpak state and update candidates are queried through
    // libflatpak. M3 explicitly permits update/network planning via its API.
    QVector<InstalledFlatpakRef> flatpakRefs;
    QString flatpakUpdateError;
    if (!flatpakInstalledRefs(&flatpakRefs, &stage.result.error, &flatpakUpdateError))
        return stage;

    // 2b. Installed snaps through snapd-qt. Failure degrades snap state the
    // same way the Flatpak update query failure degrades refresh markers.
    QVector<InstalledSnapRef> snapRefs;
    QString snapError;
    QString snapUpdateError;
    if (!snapInstalledRefs(&snapRefs, &snapError, &snapUpdateError)) {
        if (!stage.result.error.isEmpty())
            stage.result.error.append(QLatin1Char('\n'));
        stage.result.error.append(snapError);
    }

    // 3. Resolution into identities (plan §8 matrix). Installed native
    // package state is deliberately NOT enumerated (the getPackages D-Bus
    // flood gets the client disconnected by the broker and never recovers);
    // stage-2 resolve() over the names AppStream claims creates the native
    // artifacts and installations from the backend's own installed markers.
    const ResolverIndex index = buildResolverIndex(pool.desktopAppEntries());
    stage.result.identities =
        resolveCatalogWithSnaps(index, {}, flatpakRefs, snapRefs);

    // 4. Collect the exact package names the backend must confirm: every
    // AppStream-claimed native package name plus every installed native
    // artifact name. resolveCandidates() queries ONLY these names (Discover
    // parity) — full repository enumeration does not scale on any distro.
    QSet<QString> names;
    for (const AppIdentity &ai : stage.result.identities) {
        for (const Artifact &artifact : ai.artifacts)
            if (artifact.kind == ArtifactKind::PackageKit)
                names.insert(artifact.pkgName);
        for (const QString &pkg : ai.availablePkgNames)
            names.insert(pkg);
    }
    // Backend-designated update candidates must be resolvable too, even when
    // no AppStream component claims them (kernels, drivers, plugins):
    // otherwise the catalog cannot represent the backend's update set
    // (user report: PackageKit listed 40 update rows, the catalog 1).
    for (const InstalledPackage &candidate : updateCandidates)
        names.insert(candidate.name);
    stage.resolveNames = names.values();

    // Flatpak/snap update-query failures are warnings, not hard failures:
    // the installed state stays usable.
    if (!flatpakUpdateError.isEmpty())
        stage.result.error = QStringLiteral("Flatpak update query unavailable: %1")
                                 .arg(flatpakUpdateError);
    if (!snapUpdateError.isEmpty()) {
        if (!stage.result.error.isEmpty())
            stage.result.error.append(QLatin1Char('\n'));
        stage.result.error.append(QStringLiteral("Snap store update query unavailable: %1")
                                      .arg(snapUpdateError));
    }

    stage.result.ok = true;
    return stage;
}

CatalogAssembler::Result CatalogAssembler::mergeCandidates(
    const LoadStage &stage, const QVector<InstalledPackage> &resolved,
    const QStringList &extraWarnings)
{
    Result result = stage.result;

    // PackageKit resolve results enrich only AppStream-anchored or
    // already-installed package artifacts. A failed resolve degrades
    // available actions without discarding successfully loaded state.
    mergePackageKitCandidates(result.identities, resolved);

    QStringList warnings;
    if (!result.error.isEmpty())
        warnings.append(result.error);
    warnings.append(extraWarnings);
    if (!warnings.isEmpty())
        result.error = warnings.join(QLatin1Char('\n'));

    // resolution-only synthesis creates artifacts from AppStream <pkgname>/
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

// See assembler.h. Update candidates are installed-state confirmations;
// their update flags must survive even when a resolved twin created the
// identity first (live symptom: PackageKit listed 129 update packages, the
// Updates page showed only the handful AppStream anchors).
// rpmvercmp: one alphanumeric run comparison (both non-empty).
static int rpmvercmpRun(const QString &a, const QString &b)
{
    const bool aDigit = a[0].isDigit();
    const bool bDigit = b[0].isDigit();
    if (aDigit != bDigit) {
        return aDigit ? 1 : -1; // numeric beats alpha at the same position
    }
    if (aDigit) {
        // strip leading zeros, then the longer run is larger
        qsizetype ia = 0, ib = 0;
        while (ia < a.size() && a[ia] == u'0') ++ia;
        while (ib < b.size() && b[ib] == u'0') ++ib;
        const qsizetype na = a.size() - ia, nb = b.size() - ib;
        if (na != nb) {
            return na > nb ? 1 : -1;
        }
        while (ia < a.size()) {
            if (a[ia] != b[ib]) {
                return a[ia] > b[ib] ? 1 : -1;
            }
            ++ia; ++ib;
        }
        return 0;
    }
    const int c = QString::compare(a, b); // alpha: lexicographic
    if (c != 0) {
        return c > 0 ? 1 : -1;
    }
    return 0;
}

// rpmvercmp over a version-release string (no epoch): mirror of rpm's
// reference loop — skip separators, handle '~' (sorts before everything,
// including the end), compare alnum runs, numeric remainder beats alpha.
static int rpmvercmp(const QString &a, const QString &b)
{
    qsizetype ia = 0, ib = 0;
    while (ia < a.size() || ib < b.size()) {
        while (ia < a.size() && !a[ia].isLetterOrNumber()) ++ia;
        while (ib < b.size() && !b[ib].isLetterOrNumber()) ++ib;
        if (ia >= a.size() && ib >= b.size()) {
            return 0;
        }
        // rpm tilde rule: '~' sorts before everything, even the end
        if ((ia < a.size() && a[ia] == u'~') || (ib < b.size() && b[ib] == u'~')) {
            const bool aTilde = ia < a.size() && a[ia] == u'~';
            const bool bTilde = ib < b.size() && b[ib] == u'~';
            if (aTilde && bTilde) {
                ++ia; ++ib;
                continue;
            }
            return aTilde ? -1 : 1;
        }
        if (ia >= a.size()) {
            return b[ib].isDigit() ? -1 : 1;
        }
        if (ib >= b.size()) {
            return a[ia].isDigit() ? 1 : -1;
        }
        // runs never mix digits and alpha (rpm compares a digit run and an
        // alpha run as separate segments)
        const bool aDigitRun = a[ia].isDigit();
        const bool bDigitRun = b[ib].isDigit();
        qsizetype ea = ia, eb = ib;
        while (ea < a.size() && a[ea].isLetterOrNumber()
               && a[ea].isDigit() == aDigitRun) ++ea;
        while (eb < b.size() && b[eb].isLetterOrNumber()
               && b[eb].isDigit() == bDigitRun) ++eb;
        const int rc = rpmvercmpRun(a.mid(ia, ea - ia), b.mid(ib, eb - ib));
        if (rc != 0) {
            return rc;
        }
        ia = ea; ib = eb;
    }
    return 0;
}

// Compare two rpm EVR strings ("2:21.2.1-1.fc45"). Epochs compare
// numerically first (missing epoch = 0), then version-release via rpmvercmp.
int rpmEvrCompare(const QString &a, const QString &b)
{
    const qsizetype ca = a.indexOf(u':');
    const qsizetype cb = b.indexOf(u':');
    const bool hasEpochA = ca > 0;
    const bool hasEpochB = cb > 0;
    const long long ea = hasEpochA ? a.left(ca).toLongLong() : 0;
    const long long eb = hasEpochB ? b.left(cb).toLongLong() : 0;
    if (ea != eb) {
        return ea > eb ? 1 : -1;
    }
    const QString va = hasEpochA ? a.mid(ca + 1) : a;
    const QString vb = hasEpochB ? b.mid(cb + 1) : b;
    return rpmvercmp(va, vb);
}

void synthesizeWeakIdentities(QVector<AppIdentity> &identities,
                              const QVector<InstalledPackage> &candidates,
                              const QHash<QString, QString> &installedEvr)
{
    for (const InstalledPackage &candidate : candidates) {
        const bool installed = PackageKitReader::isInstalled(candidate);
        const QString key = candidate.name + u'/' + candidate.arch;
        // the resolve twin carries the REAL installed EVR; the update
        // candidate only carries the available one
        const QString instVersion = installedEvr.value(key);
        const bool genuineUpdate = candidate.updateCandidate
            && (instVersion.isEmpty() || rpmEvrCompare(candidate.version, instVersion) > 0);
        if (!installed && !genuineUpdate)
            continue;

        const QString id = QStringLiteral("pkg:") + candidate.name;
        AppIdentity *existing = nullptr;
        for (AppIdentity &ai : identities) {
            if (ai.id == id) {
                existing = &ai;
                break;
            }
        }

        if (existing) {
            if (!genuineUpdate) {
                // plain installed-state confirmation: the identity already
                // reflects it (stale snapshot case — candidate EVR equals the
                // installed EVR, the package was applied out-of-band). Drop
                // any stale update flag the previous snapshot left behind.
                for (Artifact &artifact : existing->artifacts) {
                    if (artifact.kind != ArtifactKind::PackageKit
                        || artifact.pkgName != candidate.name
                        || (!artifact.arch.isEmpty() && !candidate.arch.isEmpty()
                            && candidate.arch != artifact.arch))
                        continue;
                    for (Version &v : artifact.versions) {
                        if (v.version == candidate.version && v.updateCandidate) {
                            v.updateCandidate = false;
                            v.updateKind = UpdateKind::None;
                        }
                    }
                }
                continue;
            }
            for (Artifact &artifact : existing->artifacts) {
                if (artifact.kind != ArtifactKind::PackageKit
                    || artifact.pkgName != candidate.name
                    || (!artifact.arch.isEmpty() && !candidate.arch.isEmpty()
                        && candidate.arch != artifact.arch))
                    continue;
                auto version = std::find_if(artifact.versions.begin(),
                                            artifact.versions.end(),
                                            [&candidate](const Version &v) {
                    return v.version == candidate.version;
                });
                if (version == artifact.versions.end()) {
                    Version v;
                    v.version = candidate.version;
                    v.packageData = candidate.packageData;
                    v.updateCandidate = true;
                    v.updateKind = candidate.updateKind;
                    artifact.versions.append(v);
                } else {
                    version->updateCandidate = true;
                    version->updateKind = candidate.updateKind;
                }
                // an update implies an installed instance
                bool hasInstallation = false;
                for (const Installation &i : existing->installations) {
                    if (i.artifactKey == artifact.id) {
                        hasInstallation = true;
                        break;
                    }
                }
                if (!hasInstallation) {
                    Installation installation;
                    installation.kind = ArtifactKind::PackageKit;
                    installation.artifactKey = artifact.id;
                    installation.scope = Scope::System;
                    // the resolve twin's EVR is the installed one; the
                    // candidate's is the AVAILABLE one and must never fill
                    // the installed slot (user report: "X → X" rows)
                    installation.installedVersion = instVersion;
                    existing->installations.append(installation);
                }
            }
            continue;
        }

        AppIdentity synthesized;
        synthesized.id = id;
        synthesized.quality = IdentityQuality::Weak;
        synthesized.name = candidate.name;
        synthesized.appstreamCovered = false;
        Artifact artifact;
        artifact.kind = ArtifactKind::PackageKit;
        artifact.pkgName = candidate.name;
        artifact.arch = candidate.arch;
        artifact.id = QStringLiteral("package:%1:%2")
                          .arg(candidate.name, candidate.arch);
        Version version;
        version.version = candidate.version;
        version.packageData = candidate.packageData;
        version.updateCandidate = genuineUpdate;
        version.updateKind = genuineUpdate ? candidate.updateKind : UpdateKind::None;
        artifact.versions.append(version);
        synthesized.artifacts.append(artifact);
        Installation installation;
        installation.kind = ArtifactKind::PackageKit;
        installation.artifactKey = artifact.id;
        installation.scope = Scope::System;
        // resolve twin's EVR — never the candidate's (available) version
        installation.installedVersion = instVersion;
        synthesized.installations.append(installation);
        identities.append(synthesized);
    }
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
        // test/error-path seam: the injected function replaces the whole
        // pipeline; its result goes straight to finishBuild.
        m_seamBuild = true;
        m_watcher.setFuture(QtConcurrent::run([fn = m_buildFn]() -> LoadStage {
            LoadStage stage;
            stage.result = fn();
            return stage;
        }));
        return;
    }
    m_packageReader.readPackages();
}

void CatalogAssembler::onUpdateCandidatesReady(
    bool ok, const QVector<InstalledPackage> &updateCandidates,
    const QString &candidateError)
{
    // A failed/degraded update query never aborts the build outright when it
    // timed out: the AppStream-driven catalog and Flatpak state stay usable
    // and the failure is surfaced as a warning. Only a query that could not
    // run at all aborts (last-good preservation below).
    if (!ok && !candidateError.contains(QLatin1String("timed out"))) {
        Result result;
        result.error = candidateError;
        finishBuild(result); // preserve the last-good catalog
        return;
    }
    m_pendingCandidateError = candidateError;
    m_pendingUpdateCandidates = updateCandidates;
    m_watcher.setFuture(QtConcurrent::run(
        [updateCandidates]() -> LoadStage {
            return loadCatalog(updateCandidates);
        }));
}

void CatalogAssembler::onLoadFinished()
{
    const LoadStage stage = m_watcher.result();
    if (m_seamBuild) {
        m_seamBuild = false;
        finishBuild(stage.result);
        return;
    }
    if (!stage.result.ok) {
        finishBuild(stage.result); // preserve the last-good catalog
        return;
    }
    m_pendingStage = stage;

    // Both backend confirmations run independently; whichever finishes last
    // launches the merge worker, so one backend's failure never blocks the
    // other's availability data.
    m_pendingResolved.clear();
    m_pkResolveError.clear();
    m_pkResolveOk = true;
    if (stage.resolveNames.isEmpty())
        maybeStartMerge();
    else
        m_packageReader.resolveCandidates(stage.resolveNames);
}

void CatalogAssembler::onCandidatesReady(bool ok,
                                         const QVector<InstalledPackage> &resolved,
                                         const QString &error)
{
    m_pkResolveOk = ok;
    m_pkResolveError = error;
    m_pendingResolved = resolved;
    maybeStartMerge();
}

void CatalogAssembler::maybeStartMerge()
{
    const LoadStage stage = std::move(m_pendingStage);
    m_pendingStage = LoadStage{};
    QStringList warnings;
    if (!m_pendingCandidateError.isEmpty()) {
        warnings.append(m_pendingCandidateError);
        m_pendingCandidateError.clear();
    }
    if (!m_pkResolveOk && !m_pkResolveError.isEmpty())
        warnings.append(m_pkResolveError); // resolve failure degrades available actions

    QVector<InstalledPackage> allCandidates = m_pendingUpdateCandidates;
    m_pendingUpdateCandidates.clear();
    allCandidates += m_pendingResolved;
    const QVector<InstalledPackage> resolved = allCandidates;
    m_pendingResolved.clear();
    QHash<QString, QString> installedEvr;
    installedEvr.reserve(resolved.size());
    for (const InstalledPackage &r : resolved) {
        if (PackageKitReader::isInstalled(r)) {
            installedEvr.insert(r.name + u'/' + r.arch, r.version);
        }
    }
    m_candidateWatcher.setFuture(QtConcurrent::run(
        [stage, resolved, installedEvr, warnings]() -> Result {
            Result result = mergeCandidates(stage, resolved, warnings);
            synthesizeWeakIdentities(result.identities, resolved, installedEvr);

            // Remove unbacked install sources synthesized from AppStream.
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
            return result;
        }));
}

void CatalogAssembler::onCandidatesBuildFinished()
{
    finishBuild(m_candidateWatcher.result());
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
