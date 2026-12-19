/*
 * PkClient — PackageKit client mirroring Plasma Discover's desktop update
 * flow. See docs/M3_PLAN.md for the flow and polkit rationale.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QDBusPendingCallWatcher>
#include <QObject>
#include <QStringList>
#include <QVariantList>

#include <functional>

#include <PackageKit/Daemon>
#include <PackageKit/Offline>
#include <PackageKit/Transaction>

/*
 * One PackageKit transaction at a time (the Updates UI is a single bulk
 * operation, same as Discover's PackageKitUpdater). Callers drive this via
 * signals; nothing here touches the catalog — identity mapping happens in
 * TransactionStore.
 */
class PkClient : public QObject
{
    Q_OBJECT
    // An offline update is scheduled; the UI shows a "reboot to apply" state.
    Q_PROPERTY(bool needsReboot READ needsReboot NOTIFY needsRebootChanged)
    // Packages are downloaded and staged for the next boot.
    Q_PROPERTY(bool updatePrepared READ updatePrepared NOTIFY offlineStateChanged)
    // /etc/PackageKit/PackageKit.conf UseOfflineUpdates=true
    Q_PROPERTY(bool offlineUpdatesEnabled READ offlineUpdatesEnabled CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    // Injectable PackageKit operation boundary. Production uses the default
    // constructor and PackageKitQt; tests provide callbacks that record the
    // requested operations and complete them deterministically without a
    // PackageKit DBus daemon or real system transactions.
    struct TestOperations {
        using ResolveCompletion = std::function<void(const QStringList &, bool)>;
        std::function<void()> refreshCache;
        std::function<void()> getUpdates;
        std::function<void(const QStringList &)> updatePackages;
        std::function<void(const QStringList &)> installPackages;
        std::function<void(const QStringList &)> removePackages;
        std::function<void(const QStringList &, ResolveCompletion)> resolveInstalled;
    };

    explicit PkClient(QObject *parent = nullptr);
    explicit PkClient(TestOperations operations, QObject *parent = nullptr);

    bool needsReboot() const;
    bool updatePrepared() const;
    bool offlineUpdatesEnabled() const;
    bool busy() const;

    Q_INVOKABLE void refreshCache();
    Q_INVOKABLE void getUpdates();
    Q_INVOKABLE void updatePackageIds(const QStringList &packageIds);
    Q_INVOKABLE void installPackageIds(const QStringList &packageIds);
    Q_INVOKABLE void removePackageIds(const QStringList &packageIds);
    // resolve installed package ids for the given rpm NAMES, then remove —
    // the dnf5 backend rejects NEVRA ids whose repo field is empty
    // ("No packages found"), so removes must go through PackageKit's own
    // resolve output (Discover resolves before removing the same way)
    Q_INVOKABLE void resolveThenRemove(const QStringList &rpmNames);
    Q_INVOKABLE void refreshOfflineState();
    Q_INVOKABLE void requestReboot();

Q_SIGNALS:
    void needsRebootChanged(bool needed);
    void offlineStateChanged();
    void busyChanged(bool busy);
    void progressChanged(int percentage); // 0..100, 101 = unknown
    void statusChanged(int status);       // PackageKit::Transaction::Status
    void errorOccurred(int code, const QString &details);
    void finished(bool success, uint runtime);
    void updatesResolved(const QVariantList &packageIds);
    void resolvedForRemoval(const QStringList &packageIds);
    void offlineTriggered(bool ok);

private:
    bool startTransaction(PackageKit::Transaction *t);

    // resolve phase of resolveThenRemove(): the generic finished() signal is
    // suppressed for that transaction so consumers' one-transaction flows
    // only see the real remove
    bool m_resolvePhase = false;

    PackageKit::Offline *m_offline = nullptr;
    PackageKit::Transaction *m_transaction = nullptr;
    QStringList m_updates;
    bool m_offlineUpdatesEnabled = false;
    bool m_needsReboot = false;
    bool m_updatePrepared = false;
    TestOperations m_testOperations;
    bool m_usingTestOperations = false;
};
