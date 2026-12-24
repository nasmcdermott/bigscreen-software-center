/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "snapstoremodel.h"

#include <QDebug>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <iterator>
#include <utility>

SnapStoreModel::SnapStoreModel(QObject *parent)
    : SnapStoreModel(Catalog::snapStoreSearch, parent)
{
}

SnapStoreModel::SnapStoreModel(SearchFunction search, QObject *parent)
    : QAbstractListModel(parent)
    , m_search(std::move(search))
{
    connect(&m_watcher, &QFutureWatcher<QPair<QVector<Catalog::InstalledSnapRef>, QString>>::finished,
            this, &SnapStoreModel::onSearchFinished);
    QTimer::singleShot(0, this, &SnapStoreModel::refresh);
}

SnapStoreModel::~SnapStoreModel()
{
    ++m_generation;
    m_watcher.waitForFinished();
}

void SnapStoreModel::setCatalogStore(Catalog::CatalogStore *store)
{
    if (m_catalogStore == store)
        return;
    if (m_catalogStore)
        disconnect(m_catalogStore, nullptr, this, nullptr);
    m_catalogStore = store;
    if (m_catalogStore) {
        connect(m_catalogStore, &Catalog::CatalogStore::catalogReloaded,
                this, &SnapStoreModel::mergeSearchResultsIntoCatalog);
        if (!m_loading)
            mergeSearchResultsIntoCatalog();
    }
}

int SnapStoreModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_snaps.size();
}

QVariant SnapStoreModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_snaps.size())
        return {};
    const auto &snap = m_snaps.at(index.row());
    switch (role) {
    case NameRole: return snap.name;
    case SnapTitleRole: return snap.title.isEmpty() ? snap.name : snap.title;
    case SummaryRole: return snap.summary;
    case PublisherRole: return snap.publisher;
    case VersionRole: return snap.version;
    case ChannelRole: return snap.channel;
    case IconUrlRole: return snap.iconUrl;
    case SnapIdRole: return QStringLiteral("snap:") + snap.name;
    default: return {};
    }
}

QHash<int, QByteArray> SnapStoreModel::roleNames() const
{
    return {
        {NameRole, "name"},
        {SnapTitleRole, "snapTitle"},
        {SummaryRole, "summary"},
        {PublisherRole, "publisher"},
        {VersionRole, "version"},
        {ChannelRole, "channel"},
        {IconUrlRole, "iconUrl"},
        {SnapIdRole, "snapId"},
    };
}

void SnapStoreModel::setSearchText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (m_searchText == trimmed)
        return;
    m_searchText = trimmed;
    Q_EMIT searchTextChanged();
    const quint64 generation = ++m_generation;
    QTimer::singleShot(250, this, [this, generation, trimmed]() {
        if (generation == m_generation)
            startSearch(trimmed, generation);
    });
}

QVariantMap SnapStoreModel::snapAt(int row) const
{
    if (row < 0 || row >= m_snaps.size())
        return {};
    const auto &snap = m_snaps.at(row);
    return {
        {QStringLiteral("name"), snap.name},
        {QStringLiteral("title"), snap.title.isEmpty() ? snap.name : snap.title},
        {QStringLiteral("summary"), snap.summary},
        {QStringLiteral("publisher"), snap.publisher},
        {QStringLiteral("version"), snap.version},
        {QStringLiteral("channel"), snap.channel},
        {QStringLiteral("snapId"), QStringLiteral("snap:") + snap.name},
    };
}

void SnapStoreModel::refresh()
{
    const quint64 generation = ++m_generation;
    startSearch(m_searchText, generation);
}

void SnapStoreModel::setLoading(bool loading)
{
    if (m_loading == loading)
        return;
    m_loading = loading;
    Q_EMIT loadingChanged();
}

void SnapStoreModel::setError(const QString &error)
{
    if (m_error == error)
        return;
    m_error = error;
    Q_EMIT errorChanged();
}

void SnapStoreModel::startSearch(const QString &query, quint64 generation)
{
    if (m_watcher.isRunning()) {
        m_queuedQuery = query;
        m_queuedGeneration = generation;
        m_hasQueuedSearch = true;
        return;
    }
    setLoading(true);
    setError({});
    m_watcher.setFuture(QtConcurrent::run([query, search = m_search]() {
        QPair<QVector<Catalog::InstalledSnapRef>, QString> result;
        search(query, &result.first, &result.second, 100);
        return result;
    }));
    m_searchGeneration = generation;
}

