/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "catalogstore.h"
#include "packagekitreader.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <functional>

namespace Catalog
{

// Available PackageKit IDs enrich installed artifacts or AppStream-claimed
// package names only; they never create catalog identities.
void mergePackageKitCandidates(QVector<AppIdentity> &identities,
                              const QVector<InstalledPackage> &candidates);

/*
    CatalogAssembler (M1 plan §4.4) — builds the real catalog and applies it
    to a CatalogStore.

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
    static Result buildCatalog(const QVector<InstalledPackage> &installedPackages,
                               const QVector<InstalledPackage> &availablePackages,
                               const QString &candidateError);
    void onPackagesReady(bool ok, const QVector<InstalledPackage> &installedPackages,
                         const QVector<InstalledPackage> &availablePackages,
                         const QString &candidateError);
    void onBuildFinished();
    void finishBuild(const Result &result);

    CatalogStore *m_store = nullptr;
    QFutureWatcher<Result> m_watcher;
    PackageKitReader m_packageReader;
    QElapsedTimer m_buildClock; // plan §6: per-build timing
    std::function<Result()> m_buildFn; // test seam; empty = real pipeline
    bool m_running = false;
    bool m_dirty = false;
};

} // namespace Catalog
