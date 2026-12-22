/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#ifndef QT_NO_SIGNALS_SLOTS_KEYWORDS
#define QT_NO_SIGNALS_SLOTS_KEYWORDS
#endif

#include "sourcemodel.h"

#include "catalog/packagereader.h"

#include <QtConcurrent/QtConcurrentRun>
#include <QTimer>

#include <PackageKit/Daemon>
#include <PackageKit/Transaction>

#include <algorithm>

namespace
{
QStringList joinedErrors(const QString &nativeError, const QString &flatpakError)
{
    QStringList errors;
    if (!nativeError.isEmpty())
        errors.append(nativeError);
    if (!flatpakError.isEmpty())
        errors.append(flatpakError);
    return errors;
}
} // namespace

SourceModel::SourceModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_daemonWatchdog.setSingleShot(true);
    m_daemonWatchdog.setInterval(5000);

    connect(&m_flatpakWatcher, &QFutureWatcher<FlatpakLoadResult>::finished, this, [this]() {
        const FlatpakLoadResult result = m_flatpakWatcher.result();
        m_flatpakRows = result.rows;
        m_flatpakError = result.error;
        m_flatpakDone = true;
        maybeApplyRows();
    });
    connect(&m_toggleWatcher, &QFutureWatcher<ToggleResult>::finished, this, [this]() {
        completeToggle(m_toggleWatcher.result());
    });
    connect(&m_daemonWatchdog, &QTimer::timeout, this, [this]() {
        disconnect(m_daemonReadyConnection);
        m_daemonReadyConnection = {};
        finishPackageKitQuery({}, QStringLiteral("PackageKit daemon did not become reachable"));
    });
}

void SourceModel::loadRealState()
{
    if (m_loaded || m_loading)
        return;

    m_loading = true;
    m_nativeDone = false;
    m_flatpakDone = false;
    m_nativeRows.clear();
    m_flatpakRows.clear();
    m_nativeError.clear();
    m_flatpakError.clear();

    m_flatpakWatcher.setFuture(QtConcurrent::run([]() {
        FlatpakLoadResult result;
        QVector<Catalog::FlatpakRemoteState> remotes;
        QString error;
        if (!Catalog::flatpakRemotes(&remotes, &error)) {
            result.error = QStringLiteral("Flatpak remote listing unavailable: %1").arg(error);
        }
        for (const Catalog::FlatpakRemoteState &remote : remotes) {
            Row row;
            row.backendId = remote.id;
            row.scope = remote.scope;
            const QString scopeName = remote.scope == Catalog::Scope::User
                ? QStringLiteral("user") : QStringLiteral("system");
            row.id = QStringLiteral("flatpak:%1:%2").arg(scopeName, remote.id);
            row.name = remote.id;
            row.kind = Kind::FlatpakRemote;
            row.enabled = !remote.disabled;
            row.originUrl = remote.url;
            result.rows.append(row);
        }
        return result;
    }));

    startPackageKitQuery();
}

