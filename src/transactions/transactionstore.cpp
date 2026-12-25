/*
 * TransactionStore — QML-exposed transaction state. See transactionstore.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "transactionstore.h"

#include <QTimer>

namespace
{
// libdnf reports a plain lock conflict when the user (or another session)
// runs dnf while PackageKit queries the system; show that instead of the
// raw daemon text (live report: "Could not check for updates: failed to
// acquire system repo lock for reading" while dnf upgrade was running).
QString friendlyError(const QString &details)
{
    const QString folded = details.toCaseFolded();
    if (folded.contains(QLatin1String("lock"))
        && (folded.contains(QLatin1String("repo"))
            || folded.contains(QLatin1String("acquire"))
            || folded.contains(QLatin1String("dnf"))))
        return QStringLiteral("Another package manager (dnf) is using the system. "
                              "Wait for it to finish, then check again.");
    return details;
}

// PackageKit Status enum -> short UI text (subset; unknown statuses map to "")
QString statusToText(int status)
{
    switch (status) {
    case PackageKit::Transaction::StatusDownload:
        return QStringLiteral("Downloading");
    case PackageKit::Transaction::StatusUpdate:
        return QStringLiteral("Updating");
    case PackageKit::Transaction::StatusInstall:
        return QStringLiteral("Installing");
    case PackageKit::Transaction::StatusRemove:
        return QStringLiteral("Removing");
    case PackageKit::Transaction::StatusRefreshCache:
        return QStringLiteral("Refreshing cache");
    case PackageKit::Transaction::StatusCommit:
        return QStringLiteral("Applying changes");
    case PackageKit::Transaction::StatusTestCommit:
        return QStringLiteral("Verifying");
    case PackageKit::Transaction::StatusCleanup:
        return QStringLiteral("Cleaning up");
    default:
        return QString();
    }
}
}

TransactionStore::TransactionStore(QObject *parent)
    : QObject(parent)
{
}

void TransactionStore::attach(PkClient *client)
{
    Q_ASSERT(!m_client && client);
    m_client = client;

    connect(client, &PkClient::busyChanged, this, [this](bool busy) {
        if (!busy) {
            m_statusText.clear();
            Q_EMIT statusTextChanged();
        }
        Q_EMIT busyChanged(busy);
    });
    connect(client, &PkClient::progressChanged, this, [this](int p) {
        m_progress = p;
        Q_EMIT progressChanged(p);
        // Snapshot keys BEFORE mutating: per-row setRowState while iterating
        // m_rowStates (insert + synchronous rowStatesChanged → QML re-entry)
        // dangled the iterator — SIGSEGV, core dump 20:00:20. Batch instead:
        // collect, mutate, emit once.
        QStringList running;
        for (auto it = m_rowStates.constBegin(); it != m_rowStates.constEnd(); ++it) {
            if (it.value().toMap().value(QStringLiteral("state")) == QStringLiteral("running")) {
                running.append(it.key());
            }
        }
        if (running.isEmpty()) {
            return;
        }
        for (const QString &name : std::as_const(running)) {
            storeRowState(name, QStringLiteral("running"), p);
        }
        Q_EMIT rowStatesChanged();
    });
    connect(client, &PkClient::statusChanged, this, [this](int status) {
        const QString text = statusToText(status);
        if (text != m_statusText) {
            m_statusText = text;
            Q_EMIT statusTextChanged();
        }
    });
    connect(client, &PkClient::needsRebootChanged, this, [this](bool needed) {
        Q_EMIT needsRebootChanged(needed);
    });
    connect(client, &PkClient::errorOccurred, this, [this](int, const QString &details) {
        qWarning("SCERR pk error: %s", details.toUtf8().constData());
        const QString message = friendlyError(details);
        if (message != m_lastError) {
            m_lastError = message;
            Q_EMIT lastErrorChanged();
        }
        // Batch the failure marking: collect, mutate, emit once (see the
        // progressChanged handler note).
        QStringList running;
        for (auto it = m_rowStates.constBegin(); it != m_rowStates.constEnd(); ++it) {
            if (it.value().toMap().value(QStringLiteral("state")) == QStringLiteral("running")) {
                running.append(it.key());
            }
        }
        for (const QString &name : std::as_const(running)) {
            storeRowState(name, QStringLiteral("failed"), 0);
        }
        if (!running.isEmpty()) {
            Q_EMIT rowStatesChanged();
        }
        m_statusText = details;
        Q_EMIT statusTextChanged();
    });
    connect(client, &PkClient::updatesResolved, this, [this](const QVariantList &packageIds) {
        m_availableVersions.clear();
        m_idsByName.clear();
        for (const QVariant &idVar : packageIds) {
            const QString id = idVar.toString();
            const QString name = packageNameFromId(id);
            if (name.isEmpty()) {
                continue;
            }
            const QStringList parts = id.split(u';');
            const QString version = parts.size() > 1 ? parts.at(1) : QString();
            // Multiple repos can offer the same package: keep the last one,
            // mirroring Discover's "latest wins" ordering from getUpdates.
            m_availableVersions.insert(name, version);
            m_idsByName.insert(name, id);
        }
        // Flatpak half of the check (Discover consults both backends):
        // list_installed_refs_for_update does network I/O on the worker
        // thread; checkFinished fires from finishCheck() when it lands.
        qWarning("SCFLAT pk updatesResolved ids=%d flatpak=%d",
            m_idsByName.size(), m_flatpak ? 1 : 0);
        // the get-updates transaction is over — its failure guard is done
        if (m_updatesConn) {
            disconnect(m_updatesConn);
            m_updatesConn = {};
        }
        if (m_flatpak) {
            m_flatpak->listUpdates();
        } else {
            finishCheck();
        }
    });
}

void TransactionStore::attachFlatpak(FlatpakBridge *bridge)
{
    Q_ASSERT(!m_flatpak && bridge);
    m_flatpak = bridge;

    connect(bridge, &FlatpakBridge::updatesResolved, this, [this](const QVariantList &updates) {
        qWarning("SCFLAT store flatpakUpdatesResolved count=%d checking=%d",
            updates.size(), m_checking ? 1 : 0);
        if (m_checking) {
            m_flatpakUpdates = updates;
            if (m_snap)
                m_snap->listUpdates(); // next backend in the check chain
            else
                finishCheck();
        }
    });
}

void TransactionStore::attachSnap(SnapBridge *bridge)
{
    Q_ASSERT(!m_snap && bridge);
    m_snap = bridge;

    connect(bridge, &SnapBridge::updatesResolved, this, [this](const QVariantList &updates) {
        qWarning("SCSNAP store snapUpdatesResolved count=%d checking=%d",
            updates.size(), m_checking ? 1 : 0);
        if (m_checking) {
            m_snapUpdates = updates;
            if (m_fwupd)
                m_fwupd->listUpdates(); // last backend in the check chain
            else
                finishCheck();
        }
    });
    connect(bridge, &SnapBridge::errorOccurred, this, [this](const QString &message) {
        qWarning("SCERR snap error: %s", message.toUtf8().constData());
        if (m_lastError != message) {
            m_lastError = message;
            Q_EMIT lastErrorChanged();
        }
    });
}

void TransactionStore::attachFwupd(FwupdBridge *bridge)
{
    Q_ASSERT(!m_fwupd && bridge);
    m_fwupd = bridge;

    connect(bridge, &FwupdBridge::updatesResolved, this, [this](const QVariantList &updates) {
        qWarning("SCFWUP store fwupdUpdatesResolved count=%d checking=%d",
            updates.size(), m_checking ? 1 : 0);
        if (m_checking) {
            m_fwupdUpdates = updates;
            finishCheck();
        }
    });
    connect(bridge, &FwupdBridge::errorOccurred, this, [this](const QString &message) {
        qWarning("SCERR fwupd error: %s", message.toUtf8().constData());
        if (m_lastError != message) {
            m_lastError = message;
            Q_EMIT lastErrorChanged();
        }
    });
}

void TransactionStore::finishCheck()
{
    if (m_updatesConn) {
        disconnect(m_updatesConn);
        m_updatesConn = {};
    }
    m_checking = false;
    // Discover parity: every row starts checked after each check
    m_selectedKeys.clear();
    for (auto it = m_idsByName.constBegin(); it != m_idsByName.constEnd(); ++it) {
        m_selectedKeys.insert(it.key(), true);
    }
    for (const QVariant &uVar : std::as_const(m_flatpakUpdates)) {
        const QString ref = uVar.toMap().value(QStringLiteral("ref")).toString();
        if (!ref.isEmpty()) {
            m_selectedKeys.insert(ref, true);
        }
    }
    for (const QVariant &uVar : std::as_const(m_snapUpdates)) {
        const QString name = uVar.toMap().value(QStringLiteral("name")).toString();
        if (!name.isEmpty()) {
            m_selectedKeys.insert(QStringLiteral("snap:") + name, true);
        }
    }
    m_selectionInitialized = !m_selectedKeys.isEmpty();
    Q_EMIT selectionChanged();
    Q_EMIT availableUpdatesChanged();
    Q_EMIT checkFinished(true);
    if (m_autoApplyAfterCheck) {
        m_autoApplyAfterCheck = false;
        if (!m_idsByName.isEmpty() || !m_flatpakUpdates.isEmpty())
            updateAll(); // the user pressed Update all before ids resolved
    }
}

QVariantMap TransactionStore::availableVersions() const
{
    return m_availableVersions;
}

QVariantMap TransactionStore::rowStates() const
{
    return m_rowStates;
}

QVariantList TransactionStore::flatpakUpdates() const
{
    return m_flatpakUpdates;
}

QVariantList TransactionStore::snapUpdates() const
{
    return m_snapUpdates;
}

QVariantList TransactionStore::fwupdUpdates() const
{
    return m_fwupdUpdates;
}

QVariantMap TransactionStore::selectedKeys() const
{
    return m_selectedKeys;
}

int TransactionStore::selectedCount() const
{
    return m_selectedKeys.size();
}

int TransactionStore::nativeCount() const
{
    return m_idsByName.size();
}

int TransactionStore::nativeSelectedCount() const
{
    int n = 0;
    for (auto it = m_idsByName.constBegin(); it != m_idsByName.constEnd(); ++it) {
        if (m_selectedKeys.value(it.key()) == true) {
            ++n;
        }
    }
    return n;
}

void TransactionStore::setNativeSelection(bool selected)
{
    bool changed = false;
    for (auto it = m_idsByName.constBegin(); it != m_idsByName.constEnd(); ++it) {
        if (selected) {
            if (m_selectedKeys.value(it.key()) != true) {
                m_selectedKeys.insert(it.key(), true);
                changed = true;
            }
        } else if (m_selectedKeys.remove(it.key()) > 0) {
            changed = true;
        }
    }
    if (changed) {
        Q_EMIT selectionChanged();
    }
}

bool TransactionStore::selectionInitialized() const
{
    return m_selectionInitialized;
}

void TransactionStore::toggleSelected(const QString &key)
{
    if (key.isEmpty()) {
        return;
    }
    if (m_selectedKeys.contains(key)) {
        m_selectedKeys.remove(key);
    } else {
        m_selectedKeys.insert(key, true);
    }
    Q_EMIT selectionChanged();
}

bool TransactionStore::busy() const
{
    return m_flatpakBusy || m_snapBusy || (m_client && m_client->busy());
}

int TransactionStore::progress() const
{
    return m_progress;
}

QString TransactionStore::statusText() const
{
    return m_statusText;
}

QString TransactionStore::lastError() const
{
    return m_lastError;
}

bool TransactionStore::needsReboot() const
{
    return m_client && m_client->needsReboot();
}

bool TransactionStore::offlineUpdatesEnabled() const
{
    return m_client && m_client->offlineUpdatesEnabled();
}

QString TransactionStore::packageNameFromId(const QString &packageId)
{
    // "name;version;arch;data" — field semantics are backend-defined.
    const int semi = packageId.indexOf(u';');
    return semi > 0 ? packageId.left(semi) : QString();
}

void TransactionStore::storeRowState(const QString &packageName, const QString &state, int progress)
{
    QVariantMap s;
    s.insert(QStringLiteral("state"), state);
    s.insert(QStringLiteral("progress"), progress);
    m_rowStates.insert(packageName, s);
}

void TransactionStore::setRowState(const QString &packageName, const QString &state, int progress)
{
    QVariantMap s;
    s.insert(QStringLiteral("state"), state);
    s.insert(QStringLiteral("progress"), progress);
    if (m_rowStates.value(packageName) == s) {
        return;
    }
    m_rowStates.insert(packageName, s);
    Q_EMIT rowStatesChanged();
}

void TransactionStore::checkUpdates()
{
    if (!m_client || m_client->busy() || m_checking || m_flatpakBusy || m_snapBusy) {
        qWarning("SCCHECK checkUpdates blocked: client=%d clientBusy=%d checking=%d "
                 "flatpakBusy=%d snapBusy=%d",
                 m_client ? 1 : 0, (m_client && m_client->busy()) ? 1 : 0,
                 m_checking ? 1 : 0, m_flatpakBusy ? 1 : 0, m_snapBusy ? 1 : 0);
        return;
    }
    m_checking = true;
    if (!m_lastError.isEmpty()) {
        m_lastError.clear();
        Q_EMIT lastErrorChanged();
    }
    m_statusText = QStringLiteral("Refreshing cache");
    Q_EMIT statusTextChanged();

    // refreshCache, then getUpdates, both passwordless on the active session.
    if (m_checkConn) {
        disconnect(m_checkConn);
        m_checkConn = {};
    }
    m_checkConn = connect(m_client, &PkClient::finished, this, [this](bool ok, uint) {
        disconnect(m_checkConn);
        m_checkConn = {};
        if (!m_checking) {
            return;
        }
        // m_checking stays true through getUpdates and the flatpak half —
        // finishCheck() clears it when the LAST result lands. Clearing it
        // here dropped the flatpak resolution (checking=0 on arrival) and
        // checkFinished never fired.
        if (!ok) {
            failCheck(m_lastError.isEmpty()
                          ? QStringLiteral("Refreshing the package cache failed")
                          : m_lastError);
            return;
        }
        m_statusText = QStringLiteral("Checking for updates");
        Q_EMIT statusTextChanged();
        // A failed get-updates never emits updatesResolved (PkClient only
        // resolves on ExitSuccess) — listen for its finished(!ok) so the
        // check fails cleanly instead of wedging m_checking forever.
        if (m_updatesConn) {
            disconnect(m_updatesConn);
        }
        m_updatesConn = connect(m_client, &PkClient::finished, this, [this](bool updatesOk, uint) {
            if (updatesOk) {
                return; // updatesResolved drives the success path
            }
            disconnect(m_updatesConn);
            m_updatesConn = {};
            failCheck(m_lastError.isEmpty()
                          ? QStringLiteral("Checking for updates failed")
                          : m_lastError);
        });
        m_client->getUpdates();
    });
    m_client->refreshCache();
}

void TransactionStore::failCheck(const QString &message)
{
    if (m_checkConn) {
        disconnect(m_checkConn);
        m_checkConn = {};
    }
    if (m_updatesConn) {
        disconnect(m_updatesConn);
        m_updatesConn = {};
    }
    m_checking = false;
    m_statusText = QStringLiteral("Check failed");
    Q_EMIT statusTextChanged();
    if (!message.isEmpty() && message != m_lastError) {
        m_lastError = message;
        Q_EMIT lastErrorChanged();
    }
    Q_EMIT checkFinished(false);
}

void TransactionStore::updateAll()
{
    if (!m_client || m_client->busy() || m_flatpakBusy || m_snapBusy) {
        return;
    }
    QStringList ids;
    ids.reserve(m_idsByName.size());
    // Keys first; per-row setRowState below must not race an in-flight map
    // iteration (see the progressChanged handler note).
    const bool selectionActive = m_selectionInitialized;
    QStringList names;
    for (auto it = m_idsByName.constBegin(); it != m_idsByName.constEnd(); ++it) {
        if (selectionActive && !m_selectedKeys.contains(it.key())) {
            continue; // deselected: Discover applies only checked rows
        }
        names.append(it.key());
    }
    for (const QString &name : std::as_const(names)) {
        ids.append(m_idsByName.value(name).toString());
        setRowState(name, QStringLiteral("queued"), 0);
    }
    // Flatpak rows queue with their ref-name as the key (same key the
    // Updates page derives from "flatpak:<remote>:app/<name>/<arch>/<branch>")
    m_pendingFlatpak.clear();
    for (const QVariant &uVar : std::as_const(m_flatpakUpdates)) {
        const QVariantMap u = uVar.toMap();
        const QString ref = u.value(QStringLiteral("ref")).toString();
        if (ref.isEmpty())
            continue;
        if (selectionActive && !m_selectedKeys.contains(ref)) {
            continue;
        }
        m_pendingFlatpak.append(u);
        setRowState(ref, QStringLiteral("queued"), 0);
    }
    // Snap rows queue with "snap:<name>" as the key
    m_pendingSnap.clear();
    for (const QVariant &uVar : std::as_const(m_snapUpdates)) {
        const QVariantMap u = uVar.toMap();
        const QString name = u.value(QStringLiteral("name")).toString();
        const QString key = QStringLiteral("snap:") + name;
        if (name.isEmpty() || (selectionActive && !m_selectedKeys.contains(key)))
            continue;
        m_pendingSnap.append(u);
        setRowState(key, QStringLiteral("queued"), 0);
    }
    if (ids.isEmpty() && m_pendingFlatpak.isEmpty() && m_pendingSnap.isEmpty()) {
        // Update rows may be on screen from a stale catalog while the real
        // update set is unresolved — resolve first, apply when it lands
        // (finishCheck → auto-apply). One round-trip, intent preserved.
        m_autoApplyAfterCheck = true;
        checkUpdates();
        return;
    }
    if (ids.isEmpty()) {
        // no native updates — go straight to the Flatpak chain
        startFlatpakChain();
        return;
    }
    // Discover's PackageKitUpdater applies one bulk transaction.
    if (m_updateConn) {
        disconnect(m_updateConn);
        m_updateConn = {};
    }
    m_updateConn = connect(m_client, &PkClient::finished, this, [this](bool ok, uint) {
        disconnect(m_updateConn);
        m_updateConn = {};
        if (!ok) {
            return; // errorOccurred already marked rows failed
        }
        // Snapshot keys first — never mutate m_rowStates while iterating it
        // (see the progressChanged handler note).
        QStringList names;
        for (auto it = m_rowStates.constBegin(); it != m_rowStates.constEnd(); ++it) {
            if (it.value().toMap().value(QStringLiteral("state")) == QStringLiteral("running")) {
                names.append(it.key());
            }
        }
        for (const QString &name : std::as_const(names)) {
            storeRowState(name, QStringLiteral("done"), 100);
        }
        Q_EMIT rowStatesChanged();
        // Flatpaks (if any) run next; the online-path bookkeeping moves to
        // finishUpdateChain() so updatesApplied fires once, after the LAST
        // transaction (Discover invalidates its backend once per update run).
        if (!m_pendingFlatpak.isEmpty()) {
            startFlatpakChain();
            return;
        }
        if (!m_pendingSnap.isEmpty()) {
            startSnapChain();
            return;
        }
        if (!m_client->offlineUpdatesEnabled()) {
            finishUpdateChain();
        }
        // Offline path: updates are staged; needsReboot flips via the client.
    });
    m_client->updatePackageIds(ids);
}

void TransactionStore::updateFlatpakRef(const QString &ref)
{
    if (!m_flatpak || m_flatpakBusy || (m_client && m_client->busy())) {
        return;
    }
    for (const QVariant &uVar : std::as_const(m_flatpakUpdates)) {
        const QVariantMap u = uVar.toMap();
        if (u.value(QStringLiteral("ref")).toString() == ref) {
            m_pendingFlatpak.clear();
            m_pendingFlatpak.append(u);
            setRowState(ref, QStringLiteral("queued"), 0);
            startFlatpakChain();
            return;
        }
    }
}

void TransactionStore::startFlatpakChain()
{
    if (m_pendingFlatpak.isEmpty()) {
        startSnapChain();
        return;
    }
    if (!m_flatpak) {
        // no bridge (tests): treat as done
        m_pendingFlatpak.clear();
        finishUpdateChain();
        return;
    }
    m_flatpakBusy = true;
    Q_EMIT busyChanged(true);
    m_progress = 101; // indeterminate bar for flatpaks (no granular progress)
    Q_EMIT progressChanged(m_progress);
    if (m_flatpakOpConn) {
        disconnect(m_flatpakOpConn);
        m_flatpakOpConn = {};
    }
    m_flatpakOpConn = connect(m_flatpak, &FlatpakBridge::opFinished, this,
        [this](FlatpakBridge::Op op, const QString &ref, bool ok, const QString &message) {
            if (op != FlatpakBridge::Op::Update)
                return; // not ours (detail-page install etc.)
            disconnect(m_flatpakOpConn);
            m_flatpakOpConn = {};
            m_flatpakBusy = false;
            Q_EMIT busyChanged(false);
            if (!ok) {
                storeRowState(ref, QStringLiteral("failed"), 0);
                if (!message.isEmpty() && message != m_lastError) {
                    m_lastError = message;
                    Q_EMIT lastErrorChanged();
                }
            } else {
                storeRowState(ref, QStringLiteral("done"), 100);
            }
            Q_EMIT rowStatesChanged();
            // next ref, one transaction at a time
            if (!m_pendingFlatpak.isEmpty())
                startFlatpakChain();
            else if (!m_pendingSnap.isEmpty())
                startSnapChain();
            else
                finishUpdateChain();
        });
    const QVariantMap next = m_pendingFlatpak.takeFirst().toMap();
    const QString ref = next.value(QStringLiteral("ref")).toString();
    m_statusText = QStringLiteral("Updating %1…")
                       .arg(next.value(QStringLiteral("name")).toString());
    Q_EMIT statusTextChanged();
    m_flatpak->updateRef(ref);
}

// Snaps refresh one at a time, mirroring the flatpak chain (Discover's
// SnapBackend serialises snapd changes the same way).
void TransactionStore::startSnapChain()
{
    if (m_pendingSnap.isEmpty()) {
        finishUpdateChain();
        return;
    }
    if (!m_snap) {
        // no bridge (tests): treat as done
        m_pendingSnap.clear();
        finishUpdateChain();
        return;
    }
    m_snapBusy = true;
    Q_EMIT busyChanged(true);
    m_progress = 101; // indeterminate bar (snapd progress arrives per-change)
    Q_EMIT progressChanged(m_progress);
    if (m_snapOpConn) {
        disconnect(m_snapOpConn);
        m_snapOpConn = {};
    }
    m_snapOpConn = connect(m_snap, &SnapBridge::opFinished, this,
        [this](SnapBridge::Op op, const QString &name, bool ok, const QString &message) {
            if (op != SnapBridge::Op::Refresh)
                return; // not ours (detail-page install/remove etc.)
            disconnect(m_snapOpConn);
            m_snapOpConn = {};
            m_snapBusy = false;
            Q_EMIT busyChanged(false);
            const QString key = QStringLiteral("snap:") + name;
            if (!ok) {
                storeRowState(key, QStringLiteral("failed"), 0);
                if (!message.isEmpty() && message != m_lastError) {
                    m_lastError = message;
                    Q_EMIT lastErrorChanged();
                }
            } else {
                storeRowState(key, QStringLiteral("done"), 100);
            }
            Q_EMIT rowStatesChanged();
            // next snap, one change at a time
            if (!m_pendingSnap.isEmpty())
                startSnapChain();
            else
                finishUpdateChain();
        });
    const QVariantMap next = m_pendingSnap.takeFirst().toMap();
    const QString name = next.value(QStringLiteral("name")).toString();
    m_statusText = QStringLiteral("Updating %1…").arg(name);
    Q_EMIT statusTextChanged();
    m_snap->refreshSnap(name);
}

void TransactionStore::updateSnap(const QString &name)
{
    if (!m_snap || m_snapBusy || m_flatpakBusy || (m_client && m_client->busy()))
        return;
    for (const QVariant &uVar : std::as_const(m_snapUpdates)) {
        if (uVar.toMap().value(QStringLiteral("name")).toString() == name) {
            m_pendingSnap.clear();
            m_pendingSnap.append(uVar);
            setRowState(QStringLiteral("snap:") + name, QStringLiteral("queued"), 0);
            startSnapChain();
            return;
        }
    }
}

// Snap install/remove from the detail page: one change, then the host
// rebuilds the catalog (updatesApplied), same contract as flatpak single ops.
void TransactionStore::installSnap(const QString &name)
{
    if (!m_snap || m_snapBusy || m_flatpakBusy || (m_client && m_client->busy()))
        return;
    m_statusText = QStringLiteral("Installing %1…").arg(name);
    Q_EMIT statusTextChanged();
    if (m_snapOpConn) {
        disconnect(m_snapOpConn);
        m_snapOpConn = {};
    }
    m_snapOpConn = connect(m_snap, &SnapBridge::opFinished, this,
        [this](SnapBridge::Op op, const QString &snapName, bool ok) {
            Q_UNUSED(snapName);
            if (op != SnapBridge::Op::Install)
                return;
            disconnect(m_snapOpConn);
            m_snapOpConn = {};
            m_statusText.clear();
            Q_EMIT statusTextChanged();
            if (ok)
                Q_EMIT updatesApplied();
            Q_EMIT transactionFinished(ok);
        });
    m_snap->installSnap(name);
}

void TransactionStore::removeSnap(const QString &name)
{
    if (!m_snap || m_snapBusy || m_flatpakBusy || (m_client && m_client->busy()))
        return;
    m_statusText = QStringLiteral("Removing %1…").arg(name);
    Q_EMIT statusTextChanged();
    if (m_snapOpConn) {
        disconnect(m_snapOpConn);
        m_snapOpConn = {};
    }
    m_snapOpConn = connect(m_snap, &SnapBridge::opFinished, this,
        [this](SnapBridge::Op op, const QString &snapName, bool ok) {
            Q_UNUSED(snapName);
            if (op != SnapBridge::Op::Remove)
                return;
            disconnect(m_snapOpConn);
            m_snapOpConn = {};
            m_statusText.clear();
            Q_EMIT statusTextChanged();
            if (ok)
                Q_EMIT updatesApplied();
            Q_EMIT transactionFinished(ok);
        });
    m_snap->removeSnap(name);
}

// Firmware applies per device, outside the app update chain: fwupd may
// reboot the system on completion, so the user must always see it coming.
void TransactionStore::applyFirmware(const QString &deviceId)
{
    if (!m_fwupd || m_fwupdUpdates.isEmpty() || (m_client && m_client->busy()))
        return;
    m_statusText = QStringLiteral("Applying firmware update…");
    Q_EMIT statusTextChanged();
    if (m_fwupdOpConn) {
        disconnect(m_fwupdOpConn);
        m_fwupdOpConn = {};
    }
    setRowState(deviceId, QStringLiteral("running"), 101);
    Q_EMIT rowStatesChanged();
    m_fwupdOpConn = connect(m_fwupd, &FwupdBridge::opFinished, this,
        [this](const QString &id, bool ok, const QString &message) {
            disconnect(m_fwupdOpConn);
            m_fwupdOpConn = {};
            m_statusText.clear();
            Q_EMIT statusTextChanged();
            if (ok)
                storeRowState(id, QStringLiteral("done"), 100);
            else {
                storeRowState(id, QStringLiteral("failed"), 0);
                if (!message.isEmpty() && message != m_lastError) {
                    m_lastError = message;
                    Q_EMIT lastErrorChanged();
                }
            }
            Q_EMIT rowStatesChanged();
            if (ok)
                Q_EMIT updatesApplied();
            Q_EMIT transactionFinished(ok);
        });
    m_fwupd->installUpdate(deviceId);
}

void TransactionStore::finishUpdateChain()
{
    m_progress = 0;
    Q_EMIT progressChanged(m_progress);
    if (!m_client->offlineUpdatesEnabled()) {
        m_availableVersions.clear();
        m_idsByName.clear();
        m_flatpakUpdates.clear();
        m_selectedKeys.clear();
        m_selectionInitialized = false;
        Q_EMIT selectionChanged();
        Q_EMIT availableUpdatesChanged();
        // Online path: the installed set changed NOW — tell the host to
        // rebuild the catalog from fresh PackageKit + Flatpak state (Discover
        // invalidates its backend after transactions).
        Q_EMIT updatesApplied();
    }
    m_statusText.clear();
    Q_EMIT statusTextChanged();
}

QString TransactionStore::packageIdForName(const QString &packageName) const
{
    return m_idsByName.value(packageName).toString();
}

/*
 * M3.3: single install/update/remove through PackageKit (detail page). Same
 * one-transaction-at-a-time discipline as updateAll; polkit prompts are the
 * system agent's own keyboard-navigable UI. On success the host rebuilds
 * the catalog (updatesApplied) so the detail page flips live.
 */
