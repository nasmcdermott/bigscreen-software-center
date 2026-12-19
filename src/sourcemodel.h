/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QAbstractListModel>
#include <QFutureWatcher>
#include <functional>

/*
    Listing of software sources with enable/disable support (M1.1).

    Rows come from the real system state: locally cached rpm repositories
    and configured Flatpak remotes (libflatpak, local state only), plus —
    when the session bus provides it — PackageKit's repository list so
    disabled rpm repositories are visible too. Reads run on a worker
    thread (plan §6.7); rows are applied on the model's home thread.

    setSourceEnabled() toggles the enabled flag of one source:
      - Flatpak user remotes via libflatpak (no privileges),
      - rpm repositories via PackageKit SetRepoEnabled (polkit prompt).
    No transaction is ever started: nothing is installed, removed or
    refreshed. The backend call is injectable for tests.
*/
class SourceModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    // list-page sorting (M3): sources have a name and a last-refresh time —
    // version/size sorting does not apply (the data does not exist)
    Q_PROPERTY(QString sortModeName READ sortModeName WRITE setSortModeByName NOTIFY sortModeChanged)
    Q_PROPERTY(bool sortAscending READ sortAscending WRITE setSortAscending NOTIFY sortAscendingChanged)

public:
    enum class Kind { RpmRepo, FlatpakRemote };
    Q_ENUM(Kind)

    enum Roles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        KindRole,
        EnabledRole,
        OriginUrlRole,
        AppStreamCoverageRole,
        LastRefreshRole,
    };
    Q_ENUM(Roles)

    struct Row {
        QString id;
        QString name;
        Kind kind = Kind::RpmRepo;
        bool enabled = true;
        QString originUrl;
        bool appstreamCoverage = true;
        QString lastRefresh;
    };

    Q_INVOKABLE void toggleSortDirection();

    struct ToggleResult {
        bool ok = false;
        QString error;
    };
    // Backend of one toggle: given the row and the requested state, apply
    // it to the system. Injectable for tests (never touches real repos).
    using ToggleFunction = std::function<ToggleResult(const Row &row, bool enabled)>;

    explicit SourceModel(QObject *parent = nullptr);

    bool loaded() const { return m_loaded; }

    // real system state (async; rows applied via loadedChanged)
    Q_INVOKABLE void loadRealState();

    // M1.1: enable/disable one source (async). Emits sourceToggleFinished.
    Q_INVOKABLE void setSourceEnabled(const QString &id, bool enabled);
    void setToggleFunction(ToggleFunction fn);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void countChanged();
    void loadedChanged();
    void sortModeChanged();
    void sortAscendingChanged();
    void sourceToggleFinished(bool ok, const QString &error, const QString &id, bool enabled);

private:
    void loadFixtures();
    void applyRows(const QList<Row> &rows);

    // list-page sorting (M3)
    QString sortModeName() const;
    void setSortModeByName(const QString &modeName);
    bool sortAscending() const;
    void setSortAscending(bool ascending);
    void resort();
    enum class SortMode { Name, LastRefresh };
    SortMode m_sortMode = SortMode::Name;
    bool m_sortAscending = true;

    QList<Row> m_rows;
    bool m_loaded = false;
    QFutureWatcher<QList<Row>> m_realStateWatcher;
    QFutureWatcher<ToggleResult> m_toggleWatcher;
    ToggleFunction m_toggleFn;
    QString m_pendingToggleId;
    bool m_pendingToggleEnabled = false;
};