void SourceModel::startPackageKitQuery()
{
    if (PackageKit::Daemon::isRunning()) {
        auto *transaction = PackageKit::Daemon::getRepoList();
        if (!transaction) {
            finishPackageKitQuery({}, QStringLiteral("Could not start PackageKit repository listing"));
            return;
        }
        m_repoListTransaction = transaction;
        auto *rows = new QList<Row>;
        auto *error = new QString;
        connect(transaction, &PackageKit::Transaction::repoDetail, this,
                [rows](const QString &repoId, const QString &description, bool enabled) {
            if (repoId.isEmpty())
                return;
            Row row;
            row.backendId = repoId;
            row.id = QStringLiteral("packagekit:%1").arg(repoId);
            row.name = description.isEmpty() ? repoId : description;
            row.kind = Kind::PackageKitRepo;
            row.scope = Catalog::Scope::System;
            row.enabled = enabled;
            rows->append(row);
        });
        connect(transaction, &PackageKit::Transaction::errorCode, this,
                [error](PackageKit::Transaction::Error, const QString &details) {
            if (error->isEmpty())
                *error = details;
        });
        connect(transaction, &PackageKit::Transaction::finished, this,
                [this, rows, error](PackageKit::Transaction::Exit status, uint) {
            QString message;
            if (status != PackageKit::Transaction::ExitSuccess || !error->isEmpty()) {
                message = error->isEmpty()
                    ? QStringLiteral("PackageKit repository listing failed")
                    : QStringLiteral("PackageKit repository listing unavailable: %1").arg(*error);
            }
            const QList<Row> result = *rows;
            delete rows;
            delete error;
            m_repoListTransaction.clear();
            finishPackageKitQuery(result, message);
        });
        return;
    }

    m_daemonReadyConnection = connect(
        PackageKit::Daemon::global(), &PackageKit::Daemon::isRunningChanged, this, [this]() {
            if (!PackageKit::Daemon::isRunning())
                return;
            m_daemonWatchdog.stop();
            disconnect(m_daemonReadyConnection);
            m_daemonReadyConnection = {};
            startPackageKitQuery();
        });
    m_daemonWatchdog.start();
}

void SourceModel::finishPackageKitQuery(const QList<Row> &rows, const QString &error)
{
    if (m_nativeDone)
        return;
    m_daemonWatchdog.stop();
    disconnect(m_daemonReadyConnection);
    m_daemonReadyConnection = {};
    m_repoListTransaction.clear();
    m_nativeRows = rows;
    m_nativeError = error;
    m_nativeDone = true;
    maybeApplyRows();
}

void SourceModel::maybeApplyRows()
{
    if (!m_loading || !m_nativeDone || !m_flatpakDone)
        return;

    QList<Row> rows = m_nativeRows;
    rows.append(m_flatpakRows);
    applyRows(rows, joinedErrors(m_nativeError, m_flatpakError).join(QLatin1Char('\n')));
    m_loading = false;
}

void SourceModel::setToggleFunction(ToggleFunction fn)
{
    m_toggleFn = std::move(fn);
}

void SourceModel::setRowsForTesting(const QList<Row> &rows)
{
    applyRows(rows, {});
}

void SourceModel::setSourceEnabled(const QString &id, bool enabled)
{
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(),
                                 [&](const Row &row) { return row.id == id; });
    if (it == m_rows.cend()) {
        Q_EMIT sourceToggleFinished(false, QStringLiteral("Unknown source: %1").arg(id), id, enabled);
        return;
    }
    if (!m_pendingToggleId.isEmpty() || m_repoEnableTransaction || m_toggleWatcher.isRunning()) {
        Q_EMIT sourceToggleFinished(false, QStringLiteral("Another source change is in progress"), id,
                                    enabled);
        return;
    }
    if (it->enabled == enabled) {
        Q_EMIT sourceToggleFinished(true, {}, id, enabled);
        return;
    }

    const Row row = *it;
    m_pendingToggleId = id;
    m_pendingToggleEnabled = enabled;
    m_toggleError.clear();

    if (m_toggleFn) {
        const ToggleFunction fn = m_toggleFn;
        m_toggleWatcher.setFuture(QtConcurrent::run([fn, row, enabled]() {
            return fn(row, enabled);
        }));
        return;
    }

    if (row.kind == Kind::FlatpakRemote) {
        m_toggleWatcher.setFuture(QtConcurrent::run([row, enabled]() {
            QString error;
            const bool ok = Catalog::flatpakSetRemoteEnabled(row.backendId, enabled, &error,
                                                               row.scope);
            return ToggleResult{ok, error};
        }));
        return;
    }

    if (!PackageKit::Daemon::isRunning()) {
        completeToggle({false, QStringLiteral("PackageKit daemon is not available")});
        return;
    }
    auto *transaction = PackageKit::Daemon::repoEnable(row.backendId, enabled);
    if (!transaction) {
        completeToggle({false, QStringLiteral("Could not start PackageKit repository change")});
        return;
    }
    m_repoEnableTransaction = transaction;
    connect(transaction, &PackageKit::Transaction::errorCode, this,
            [this](PackageKit::Transaction::Error, const QString &details) {
        if (m_toggleError.isEmpty())
            m_toggleError = details;
    });
    connect(transaction, &PackageKit::Transaction::finished, this,
            [this](PackageKit::Transaction::Exit status, uint) {
        const bool ok = status == PackageKit::Transaction::ExitSuccess && m_toggleError.isEmpty();
        const QString error = ok ? QString() : (m_toggleError.isEmpty()
            ? QStringLiteral("PackageKit repository change failed") : m_toggleError);
        m_repoEnableTransaction.clear();
        completeToggle({ok, error});
    });
}