void TransactionStore::runPkTransaction(const QStringList &packageIds, const QString &statusText,
    void (PkClient::*start)(const QStringList &))
{
    if (!m_client || m_client->busy() || m_flatpakBusy || m_snapBusy || packageIds.isEmpty()) {
        return;
    }
    m_statusText = statusText;
    Q_EMIT statusTextChanged();
    if (m_txConn) {
        disconnect(m_txConn);
        m_txConn = {};
    }
    m_txConn = connect(m_client, &PkClient::finished, this, [this](bool ok, uint) {
        disconnect(m_txConn);
        m_txConn = {};
        m_statusText.clear();
        Q_EMIT statusTextChanged();
        if (ok) {
            Q_EMIT updatesApplied();
        }
        Q_EMIT transactionFinished(ok);
    });
    (m_client->*start)(packageIds);
}

void TransactionStore::installPackages(const QStringList &packageIds)
{
    runPkTransaction(packageIds, QStringLiteral("Installing"), &PkClient::installPackageIds);
}

void TransactionStore::removePackages(const QStringList &packageIds)
{
    // Resolve by package name first; let PackageKit choose canonical
    // installed package IDs for the host backend.
    QStringList names;
    for (const QString &id : packageIds) {
        const QString name = packageNameFromId(id);
        if (!name.isEmpty() && !names.contains(name))
            names.append(name);
    }
    if (names.isEmpty()) {
        return;
    }
    if (!m_client || m_client->busy() || m_flatpakBusy || m_snapBusy) {
        return;
    }
    m_statusText = QStringLiteral("Removing");
    Q_EMIT statusTextChanged();
    if (m_txConn) {
        disconnect(m_txConn);
    }
    m_txConn = connect(m_client, &PkClient::finished, this, [this](bool ok, uint) {
        disconnect(m_txConn);
        m_txConn = {};
        m_statusText.clear();
        Q_EMIT statusTextChanged();
        if (ok) {
            Q_EMIT updatesApplied();
        }
        Q_EMIT transactionFinished(ok);
    });
    // resolution failure (resolve phase emits no generic finished()) maps to
    // a failed transaction so the UI never waits forever
    m_removeFailConn = connect(m_client, &PkClient::resolvedForRemoval, this,
        [this](const QStringList &resolved) {
            disconnect(m_removeFailConn);
            m_removeFailConn = {};
            if (resolved.isEmpty()) {
                m_statusText.clear();
                Q_EMIT statusTextChanged();
                m_lastError = QStringLiteral("no installed package matched the removal request");
                Q_EMIT lastErrorChanged();
                Q_EMIT transactionFinished(false);
            }
            // non-empty: removePackageIds already chained inside PkClient
        });
    m_client->resolveThenRemove(names);
}