void SnapStoreModel::mergeSearchResultsIntoCatalog()
{
    if (!m_catalogStore)
        return;

    // Search-only Snap identities are temporary catalog rows; installed or
    // AppStream-claimed identities remain shared catalog entries. The
    // backend-derived identity is always snap:<name> when no AppStream claim
    // exists, independent of install state.
    for (const SearchArtifactUpdate &searchArtifact : std::as_const(m_searchArtifacts)) {
        const Catalog::AppIdentity *existing = m_catalogStore->identity(searchArtifact.identityId);
        if (!existing)
            continue;
        const bool installed = std::any_of(
            existing->installations.cbegin(), existing->installations.cend(),
            [&searchArtifact](const Catalog::Installation &installation) {
                return installation.artifactKey == searchArtifact.artifactId;
            });

        Catalog::AppIdentity updated = *existing;
        auto artifact = std::find_if(updated.artifacts.begin(), updated.artifacts.end(),
                                     [&searchArtifact](const Catalog::Artifact &candidate) {
                                         return candidate.id == searchArtifact.artifactId;
                                     });
        if (artifact == updated.artifacts.end())
            continue;
        artifact->versions.removeIf([&searchArtifact](const Catalog::Version &version) {
            return searchArtifact.addedVersions.contains(version);
        });
        if (searchArtifact.createdArtifact && !installed) {
            updated.artifacts.erase(artifact);
        } else if (!installed && !searchArtifact.searchBranch.isEmpty()
                   && artifact->branch == searchArtifact.searchBranch) {
            artifact->branch = searchArtifact.previousBranch;
        }
        m_catalogStore->addOrUpdateIdentity(updated);
        if (!updated.appstreamCovered && updated.artifacts.isEmpty()
            && !updated.hasInstallation())
            m_catalogStore->removeIdentity(searchArtifact.identityId);
    }
    m_searchArtifacts.clear();

    const QVector<Catalog::AppIdentity> existingIdentities = m_catalogStore->identities();
    for (const Catalog::InstalledSnapRef &snap : std::as_const(m_snaps)) {
        if (snap.name.isEmpty())
            continue;

        QString identityId;
        for (const Catalog::AppIdentity &candidate : existingIdentities) {
            if (candidate.availableSnapNames.contains(snap.name)
                || std::any_of(candidate.artifacts.cbegin(), candidate.artifacts.cend(),
                               [&snap](const Catalog::Artifact &artifact) {
                                   return artifact.kind == Catalog::ArtifactKind::Snap
                                       && artifact.pkgName == snap.name;
                               })) {
                identityId = candidate.id;
                break;
            }
        }
        if (identityId.isEmpty())
            identityId = QStringLiteral("snap:") + snap.name;

        Catalog::AppIdentity identity;
        if (const Catalog::AppIdentity *existing = m_catalogStore->identity(identityId)) {
            identity = *existing;
        } else {
            identity.id = identityId;
            identity.name = snap.title.isEmpty() ? snap.name : snap.title;
            identity.summary = snap.summary;
            identity.quality = Catalog::IdentityQuality::Weak;
            identity.appstreamCovered = false;
        }
        // pure snap identities carry their snapd icon source for the icon
        // fetcher; AppStream-claimed identities keep their pool icons
        if (!identity.appstreamCovered && identity.snapIconUrl.isEmpty())
            identity.snapIconUrl = snap.iconUrl;
        if (identity.name.isEmpty())
            identity.name = snap.title.isEmpty() ? snap.name : snap.title;
        if (identity.summary.isEmpty())
            identity.summary = snap.summary;
        if (identity.categories.isEmpty())
            identity.categories = snap.categories;

        const QString artifactId = QStringLiteral("snap:") + snap.name;
        auto artifact = std::find_if(identity.artifacts.begin(), identity.artifacts.end(),
                                     [&artifactId](const Catalog::Artifact &candidate) {
                                         return candidate.id == artifactId;
                                     });
        SearchArtifactUpdate searchArtifact;
        searchArtifact.identityId = identityId;
        searchArtifact.artifactId = artifactId;
        searchArtifact.createdArtifact = artifact == identity.artifacts.end();
        if (searchArtifact.createdArtifact) {
            Catalog::Artifact created;
            created.kind = Catalog::ArtifactKind::Snap;
            created.pkgName = snap.name;
            created.id = artifactId;
            identity.artifacts.append(created);
            artifact = std::prev(identity.artifacts.end());
        }
        searchArtifact.previousBranch = artifact->branch;
        if (!snap.channel.isEmpty() && artifact->branch != snap.channel) {
            artifact->branch = snap.channel;
            searchArtifact.searchBranch = snap.channel;
        }
        if (!snap.version.isEmpty()) {
            Catalog::Version available;
            available.version = snap.version;
            available.sourceId = QStringLiteral("snap-store");
            if (!artifact->versions.contains(available)) {
                artifact->versions.append(available);
                searchArtifact.addedVersions.append(available);
            }
        }

        m_catalogStore->addOrUpdateIdentity(identity);
        if (searchArtifact.createdArtifact || !searchArtifact.addedVersions.isEmpty()
            || !searchArtifact.searchBranch.isEmpty())
            m_searchArtifacts.append(std::move(searchArtifact));
    }
}

void SnapStoreModel::onSearchFinished()
{
    const auto result = m_watcher.result();
    setLoading(false);
    if (m_searchGeneration != m_generation) {
        // Discard stale results and immediately launch the newest queued query;
        // search completion never changes focus.
        if (m_hasQueuedSearch) {
            const QString query = m_queuedQuery;
            const quint64 generation = m_queuedGeneration;
            m_hasQueuedSearch = false;
            startSearch(query, generation);
        }
        return;
    }
    setError(result.second);
    if (!result.second.isEmpty()) {
        // A failed query (timeout, network flake) keeps the last good
        // results visible; the next successful search replaces them.
        // Wiping here turned Discover into "No results" mid-typing.
        qWarning() << "Snap store search failed for" << m_searchText
                   << ':' << result.second;
    } else {
        beginResetModel();
        m_snaps = result.first;
        endResetModel();
        Q_EMIT countChanged();
        mergeSearchResultsIntoCatalog();
    }
    if (m_hasQueuedSearch) {
        const QString query = m_queuedQuery;
        const quint64 generation = m_queuedGeneration;
        m_hasQueuedSearch = false;
        startSearch(query, generation);
    }
}
