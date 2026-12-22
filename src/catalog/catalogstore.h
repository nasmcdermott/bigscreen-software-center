/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "catalogtypes.h"

#include <QObject>
#include <QHash>
#include <QString>
#include <QVector>

namespace Catalog
{

/*
    Identity-centric catalog state.

    CatalogStore owns the identity map and emits CHANGE RECORDS only.
    It is deliberately NOT a QAbstractItemModel and never calls any
    QAIM notification API — CatalogModel (the presentation model) is the
    only component translating these records into begin/end/dataChanged
    calls (M1 plan §6.1).

    Stability contract (M1 plan §6.2):
      - identities are keyed by stable ids; kept identities are mutated in
        place, never destroyed and re-created;
      - only genuinely added/removed identities produce add/remove records;
      - insertion order is stable across updates (kept identities keep
        their position; new identities append).
*/
class CatalogStore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
public:
    explicit CatalogStore(QObject *parent = nullptr);

    // --- read access ---
    bool contains(const QString &id) const;
    const AppIdentity *identity(const QString &id) const; // null if absent
    QVector<AppIdentity> identities() const; // snapshot, stable order
    int count() const { return m_order.size(); }
    // true while swapCatalog() mutations run: models skip granular record
    // handling and rebuild once on catalogReloaded (M2: first populate of
    // ~7.7k identities must not churn QML delegates row-by-row)
    bool bulkUpdating() const { return m_bulkUpdate; }

    // bumped on every catalogReloaded (M2 task 5: QML icon URLs use it as a
    // cache-buster so already-created cards re-request once the provider
    // index snapshot lands)
    int revision() const { return m_revision; }

    // --- mutations (emit change records) ---
    // Inserts or diffs-updates one identity. Emits no signal when nothing
    // changed. Returns true when the store changed.
    bool addOrUpdateIdentity(const AppIdentity &identity);
    // Returns false (no record) when the id is unknown.
    bool removeIdentity(const QString &id);
    // Diff-based full-catalog replacement: removals first, then updates,
    // then additions; catalogReloaded() closes the transaction.
    void swapCatalog(const QVector<AppIdentity> &candidate);
    // Visual cache-buster for granular icon updates (SnapIconFetcher): bumps
    // the revision so already-created QML cards re-request their image.
    // Never changes catalog data.
    void bumpRevision();

Q_SIGNALS:
    void revisionChanged();
    void identityAdded(const QString &id);
    void identityRemoved(const QString &id);
    void identityChanged(const QString &id); // canonical metadata/fields
    void identityArtifactsChanged(const QString &id);
    void identityInstallationsChanged(const QString &id);
    void catalogReloaded();

private:
    // applies candidate fields to an existing identity in place; returns
    // which parts changed
    struct Diff {
        bool metadata = false;
        bool artifacts = false;
        bool installations = false;
        bool any() const { return metadata || artifacts || installations; }
    };
    Diff diffUpdate(AppIdentity &into, const AppIdentity &from) const;

    QHash<QString, AppIdentity> m_identities;
    QVector<QString> m_order;
    int m_revision = 0;
    bool m_bulkUpdate = false; // stable insertion order
};

} // namespace Catalog