void SourceModel::completeToggle(const ToggleResult &result)
{
    const QString id = m_pendingToggleId;
    const bool enabled = m_pendingToggleEnabled;
    m_pendingToggleId.clear();
    m_pendingToggleEnabled = false;

    if (result.ok) {
        const auto it = std::find_if(m_rows.begin(), m_rows.end(),
                                     [&](const Row &row) { return row.id == id; });
        if (it != m_rows.end()) {
            it->enabled = enabled;
            const QModelIndex changed = index(std::distance(m_rows.begin(), it));
            Q_EMIT dataChanged(changed, changed, {EnabledRole});
        }
    }
    Q_EMIT sourceToggleFinished(result.ok, result.error, id, enabled);
}

void SourceModel::setSortModeByName(const QString &modeName)
{
    if (modeName == QLatin1String("Name"))
        return;
    Q_EMIT sortModeChanged();
}

void SourceModel::setSortAscending(bool ascending)
{
    if (ascending == m_sortAscending)
        return;
    m_sortAscending = ascending;
    Q_EMIT sortAscendingChanged();
    resort();
}

void SourceModel::toggleSortDirection()
{
    setSortAscending(!m_sortAscending);
}

void SourceModel::resort()
{
    if (m_rows.size() < 2)
        return;
    beginResetModel();
    std::stable_sort(m_rows.begin(), m_rows.end(), [this](const Row &left, const Row &right) {
        const int byName = left.name.compare(right.name, Qt::CaseInsensitive);
        if (byName != 0)
            return m_sortAscending ? byName < 0 : byName > 0;
        return left.id < right.id;
    });
    endResetModel();
}

void SourceModel::applyRows(const QList<Row> &rows, const QString &error)
{
    beginResetModel();
    m_rows = rows;
    std::stable_sort(m_rows.begin(), m_rows.end(), [this](const Row &left, const Row &right) {
        const int byName = left.name.compare(right.name, Qt::CaseInsensitive);
        if (byName != 0)
            return m_sortAscending ? byName < 0 : byName > 0;
        return left.id < right.id;
    });
    endResetModel();

    if (m_loadError != error) {
        m_loadError = error;
        Q_EMIT loadErrorChanged();
    }
    Q_EMIT countChanged();
    if (!m_loaded) {
        m_loaded = true;
        Q_EMIT loadedChanged();
    }
}

int SourceModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant SourceModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case IdRole: return row.id;
    case NameRole: return row.name;
    case KindRole: return QVariant::fromValue(row.kind);
    case EnabledRole: return row.enabled;
    case OriginUrlRole: return row.originUrl;
    case ScopeRole: return row.scope == Catalog::Scope::User
            ? QStringLiteral("user") : QStringLiteral("system");
    }
    return {};
}

QHash<int, QByteArray> SourceModel::roleNames() const
{
    return {
        {IdRole, "id"},
        {NameRole, "name"},
        {KindRole, "kind"},
        {EnabledRole, "enabled"},
        {OriginUrlRole, "originUrl"},
        {ScopeRole, "scope"},
    };
}
