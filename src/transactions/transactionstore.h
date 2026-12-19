/*
 * TransactionStore — QML-exposed transaction state. Bridges catalog
 * identities (anchored by rpm name / flatpak ref, D1) to PackageKit and
 * Flatpak operations. See docs/M3_PLAN.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>
#include <QVariantMap>

#include "flatpakbridge.h"
#include "pkclient.h"

class TransactionStore : public QObject
{
    Q_OBJECT
    // rpm name -> new version, from the last getUpdates()
    Q_PROPERTY(QVariantMap availableVersions READ availableVersions NOTIFY availableUpdatesChanged)
    // rpm name -> {state: "queued"|"running"|"done"|"failed", progress: int}
    Q_PROPERTY(QVariantMap rowStates READ rowStates NOTIFY rowStatesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(bool needsReboot READ needsReboot NOTIFY needsRebootChanged)
    Q_PROPERTY(bool offlineUpdatesEnabled READ offlineUpdatesEnabled CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    // flatpak refs with a newer remote commit (from FlatpakBridge::listUpdates)
    Q_PROPERTY(QVariantList flatpakUpdates READ flatpakUpdates NOTIFY availableUpdatesChanged)
    // per-row update selection (Discover parity: every row checkable, all
    // checked after each check). Keys are the same store keys as rowStates:
    // rpm name / "app/<name>/<arch>/<branch>" flatpak ref.
    Q_PROPERTY(QVariantMap selectedKeys READ selectedKeys NOTIFY selectionChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool selectionInitialized READ selectionInitialized NOTIFY selectionChanged)

public:
    explicit TransactionStore(QObject *parent = nullptr);

    void attach(PkClient *client);
    void attachFlatpak(FlatpakBridge *bridge);

    QVariantMap availableVersions() const;
    QVariantMap rowStates() const;
    QVariantList flatpakUpdates() const;
    QVariantMap selectedKeys() const;
    int selectedCount() const;
    bool selectionInitialized() const;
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
    // M3.3: install/remove from the detail page. rpm goes through PackageKit
    // (polkit prompt is the system agent's), flatpak through FlatpakTransaction.
    Q_INVOKABLE void installPackages(const QStringList &packageIds);
    Q_INVOKABLE void removePackages(const QStringList &packageIds);
    Q_INVOKABLE void updatePackages(const QStringList &packageIds);
    Q_INVOKABLE void installFlatpakRef(const QString &ref);
    Q_INVOKABLE void uninstallFlatpakRef(const QString &ref);
    // toggle one row's checkbox (Updates page, Right on a row)
    Q_INVOKABLE void toggleSelected(const QString &key);
    Q_INVOKABLE QString packageIdForName(const QString &rpmName) const;

    // PackageKit package-id ("name;version;arch;repo") -> rpm name.
    static QString rpmNameFromId(const QString &packageId);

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
    void storeRowState(const QString &rpmName, const QString &state, int progress);
    void setRowState(const QString &rpmName, const QString &state, int progress);
    void finishCheck();
    void startFlatpakChain();
    void finishUpdateChain();
    void runFlatpakSingleOp(FlatpakBridge::Op op, const QString &ref);
    void runPkTransaction(const QStringList &packageIds, const QString &statusText,
        void (PkClient::*start)(const QStringList &));

    PkClient *m_client = nullptr;
    FlatpakBridge *m_flatpak = nullptr;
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
    QMetaObject::Connection m_updateConn;
    // updateAll() with no resolved ids yet: check first, then apply
    bool m_autoApplyAfterCheck = false;
};
