/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "snapreader.h"
#include "catalogstore.h"

#include <QAbstractListModel>
#include <QFutureWatcher>
#include <functional>

class SnapStoreModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(Catalog::CatalogStore *catalogStore READ catalogStore WRITE setCatalogStore)

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        SnapTitleRole,
        SummaryRole,
        PublisherRole,
        VersionRole,
        ChannelRole,
        IconUrlRole,
        SnapIdRole,
    };
    Q_ENUM(Role)

    using SearchFunction = std::function<bool(const QString &, QVector<Catalog::InstalledSnapRef> *,
                                              QString *, int)>;

    explicit SnapStoreModel(QObject *parent = nullptr);
    explicit SnapStoreModel(SearchFunction search, QObject *parent = nullptr);
    ~SnapStoreModel() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    int count() const { return m_snaps.size(); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString searchText() const { return m_searchText; }
    void setSearchText(const QString &text);
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    Catalog::CatalogStore *catalogStore() const { return m_catalogStore; }
    void setCatalogStore(Catalog::CatalogStore *store);

    Q_INVOKABLE QVariantMap snapAt(int row) const;
    Q_INVOKABLE void refresh();

Q_SIGNALS:
    void searchTextChanged();
    void loadingChanged();
    void errorChanged();
    void countChanged();

private:
    struct SearchArtifactUpdate {
        QString identityId;
        QString artifactId;
        QString previousBranch;
        QString searchBranch;
        QVector<Catalog::Version> addedVersions;
        bool createdArtifact = false;
    };

    void setLoading(bool loading);
    void setError(const QString &error);
    void startSearch(const QString &query, quint64 generation);
    void onSearchFinished();
    void mergeSearchResultsIntoCatalog();

    QVector<Catalog::InstalledSnapRef> m_snaps;
    Catalog::CatalogStore *m_catalogStore = nullptr;
    QVector<SearchArtifactUpdate> m_searchArtifacts;
    QFutureWatcher<QPair<QVector<Catalog::InstalledSnapRef>, QString>> m_watcher;
    QString m_searchText;
    QString m_error;
    bool m_loading = false;
    quint64 m_generation = 0;
    quint64 m_searchGeneration = 0;
    QString m_queuedQuery;
    quint64 m_queuedGeneration = 0;
    bool m_hasQueuedSearch = false;
    SearchFunction m_search;
};
