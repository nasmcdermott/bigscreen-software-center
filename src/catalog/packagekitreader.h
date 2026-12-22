/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "packagereader.h"

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>

namespace PackageKit
{
class Transaction;
}

namespace Catalog
{

/*
    Asynchronous, read-only native-package queries through PackageKit.
    Transactions stay on the reader's owning thread; only the resulting
    value objects are passed to the catalog worker.

    NO full installed-package enumeration: getPackages floods the client
    with one D-Bus signal per package, and on hosts with a busy session bus
    the broker disconnects the peer when it cannot keep up — every further
    PackageKit call in the process then fails ("Not connected to D-Bus
    server"), because Qt never re-establishes a dropped D-Bus connection.
    Instead:
      - the update set comes from the bounded getUpdates() query, and
      - installed/available state comes from resolveCandidates(), which
        resolves only the package names AppStream actually claims, exactly
        like desktop Discover. A resolved package whose ID data field
        starts with "installed:" is installed; "available:" is a candidate.
    Package IDs remain exact transaction inputs; the backend-defined fourth
    field is never treated as a source identifier.
*/
class PackageKitReader : public QObject
{
    Q_OBJECT
public:
    explicit PackageKitReader(QObject *parent = nullptr);

    // The backend's authoritative update set (bounded GetUpdates query).
    void readPackages();

    // Resolve a bounded list of AppStream-claimed package names to exact
    // package IDs and versions, carrying the backend's installed/available
    // state in the package-ID data field. Chunked internally; one
    // candidatesReady emission per call. Read-only, like every other query.
    void resolveCandidates(const QStringList &names);

    // Parse the standard PackageKit package ID form:
    // name;version;architecture;data. Exposed for deterministic unit tests.
    static bool parsePackageId(const QString &packageId, InstalledPackage *package);

    // A resolved/updated package is installed when its ID data field marks
    // it so ("installed:<repo>"). Update candidates from GetUpdates carry
    // the update type instead ("<type>:<repo>") and are never installations.
    static bool isInstalled(const InstalledPackage &package);

Q_SIGNALS:
    // Emitted once per readPackages() call with the backend's update set.
    // ok=false means the query could not run at all (candidateError filled).
    void updatesReady(bool ok, const QVector<Catalog::InstalledPackage> &updateCandidates,
                      const QString &error);
    // Emitted once per resolveCandidates() call with the resolved matches.
    void candidatesReady(bool ok, const QVector<Catalog::InstalledPackage> &resolved,
                         const QString &error);

private:
    void startUpdatesQuery();
    void startWhenDaemonReady();
    void resolveNextChunk();
    void finishResolve(const QString &error);
    void recordCandidateError(const QString &error);

    static constexpr int DaemonWaitMs = 5000;

    QPointer<PackageKit::Transaction> m_transaction;
    bool m_waitingForDaemon = false;
    QVector<InstalledPackage> m_updateCandidates;
    QString m_queryError;
    QString m_candidateError;

    // resolveCandidates state
    bool m_resolving = false;
    QStringList m_resolveNames;
    int m_resolveIndex = 0;
    QVector<InstalledPackage> m_resolvedPackages;
    QString m_resolveError;
};

} // namespace Catalog
