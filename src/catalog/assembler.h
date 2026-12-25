/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "catalogstore.h"
#include "packagekitreader.h"
#include "snapreader.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QStringList>
#include <functional>

namespace Catalog
{

// Available PackageKit IDs enrich installed artifacts or AppStream-claimed
// package names only; they never create catalog identities. A resolved
// package whose ID data field marks it installed ("installed:<repo>")
// additionally creates the canonical native installation for its artifact.
void mergePackageKitCandidates(QVector<AppIdentity> &identities,
                              const QVector<InstalledPackage> &candidates);

// Snap candidates follow the same rule: they enrich installed snap artifacts
// or confirm AppStream snap claims (snap:<name> artifacts); never listings.
void mergeSnapCandidates(QVector<AppIdentity> &identities,
                         const QVector<InstalledSnapRef> &candidates);

// Backend-designated update candidates and resolved names synthesize ONE
// weak "pkg:<name>" identity per installed native package the catalog would
// otherwise not represent (kernels, drivers, CLI tools). An update candidate
// is installed-state confirmation on its own — GetUpdates only lists updates
// for installed packages — even though its package-ID data field names the
// repository. Its update flag merges into an already-synthesized identity
// instead of being dropped, so every GetUpdates row is representable.
// A candidate is only flagged as an update when its EVR compares strictly
// newer than the resolve twin's installed EVR (stale snapshots after an
// out-of-band upgrade previously showed "X → X" rows and would reinstall).
void synthesizeWeakIdentities(QVector<AppIdentity> &identities,
                              const QVector<InstalledPackage> &candidates,
                              const QHash<QString, QString> &installedEvr = {});

// rpm version comparison (rpmvercmp): epoch-prefixed EVR strings, e.g.
// "2:21.2.1-1.fc45". Returns <0 / 0 / >0. Units tests pin the classic
// ordering rules (segments, numeric vs alpha, leading zeros).
int rpmEvrCompare(const QString &a, const QString &b);

/*
    CatalogAssembler (M1 plan §4.4) — builds the real catalog and applies it
    to a CatalogStore.

    Pipeline (Discover parity): installed state + the backend's update set
    come from PackageKit; the AppStream pool then yields identities and the
    exact set of native package names it claims; PackageKit resolve()
    confirms ONLY those names (full not-installed enumeration does not scale
    on any distro with large repositories); the confirmed candidates merge
    into the identities. Flatpak state comes from libflatpak.

    Threading contract (plan §6.7): pool load, metadata parsing and the
    resolver run on ONE worker thread (QtConcurrent); the pool object is
    created and used only there. The result crosses back as a value; the
    store is mutated on the assembler's home (GUI) thread, so change
    records and, in turn, all QAbstractItemModel notifications are emitted
    on the GUI thread.

    Refresh policy (plan §6.7): triggers are explicit calls (startup, the
    Updates page check). At most one build runs at a time; a request during
    a running build sets a dirty flag that triggers exactly one follow-up
    build. On failure the store keeps its previous contents (last-good,
    plan §7).
*/
class CatalogAssembler : public QObject
{
    Q_OBJECT
public:
    struct Result {
        bool ok = false;
        QString error;
        QVector<AppIdentity> identities;
    };

    // Stage-1 worker output: the loaded identities plus the exact PackageKit
    // names to confirm in stage 2. Snap Store browsing stays in SnapStoreModel;
    // catalog assembly must not serialize network lookups for AppStream claims.
    struct LoadStage {
        Result result;
        QStringList resolveNames;
        // backend-designated update candidate names: resolved alongside the
        // AppStream-claimed set so update-bearing packages are representable
        QStringList updateNames;
    };

    explicit CatalogAssembler(CatalogStore *store, QObject *parent = nullptr);

    // true while a build runs on the worker thread (M2 task 3: QML loading
    // states bind to this instead of guessing)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    bool running() const { return m_running; }

    // test/error-path seam: replaces the real build pipeline. The function
    // runs on the worker thread and must be pure with respect to GUI state.
    void setBuildFunction(std::function<Result()> fn);

    void assemble();

Q_SIGNALS:
    void finished(bool ok, const QString &error);
    void runningChanged();

private:
    static LoadStage loadCatalog(
        const QVector<InstalledPackage> &updateCandidates = {});
    static Result mergeCandidates(const LoadStage &stage,
                                  const QVector<InstalledPackage> &resolved,
                                  const QStringList &extraWarnings);    void onUpdateCandidatesReady(bool ok, const QVector<InstalledPackage> &updateCandidates,
                                 const QString &candidateError);
    void onLoadFinished();
    void onCandidatesReady(bool ok, const QVector<InstalledPackage> &resolved,
                           const QString &error);
    void onCandidatesBuildFinished();
    void maybeStartMerge();
    void finishBuild(const Result &result);

    CatalogStore *m_store = nullptr;
    QFutureWatcher<LoadStage> m_watcher;
    QFutureWatcher<Result> m_candidateWatcher;
    PackageKitReader m_packageReader;
    QElapsedTimer m_buildClock; // plan §6: per-build timing
    std::function<Result()> m_buildFn; // test seam; empty = real pipeline
    bool m_running = false;
    bool m_dirty = false;
    bool m_seamBuild = false;
    LoadStage m_pendingStage;
    QString m_pendingCandidateError;
    QVector<InstalledPackage> m_pendingUpdateCandidates;

    QString m_pkResolveError;
    bool m_pkResolveOk = false;
    QVector<InstalledPackage> m_pendingResolved;
};

} // namespace Catalog
