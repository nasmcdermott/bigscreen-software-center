/*
 * PkClient — PackageKit client, mirroring Plasma Discover's desktop update
 * flow (docs/M3_PLAN.md):
 *   refreshCache() -> getUpdates() -> updatePackages(ONLY_TRUSTED), or the
 *   offline path (downloadPackages + Offline::trigger) when
 *   /etc/PackageKit/PackageKit.conf sets UseOfflineUpdates.
 * One transaction at a time; identity anchoring stays with the callers
 * (we only ever speak in PackageKit package ids).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "pkclient.h"

#include <QDBusConnection>
#include <QSharedPointer>
#include <cstdio>
#include <QDBusMessage>
#include <QFile>
#include <QTextStream>

using namespace PackageKit;

namespace
{
// Discover's PackageKitUpdater::useOfflineUpdates() reads the same key.
bool offlineUpdatesConfigured()
{
    QFile f(QStringLiteral("/etc/PackageKit/PackageKit.conf"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    QString section;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.startsWith(u'[')) {
            section = line;
            continue;
        }
        if (section != QStringLiteral("[Daemon]")) {
            continue;
        }
        const QStringList kv = line.split(u'=', Qt::SkipEmptyParts);
        if (kv.size() == 2 && kv.at(0).trimmed()
                == QStringLiteral("UseOfflineUpdates")) {
            return kv.at(1).trimmed().compare(QStringLiteral("true"),
                       Qt::CaseInsensitive)
                == 0;
        }
    }
    return false;
}
}

PkClient::PkClient(QObject *parent)
    : QObject(parent)
    , m_offline(Daemon::global()->offline())
    , m_offlineUpdatesEnabled(offlineUpdatesConfigured())
{
    Q_ASSERT(m_offline);
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this]() { clearStalledTransaction(); });
    connect(m_offline, &Offline::changed, this, [this]() {
        const bool rebootNeeded = m_offline->updateTriggered();
        if (rebootNeeded != m_needsReboot) {
            m_needsReboot = rebootNeeded;
            Q_EMIT needsRebootChanged(m_needsReboot);
        }
        if (m_offline->updatePrepared() != m_updatePrepared) {
            m_updatePrepared = m_offline->updatePrepared();
            Q_EMIT offlineStateChanged();
        }
    });
    refreshOfflineState();
}

PkClient::PkClient(TestOperations operations, QObject *parent)
    : QObject(parent)
    , m_testOperations(std::move(operations))
    , m_usingTestOperations(true)
{
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this]() { clearStalledTransaction(); });
    // Deliberately do not touch Daemon::global()/Offline in this constructor:
    // tests must run without a PackageKit DBus service.
}

bool PkClient::needsReboot() const
{
    return m_needsReboot;
}

bool PkClient::updatePrepared() const
{
    return m_updatePrepared;
}

bool PkClient::offlineUpdatesEnabled() const
{
    return m_offlineUpdatesEnabled;
}

bool PkClient::busy() const
{
    return m_transaction != nullptr;
}

void PkClient::refreshOfflineState()
{
    if (!m_offline)
        return;
    m_offline->getPrepared();
    const bool rebootNeeded = m_offline->updateTriggered();
    if (rebootNeeded != m_needsReboot) {
        m_needsReboot = rebootNeeded;
        Q_EMIT needsRebootChanged(m_needsReboot);
    }
    m_updatePrepared = m_offline->updatePrepared();
    Q_EMIT offlineStateChanged();
}

// One transaction at a time — the Updates UI is a single bulk operation.
bool PkClient::startTransaction(Transaction *t)
{
    if (!t) {
        qWarning("SCPK startTransaction: daemon returned no transaction");
        Q_EMIT errorOccurred(static_cast<int>(Transaction::ErrorInternalError),
                             QStringLiteral("PackageKit could not start the operation"));
        Q_EMIT finished(false, 0);
        return false;
    }
    if (m_transaction) {
        // Never silently swallow the request: callers' state machines hang
        // waiting for a finished() that will never come (live failure:
        // refreshCache queued forever behind a foreign dnf lock, after which
        // every Check press was dropped without a trace).
        qWarning("SCPK startTransaction rejected: another transaction is "
                 "still active; failing the new one");
        delete t;
        Q_EMIT errorOccurred(static_cast<int>(Transaction::ErrorInternalError),
                             QStringLiteral("PackageKit is busy with another operation"));
        Q_EMIT finished(false, 0);
        return false;
    }
    m_transaction = t;
    const bool resolvePhase = m_resolvePhase;
    m_resolvePhase = false;
    Q_EMIT busyChanged(true);

    connect(t, &Transaction::percentageChanged, this, [this, t]() {
        Q_EMIT progressChanged(t->percentage());
    });
    connect(t, &Transaction::statusChanged, this, [this, t]() {
        Q_EMIT statusChanged(t->status());
    });
    connect(t, &Transaction::errorCode, this, [this](Transaction::Error code, const QString &details) {
        Q_EMIT errorOccurred(static_cast<int>(code), details);
    });
    connect(t, &Transaction::finished, this, [this, t, resolvePhase](Transaction::Exit exit, uint runtime) {
        if (m_transaction != t) {
            return; // the watchdog already cleared this stall; ignore the late report
        }
        m_watchdog.stop();
        const bool ok = exit == Transaction::ExitSuccess;
        m_transaction = nullptr;
        Q_EMIT busyChanged(false);
        if (resolvePhase) {
            return; // the remove transaction delivers the real finished()
        }
        Q_EMIT finished(ok, runtime);
        if (ok) {
            // A completed download/apply can change the offline state
            refreshOfflineState();
        }
    });
    // Force the slot free when the daemon never reports back at all.
    m_watchdog.start(m_transactionTimeoutMs);
    return true;
}

void PkClient::clearStalledTransaction()
{
    m_watchdog.stop();
    if (!m_transaction) {
        return;
    }
    qWarning("SCPK transaction produced no result within %dms; cancelling "
             "and releasing the slot", m_transactionTimeoutMs);
    m_transaction->cancel();
    m_transaction = nullptr;
    Q_EMIT busyChanged(false);
    Q_EMIT errorOccurred(static_cast<int>(Transaction::ErrorInternalError),
                         QStringLiteral("PackageKit operation timed out"));
    Q_EMIT finished(false, 0);
}

void PkClient::setTransactionTimeoutMs(int ms)
{
    m_transactionTimeoutMs = ms;
}

void PkClient::refreshCache()
{
    if (m_usingTestOperations) {
        if (m_testOperations.refreshCache)
            m_testOperations.refreshCache();
        return;
    }
    startTransaction(Daemon::global()->refreshCache(true));
}

void PkClient::getUpdates()
{
    if (m_usingTestOperations) {
        if (m_testOperations.getUpdates)
            m_testOperations.getUpdates();
        return;
    }
    if (m_transaction) {
        return;
    }
    auto *t = Daemon::getUpdates(Transaction::FilterNone);
    m_updates.clear();
    // package(Info info, const QString &packageId, const QString &summary)
    connect(t, &Transaction::package, this, [this](Transaction::Info, const QString &packageId, const QString &) {
        if (!m_updates.contains(packageId)) {
            m_updates.append(packageId);
        }
    });
    if (!startTransaction(t)) {
        return;
    }
    connect(t, &Transaction::finished, this, [this](Transaction::Exit exit, uint) {
        if (exit != Transaction::ExitSuccess) {
            return;
        }
        QVariantList out;
        out.reserve(m_updates.size());
        for (const QString &id : std::as_const(m_updates)) {
            out.append(id);
        }
        Q_EMIT updatesResolved(out);
    });
}

void PkClient::updatePackageIds(const QStringList &packageIds)
{
    if (packageIds.isEmpty()) {
        return;
    }
    if (m_usingTestOperations) {
        if (m_testOperations.updatePackages)
            m_testOperations.updatePackages(packageIds);
        return;
    }
    if (m_offlineUpdatesEnabled) {
        // Discover's offline path: download now, apply at next boot.
        auto *dl = Daemon::downloadPackages(packageIds, false);
        connect(dl, &Transaction::finished, this, [this, packageIds](Transaction::Exit exit, uint) {
            if (exit != Transaction::ExitSuccess) {
                return; // finished()/errorOccurred already signalled
            }
            auto pending = m_offline->trigger(Offline::ActionReboot);
            auto *watcher = new QDBusPendingCallWatcher(pending, this);
            connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
                const bool ok = !w->isError();
                Q_EMIT offlineTriggered(ok);
                if (ok) {
                    refreshOfflineState();
                }
                w->deleteLater();
            });
        });
        if (!startTransaction(dl)) {
            return;
        }
        return;
    }
    // Discover's online path: ONLY_TRUSTED — signed repos stay passwordless.
    startTransaction(Daemon::updatePackages(packageIds, Transaction::TransactionFlagOnlyTrusted));
}

void PkClient::installPackageIds(const QStringList &packageIds)
{
    if (packageIds.isEmpty())
        return;
    if (m_usingTestOperations) {
        if (m_testOperations.installPackages)
            m_testOperations.installPackages(packageIds);
        return;
    }
    // polkit package-install (auth_admin_keep) raises the system agent prompt.
    startTransaction(Daemon::installPackages(packageIds,
                         Transaction::TransactionFlagOnlyTrusted));
}

void PkClient::resolveThenRemove(const QStringList &packageNames)
{
    if (packageNames.isEmpty()) {
        return;
    }
    if (m_usingTestOperations) {
        if (!m_testOperations.resolveInstalled) {
            Q_EMIT resolvedForRemoval(QStringList());
            return;
        }
        m_testOperations.resolveInstalled(packageNames,
            [this](const QStringList &resolved, bool success) {
                if (success && !resolved.isEmpty()) {
                    Q_EMIT resolvedForRemoval(resolved);
                    removePackageIds(resolved);
                } else {
                    Q_EMIT resolvedForRemoval(QStringList());
                }
            });
        return;
    }
    auto *t = Daemon::resolve(packageNames, Transaction::FilterInstalled);
    m_resolvePhase = true;
    // startTransaction's cleanup handler must be connected FIRST: the
    // resolve-finished handler below chains removePackageIds(), and
    // startTransaction() rejects a new transaction while m_transaction is
    // still occupied — connecting after it means the previous transaction's
    // cleanup already ran when the chain fires (live bug: the remove was
    // silently discarded and nothing happened).
    if (!startTransaction(t)) {
        m_resolvePhase = false;
        Q_EMIT resolvedForRemoval(QStringList());
        return;
    }
    auto resolved = QSharedPointer<QStringList>::create();
    connect(t, &Transaction::package, this,
            [resolved](Transaction::Info info, const QString &packageId, const QString &) {
        if (info == Transaction::InfoInstalled) {
            resolved->append(packageId);
        }
    });
    connect(t, &Transaction::finished, this, [this, resolved](Transaction::Exit exit, uint) {
        if (exit == Transaction::ExitSuccess && !resolved->isEmpty()) {
            Q_EMIT resolvedForRemoval(*resolved);
            removePackageIds(*resolved);
        } else {
            Q_EMIT resolvedForRemoval(QStringList());
        }
    });
}

void PkClient::removePackageIds(const QStringList &packageIds)
{
    if (packageIds.isEmpty())
        return;
    if (m_usingTestOperations) {
        if (m_testOperations.removePackages)
            m_testOperations.removePackages(packageIds);
        return;
    }
    // allowDeps=false: mirror Discover's conservative remove behaviour.
    auto *tx = Daemon::removePackages(packageIds, false, false,
                         Transaction::TransactionFlagOnlyTrusted);
    if (!startTransaction(tx)) {
        // never leave the caller's transaction flow hanging
        Q_EMIT errorOccurred(static_cast<int>(Transaction::ErrorInternalError),
                             QStringLiteral("could not start the remove transaction"));
        Q_EMIT finished(false, 0);
    }
}

// The "reboot to apply" button Discover shows after scheduling offline
// updates. logind polkit org.freedesktop.login1.reboot: allow_active=yes.
void PkClient::requestReboot()
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.login1"),
        QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"),
        QStringLiteral("Reboot"));
    QDBusConnection::systemBus().asyncCall(msg);
}
