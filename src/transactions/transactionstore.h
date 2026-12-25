/*
 * TransactionStore — QML-exposed transaction state. Bridges catalog
 * identities (anchored by package name / flatpak ref, D1) to PackageKit and
 * Flatpak operations. See docs/M3_PLAN.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>
#include <QVariantMap>

#include "flatpakbridge.h"
#include "fwupdbridge.h"
#include "pkclient.h"
#include "snapbridge.h"

class TransactionStore : public QObject
{
    Q_OBJECT
    // PackageKit package name -> new version, from the last getUpdates()
    Q_PROPERTY(QVariantMap availableVersions READ availableVersions NOTIFY availableUpdatesChanged)
    // Package name -> {state: "queued"|"running"|"done"|"failed", progress: int}
    Q_PROPERTY(QVariantMap rowStates READ rowStates NOTIFY rowStatesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(bool needsReboot READ needsReboot NOTIFY needsRebootChanged)
    Q_PROPERTY(bool offlineUpdatesEnabled READ offlineUpdatesEnabled CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    // Flatpak refs with updates (from FlatpakBridge::listUpdates)
    Q_PROPERTY(QVariantList flatpakUpdates READ flatpakUpdates NOTIFY availableUpdatesChanged)
    // Snaps with a newer store revision (from SnapBridge::listUpdates)
    Q_PROPERTY(QVariantList snapUpdates READ snapUpdates NOTIFY availableUpdatesChanged)
    // Firmware updates (from FwupdBridge::listUpdates); applied per-device,
    // never part of the bulk app update chain
    Q_PROPERTY(QVariantList fwupdUpdates READ fwupdUpdates NOTIFY availableUpdatesChanged)
    // per-row update selection (Discover parity: every row checkable, all
    // checked after each check). Keys are the same store keys as rowStates:
    // Package name / "app/<name>/<arch>/<branch>" Flatpak ref.
    Q_PROPERTY(QVariantMap selectedKeys READ selectedKeys NOTIFY selectionChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool selectionInitialized READ selectionInitialized NOTIFY selectionChanged)
    // native (dnf/PackageKit) update rows — the Updates page collapses them
    // behind one "System packages" group row with an aggregate checkbox
    Q_PROPERTY(int nativeCount READ nativeCount NOTIFY availableUpdatesChanged)
    Q_PROPERTY(int nativeSelectedCount READ nativeSelectedCount NOTIFY selectionChanged)

public:
    explicit TransactionStore(QObject *parent = nullptr);

    void attach(PkClient *client);
    void attachFlatpak(FlatpakBridge *bridge);
    void attachSnap(SnapBridge *bridge);
    void attachFwupd(FwupdBridge *bridge);

    QVariantMap availableVersions() const;
    QVariantMap rowStates() const;
    QVariantList flatpakUpdates() const;
    QVariantList snapUpdates() const;
    QVariantList fwupdUpdates() const;
    QVariantMap selectedKeys() const;
    int selectedCount() const;
    bool selectionInitialized() const;
    int nativeCount() const;
    int nativeSelectedCount() const;
    bool busy() const;
    int progress() const;
    QString statusText() const;
    QString lastError() const;
    bool needsReboot() const;
    bool offlineUpdatesEnabled() const;

    Q_INVOKABLE void checkUpdates();   // refreshCache + getUpdates
    Q_INVOKABLE void updateAll();      // apply the selected update set
    // apply one flatpak update (detail/row activation)
    Q_INVOKABLE void updateFlatpakRef(const QString &ref);
    // M3.3: install/remove from the detail page. Native packages use PackageKit
    // (polkit prompt is the system agent's), flatpak through FlatpakTransaction.
    Q_INVOKABLE void installPackages(const QStringList &packageIds);
    Q_INVOKABLE void removePackages(const QStringList &packageIds);
    Q_INVOKABLE void updatePackages(const QStringList &packageIds);
    Q_INVOKABLE void installFlatpakRef(const QString &ref);
    Q_INVOKABLE void uninstallFlatpakRef(const QString &ref);
    // Snap: per-row apply (detail page / Updates row) + install/remove from
    // the detail page
    Q_INVOKABLE void updateSnap(const QString &name);
    Q_INVOKABLE void removeSnap(const QString &name);
    Q_INVOKABLE void installSnap(const QString &name);
    // Firmware: one device per operation (fwupd may reboot on completion)
    Q_INVOKABLE void applyFirmware(const QString &deviceId);
    // toggle one row's checkbox (Updates page, Right on a row)
    Q_INVOKABLE void toggleSelected(const QString &key);
    // check/uncheck every native (dnf) row at once — the group row's checkbox
    Q_INVOKABLE void setNativeSelection(bool selected);
    Q_INVOKABLE QString packageIdForName(const QString &packageName) const;

    // PackageKit package-id ("name;version;arch;data") -> package name.
    static QString packageNameFromId(const QString &packageId);

Q_SIGNALS:
    void availableUpdatesChanged();
    void selectionChanged();
    void rowStatesChanged();
    // A bulk update transaction succeeded — the installed set changed; the
    // host should refresh the catalog (Discover invalidates its backend
    // after transactions; without this the Updates page shows stale rows).
    // Also fired after install/remove single transactions (M3.3).
    void updatesApplied();
    // Any transaction (update/install/remove) reached a terminal state.
    void transactionFinished(bool success);
    void busyChanged(bool busy);
    void progressChanged(int percentage);
    void statusTextChanged();
    void lastErrorChanged();
    void needsRebootChanged(bool needed);
    void checkFinished(bool success);

private:
    void storeRowState(const QString &packageName, const QString &state, int progress);
    void setRowState(const QString &packageName, const QString &state, int progress);
    void finishCheck();
    void failCheck(const QString &message);
    void startFlatpakChain();
    void startSnapChain();
    void finishUpdateChain();
    void runFlatpakSingleOp(FlatpakBridge::Op op, const QString &ref);
    void runPkTransaction(const QStringList &packageIds, const QString &statusText,
        void (PkClient::*start)(const QStringList &));

    PkClient *m_client = nullptr;
    FlatpakBridge *m_flatpak = nullptr;
    SnapBridge *m_snap = nullptr;
    FwupdBridge *m_fwupd = nullptr;
    QVariantMap m_availableVersions; // name -> version
    QVariantMap m_rowStates;         // name -> state map
    QVariantMap m_idsByName;         // name -> latest package id
    // flatpak refs with a newer remote commit; the pending list is drained
    // one FlatpakTransaction at a time during updateAll(), mirroring how
    // Discover's FlatpakBackend serialises transactions
    QVariantList m_flatpakUpdates;
    QVariantList m_pendingFlatpak;
    bool m_flatpakBusy = false;
    QMetaObject::Connection m_flatpakOpConn;
    QVariantList m_snapUpdates;
    QVariantList m_fwupdUpdates;
    QVariantList m_pendingSnap;
    bool m_snapBusy = false;
    QMetaObject::Connection m_snapOpConn;
    QMetaObject::Connection m_fwupdOpConn;
    // selected update keys; empty + !m_selectionInitialized = everything
    QVariantMap m_selectedKeys;
    bool m_selectionInitialized = false;
    // one-shot connection for single install/remove transactions
    QMetaObject::Connection m_txConn;
    QMetaObject::Connection m_removeFailConn;
    QMetaObject::Connection m_flatpakSingleConn;
    int m_progress = 0;
    QString m_statusText;
    QString m_lastError;
    bool m_checking = false;
    // Qt::UniqueConnection asserts with lambda slots — tracked manually
    QMetaObject::Connection m_checkConn;
    // Phase-two guard of checkUpdates(): a failed get-updates never emits
    // updatesResolved, so the finished(!ok) signal must fail the check
    // instead of wedging m_checking (live: system repo lock held by a
    // concurrent dnf run froze every later Check press).
    QMetaObject::Connection m_updatesConn;
    QMetaObject::Connection m_updateConn;
    // updateAll() with no resolved ids yet: check first, then apply
    bool m_autoApplyAfterCheck = false;
};
