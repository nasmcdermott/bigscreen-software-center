/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "catalogstore.h"

#include <QSet>

namespace Catalog
{

CatalogStore::CatalogStore(QObject *parent)
    : QObject(parent)
{
}

bool CatalogStore::contains(const QString &id) const
{
    return m_identities.contains(id);
}

const AppIdentity *CatalogStore::identity(const QString &id) const
{
    auto it = m_identities.constFind(id);
    return it == m_identities.constEnd() ? nullptr : &it.value();
}

QVector<AppIdentity> CatalogStore::identities() const
{
    QVector<AppIdentity> out;
    out.reserve(m_order.size());
    for (const QString &id : m_order) {
        auto it = m_identities.constFind(id);
        Q_ASSERT(it != m_identities.constEnd());
        out.append(it.value());
    }
    return out;
}

bool CatalogStore::addOrUpdateIdentity(const AppIdentity &identity)
{
    if (identity.id.isEmpty())
        return false;

    auto it = m_identities.find(identity.id);
    if (it == m_identities.end()) {
        m_identities.insert(identity.id, identity);
        m_order.append(identity.id);
        Q_EMIT identityAdded(identity.id);
        return true;
    }

    Diff d = diffUpdate(it.value(), identity);
    if (!d.any())
        return false;
    if (d.metadata)
        Q_EMIT identityChanged(identity.id);
    if (d.artifacts)
        Q_EMIT identityArtifactsChanged(identity.id);
    if (d.installations)
        Q_EMIT identityInstallationsChanged(identity.id);
    return true;
}

bool CatalogStore::removeIdentity(const QString &id)
{
    if (!m_identities.contains(id))
        return false;
    m_identities.remove(id);
    m_order.removeAll(id);
    Q_EMIT identityRemoved(id);
    return true;
}

void CatalogStore::swapCatalog(const QVector<AppIdentity> &candidate)
{
    // bulk mode only for the FIRST populate (empty -> non-empty): models
    // skip granular handling and rebuild once on catalogReloaded. Refreshes
    // on a populated store stay granular (D2 focus anchoring depends on it).
    m_bulkUpdate = !m_order.isEmpty() ? false : !candidate.isEmpty();
    QSet<QString> candidateIds;
    candidateIds.reserve(candidate.size());
    for (const AppIdentity &ai : candidate)
        candidateIds.insert(ai.id);

    // removals first
    const QVector<QString> before = m_order;
    for (const QString &id : before)
        if (!candidateIds.contains(id))
            removeIdentity(id);

    // updates (kept identities, in their existing order)
    for (const QString &id : m_order) {
        for (const AppIdentity &ai : candidate)
            if (ai.id == id)
                addOrUpdateIdentity(ai);
    }

    // additions (candidate order)
    for (const AppIdentity &ai : candidate)
        if (!contains(ai.id))
            addOrUpdateIdentity(ai);

    m_bulkUpdate = false;
    ++m_revision;
    Q_EMIT revisionChanged();
    Q_EMIT catalogReloaded();
}

CatalogStore::Diff CatalogStore::diffUpdate(AppIdentity &into, const AppIdentity &from) const
{
    Diff d;
    // In-place mutation of kept identities (stability contract): copy the
    // candidate's parts only where they differ.
    if (!metadataEqual(into, from)) {
        into.quality = from.quality;
        into.name = from.name;
        into.summary = from.summary;
        into.iconText = from.iconText;
        into.iconColor = from.iconColor;
        into.categories = from.categories;
        into.appstreamCovered = from.appstreamCovered;
        d.metadata = true;
    }
    if (!artifactsEqual(into, from)) {
        into.artifacts = from.artifacts;
        d.artifacts = true;
    }
    if (!installationsEqual(into, from)) {
        into.installations = from.installations;
        d.installations = true;
    }
    return d;
}

} // namespace Catalog
