/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    QT_NO_SIGNALS_SLOTS_KEYWORDS must be defined before any Qt include:
    GLib headers can declare fields named "signals".
*/

#ifndef QT_NO_SIGNALS_SLOTS_KEYWORDS
#define QT_NO_SIGNALS_SLOTS_KEYWORDS
#endif

#include "packagekitreader.h"

#include <QTimer>

#include <PackageKit/Daemon>
#include <PackageKit/Transaction>

namespace Catalog
{

PackageKitReader::PackageKitReader(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<QVector<Catalog::InstalledPackage>>();
}

bool PackageKitReader::parsePackageId(const QString &packageId, InstalledPackage *package)
{
    if (!package)
        return false;

    const QStringList fields = packageId.split(QLatin1Char(';'));
    if (fields.size() != 4 || fields.at(0).isEmpty() || fields.at(2).isEmpty())
        return false;

    package->name = fields.at(0);
    package->version = fields.at(1);
    package->arch = fields.at(2);
    package->packageData = fields.at(3);
    package->packageId = packageId;
    return true;
}

bool PackageKitReader::isInstalled(const InstalledPackage &package)
{
    return package.packageData.startsWith(QLatin1String("installed:"));
}

void PackageKitReader::readPackages()
{
    if (m_transaction)
        return;

    m_updateCandidates.clear();
    m_queryError.clear();
    m_candidateError.clear();

    if (PackageKit::Daemon::isRunning()) {
        startWhenDaemonReady();
        return;
    }

    // PackageKitQt resolves the daemon's D-Bus service owner asynchronously:
    // isRunning() reports false until the internal service watcher delivers
    // isRunningChanged, even when packagekitd is already registered on the
    // system bus. Wait (bounded) on the owning thread instead of failing on
    // that stale initial value.
    if (m_waitingForDaemon)
        return;
    m_waitingForDaemon = true;

    auto *watchdog = new QTimer(this);
    watchdog->setSingleShot(true);
    // The ready path uses the watchdog as the connection's receiver context:
    // the watch dies with the timer itself (timeout or ready), so neither
    // lambda can fire against a deleted timer and no connection handle
    // capture is needed. The daemon spawns and quits around every update
    // check, so these connections must not outlive the wait.
    connect(PackageKit::Daemon::global(), &PackageKit::Daemon::isRunningChanged,
            watchdog, [this, watchdog]() {
                if (!PackageKit::Daemon::isRunning() || !m_waitingForDaemon)
                    return;
                m_waitingForDaemon = false;
                watchdog->stop();
                watchdog->deleteLater();
                startWhenDaemonReady();
            });
    connect(watchdog, &QTimer::timeout, this, [this, watchdog]() {
        m_waitingForDaemon = false;
        watchdog->deleteLater();
        Q_EMIT updatesReady(false, {},
                             QStringLiteral("PackageKit daemon did not become reachable"));
    });
    watchdog->start(DaemonWaitMs);
}

void PackageKitReader::startWhenDaemonReady()
{
    // Query the backend's exact update set. PackageKit/libsolv, not our UI,
    // is authoritative about native update eligibility on each distro.
    // Installed/available state is NOT enumerated here: full enumeration
    // floods the client with one D-Bus signal per package (the broker can
    // disconnect the peer outright) and does not scale on any distro with
    // large repositories. The assembler resolves only the package names
    // AppStream actually claims, exactly like desktop Discover; each
    // resolved package ID's data field carries the installed/available
    // state.
    startUpdatesQuery();
}

void PackageKitReader::recordCandidateError(const QString &error)
{
    const QString message = error.isEmpty()
        ? QStringLiteral("PackageKit candidate query failed") : error;
    if (!m_candidateError.isEmpty())
        m_candidateError.append(QLatin1Char('\n'));
    m_candidateError.append(message);
}

namespace
{
constexpr int ResolveChunkSize = 500;
constexpr int ChunkTimeoutMs = 60000;
constexpr int UpdatesTimeoutMs = 60000;
}

void PackageKitReader::resolveCandidates(const QStringList &names)
{
    if (m_resolving || m_transaction)
        return;

    m_resolvedPackages.clear();
    m_resolveError.clear();
    m_resolveNames = names;
    if (m_resolveNames.isEmpty()) {
        Q_EMIT candidatesReady(true, {}, {});
        return;
    }

    m_resolving = true;
    m_resolveIndex = 0;
    resolveNextChunk();
}

void PackageKitReader::resolveNextChunk()
{
    const int begin = m_resolveIndex;
    const int end = qMin(begin + ResolveChunkSize, m_resolveNames.size());
    const QStringList chunk = m_resolveNames.mid(begin, end - begin);

    PackageKit::Transaction *transaction = PackageKit::Daemon::resolve(chunk);
    if (!transaction) {
        finishResolve(QStringLiteral("Could not start PackageKit resolve query"));
        return;
    }
    m_transaction = transaction;

    auto *watchdog = new QTimer(transaction);
    watchdog->setSingleShot(true);
    connect(watchdog, &QTimer::timeout, this, [this, transaction]() {
        transaction->cancel();
        if (m_transaction == transaction)
            m_transaction.clear();
        finishResolve(QStringLiteral("PackageKit resolve query timed out"));
    });
    watchdog->start(ChunkTimeoutMs);

    connect(transaction, &PackageKit::Transaction::package, this,
            [this](PackageKit::Transaction::Info, const QString &packageId, const QString &) {
        InstalledPackage package;
        if (!parsePackageId(packageId, &package)) {
            if (m_resolveError.isEmpty())
                m_resolveError = QStringLiteral("PackageKit returned a malformed package ID");
            return;
        }
        m_resolvedPackages.append(std::move(package));
    });
    connect(transaction, &PackageKit::Transaction::errorCode, this,
            [this](PackageKit::Transaction::Error, const QString &details) {
        if (m_resolveError.isEmpty())
            m_resolveError = details;
    });
    connect(transaction, &PackageKit::Transaction::finished, this,
            [this, transaction, watchdog](PackageKit::Transaction::Exit status, uint) {
        if (m_transaction != transaction)
            return; // watchdog already handled this transaction
        watchdog->stop();
        watchdog->deleteLater();
        m_transaction.clear();

        if (status != PackageKit::Transaction::ExitSuccess || !m_resolveError.isEmpty()) {
            finishResolve(m_resolveError.isEmpty()
                ? QStringLiteral("PackageKit resolve query failed") : m_resolveError);
            return;
        }
        m_resolveIndex += ResolveChunkSize;
        if (m_resolveIndex < m_resolveNames.size()) {
            resolveNextChunk();
            return;
        }
        finishResolve(QString());
    });
}

void PackageKitReader::finishResolve(const QString &error)
{
    if (!m_resolving)
        return; // already finished (late transaction signal or double timeout)
    m_resolving = false;
    m_resolveNames.clear();
    m_resolveIndex = 0;
    if (!error.isEmpty())
        m_resolvedPackages.clear();
    Q_EMIT candidatesReady(error.isEmpty(), m_resolvedPackages, error);
}

void PackageKitReader::startUpdatesQuery()
{
    m_queryError.clear();
    PackageKit::Transaction *transaction = PackageKit::Daemon::getUpdates();
    if (!transaction) {
        m_transaction.clear();
        Q_EMIT updatesReady(false, {}, QStringLiteral("Could not start PackageKit update query"));
        return;
    }
    m_transaction = transaction;

    // Bounded wait: a wedged or crashing daemon backend must not leave the
    // catalog (or the app) waiting forever for Finished that never arrives.
    auto *watchdog = new QTimer(transaction);
    watchdog->setSingleShot(true);
    connect(watchdog, &QTimer::timeout, this, [this, transaction]() {
        transaction->cancel();
        if (m_transaction != transaction)
            return;
        m_transaction.clear();
        Q_EMIT updatesReady(false, {}, QStringLiteral("PackageKit update query timed out"));
    });
    watchdog->start(UpdatesTimeoutMs);

    connect(transaction, &PackageKit::Transaction::package, this,
            [this](PackageKit::Transaction::Info info, const QString &packageId,
                   const QString &) {
        InstalledPackage package;
        if (!parsePackageId(packageId, &package)) {
            if (m_queryError.isEmpty())
                m_queryError = QStringLiteral("PackageKit returned a malformed package ID");
            return;
        }
        package.updateCandidate = true;
        switch (info) {
        case PackageKit::Transaction::InfoSecurity:
            package.updateKind = UpdateKind::Security;
            break;
        case PackageKit::Transaction::InfoBugfix:
            package.updateKind = UpdateKind::Bugfix;
            break;
        default:
            package.updateKind = UpdateKind::Stable;
            break;
        }
        m_updateCandidates.append(std::move(package));
    });
    connect(transaction, &PackageKit::Transaction::errorCode, this,
            [this](PackageKit::Transaction::Error, const QString &details) {
        if (m_queryError.isEmpty())
            m_queryError = details;
    });
    connect(transaction, &PackageKit::Transaction::finished, this,
            [this, transaction](PackageKit::Transaction::Exit status, uint) {
        if (m_transaction != transaction)
            return; // watchdog already handled this transaction
        m_transaction.clear();
        const bool ok = status == PackageKit::Transaction::ExitSuccess && m_queryError.isEmpty();
        const QString error = ok ? QString() : (m_queryError.isEmpty()
            ? QStringLiteral("PackageKit update query failed") : m_queryError);
        if (!ok) {
            recordCandidateError(error);
            m_updateCandidates.clear();
        }
        Q_EMIT updatesReady(ok, m_updateCandidates, error);
    });
}

} // namespace Catalog