void TransactionStore::updatePackages(const QStringList &packageIds)
{
    runPkTransaction(packageIds, QStringLiteral("Updating"), &PkClient::updatePackageIds);
}

/*
 * Single flatpak install/uninstall (detail page). One operation at a time;
 * passwordless for installs of free software, polkit agent handles the rest.
 */
void TransactionStore::runFlatpakSingleOp(FlatpakBridge::Op op, const QString &ref)
{
    if (!m_flatpak || m_flatpakBusy || m_snapBusy || (m_client && m_client->busy()) || ref.isEmpty()) {
        return;
    }
    m_flatpakBusy = true;
    Q_EMIT busyChanged(true);
    m_progress = 101; // indeterminate
    Q_EMIT progressChanged(m_progress);
    m_statusText = (op == FlatpakBridge::Op::Install ? QStringLiteral("Installing %1…")
                                                     : QStringLiteral("Removing %1…"))
                       .arg(ref);
    Q_EMIT statusTextChanged();
    if (m_flatpakSingleConn) {
        disconnect(m_flatpakSingleConn);
        m_flatpakSingleConn = {};
    }
    m_flatpakSingleConn = connect(m_flatpak, &FlatpakBridge::opFinished, this,
        [this, op](FlatpakBridge::Op doneOp, const QString &doneRef, bool ok, const QString &message) {
            if (doneOp != op)
                return; // not ours
            disconnect(m_flatpakSingleConn);
            m_flatpakSingleConn = {};
            m_flatpakBusy = false;
            Q_EMIT busyChanged(false);
            m_progress = 0;
            Q_EMIT progressChanged(m_progress);
            m_statusText.clear();
            Q_EMIT statusTextChanged();
            storeRowState(doneRef, ok ? QStringLiteral("done") : QStringLiteral("failed"),
                ok ? 100 : 0);
            Q_EMIT rowStatesChanged();
            if (!ok && !message.isEmpty() && message != m_lastError) {
                m_lastError = message;
                Q_EMIT lastErrorChanged();
            }
            if (ok) {
                Q_EMIT updatesApplied();
            }
            Q_EMIT transactionFinished(ok);
        });
    if (op == FlatpakBridge::Op::Install) {
        m_flatpak->installRef(ref);
    } else {
        m_flatpak->uninstallRef(ref);
    }
}

void TransactionStore::installFlatpakRef(const QString &ref)
{
    runFlatpakSingleOp(FlatpakBridge::Op::Install, ref);
}

void TransactionStore::uninstallFlatpakRef(const QString &ref)
{
    runFlatpakSingleOp(FlatpakBridge::Op::Uninstall, ref);
}
