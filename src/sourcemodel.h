/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QAbstractListModel>
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>
#include <functional>

#include "catalog/catalogtypes.h"

namespace PackageKit
{
class Transaction;
}

/*
    Generic software-source model. Native repositories are enumerated and
    toggled through PackageKit; Flatpak remotes are read and toggled through
    libflatpak. The PackageKit backend decides which native source formats
    and operations the host supports. No backend configuration files, package
    manager commands, or application-owned privileged helpers are used.
*/
class SourceModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(QString loadError READ loadError NOTIFY loadErrorChanged)
    Q_PROPERTY(QString sortModeName READ sortModeName WRITE setSortModeByName NOTIFY sortModeChanged)
    Q_PROPERTY(bool sortAscending READ sortAscending WRITE setSortAscending NOTIFY sortAscendingChanged)

public:
    enum class Kind { PackageKitRepo, FlatpakRemote };
    Q_ENUM(Kind)

    enum Roles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        KindRole,
        EnabledRole,
        OriginUrlRole,
        ScopeRole,
    };
    Q_ENUM(Roles)

    struct Row {
        QString id;        // namespaced stable model key
        QString backendId; // opaque identifier passed to PackageKit/libflatpak
        QString name;
        Kind kind = Kind::PackageKitRepo;
        bool enabled = true;
        QString originUrl;
        Catalog::Scope scope = Catalog::Scope::System;
    };

    struct ToggleResult {
        bool ok = false;
        QString error;
    };
    using ToggleFunction = std::function<ToggleResult(const Row &row, bool enabled)>;

    explicit SourceModel(QObject *parent = nullptr);

    bool loaded() const { return m_loaded; }
    QString loadError() const { return m_loadError; }

    Q_INVOKABLE void loadRealState();
    Q_INVOKABLE void setSourceEnabled(const QString &id, bool enabled);
    Q_INVOKABLE void toggleSortDirection();

    // Deterministic seams for model tests; these never access system sources.
    void setToggleFunction(ToggleFunction fn);
    void setRowsForTesting(const QList<Row> &rows);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void countChanged();
    void loadedChanged();
    void loadErrorChanged();
    void sortModeChanged();
    void sortAscendingChanged();
    void sourceToggleFinished(bool ok, const QString &error, const QString &id, bool enabled);

private:
    struct FlatpakLoadResult {
        QList<Row> rows;
        QString error;
    };

    void startPackageKitQuery();
    void finishPackageKitQuery(const QList<Row> &rows, const QString &error);
    void maybeApplyRows();
    void completeToggle(const ToggleResult &result);
    void applyRows(const QList<Row> &rows, const QString &error);
    void resort();

    QString sortModeName() const { return QStringLiteral("Name"); }
    void setSortModeByName(const QString &modeName);
    bool sortAscending() const { return m_sortAscending; }
    void setSortAscending(bool ascending);

    QList<Row> m_rows;
    QList<Row> m_nativeRows;
    QList<Row> m_flatpakRows;
    QString m_nativeError;
    QString m_flatpakError;
    QString m_loadError;
    bool m_loaded = false;
    bool m_loading = false;
    bool m_nativeDone = false;
    bool m_flatpakDone = false;
    bool m_sortAscending = true;

    QFutureWatcher<FlatpakLoadResult> m_flatpakWatcher;
    QFutureWatcher<ToggleResult> m_toggleWatcher;
    QPointer<PackageKit::Transaction> m_repoListTransaction;
    QPointer<PackageKit::Transaction> m_repoEnableTransaction;
    QTimer m_daemonWatchdog;
    QMetaObject::Connection m_daemonReadyConnection;
    ToggleFunction m_toggleFn;
    QString m_toggleError;
    QString m_pendingToggleId;
    bool m_pendingToggleEnabled = false;
};
