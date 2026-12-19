/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QAbstractListModel>
#include <QSortFilterProxyModel>
#include <QTimer>

#include "catalog/catalogtypes.h"
#include "catalog/catalogstore.h"

/*
    CatalogModel v2 — identity rows backed by CatalogStore (M1 task 2).

    One row per Catalog::AppIdentity. This model is the ONLY component that
    translates CatalogStore change records into QAbstractItemModel
    notifications (plan §6.1). Existing role names keep their meaning; the
    documented semantic changes (M1 plan §6.3) are:

      - `status` was per-artifact-row in M0; it is now the identity-level
        derived status: UpdateAvailable > IsInstalled > Available > Unknown.
      - `ambiguousCount` is repurposed as the identity's artifact count.
      - `sourceOrigin` is the canonical source label (single artifact: that
        artifact's origin; several: "Multiple sources").
      - `installedVersion`/`availableVersion` are identity-level highest
        installed/candidate versions ("" when none).
      - `category` returns the identity's first category; use `categories`
        for membership checks.

    New roles: identityId, identityQuality, appstreamCovered, categories,
    canonicalSourceLabel, artifacts (ArtifactsSubModel*), installations
    (InstallationsSubModel*). None removed.

    Until the real assembler lands (tasks 3-5), CatalogModel attaches to a
    shared fixture CatalogStore built from the M0 fixture data.
*/

class ArtifactsSubModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        ArtifactIdRole = Qt::UserRole + 1,
        KindRole,
        KindLabelRole,
        SourceIdRole,
        SourceOriginRole,
        PackageDataRole,
        BranchRole,
        InstalledVersionRole, // highest installation of THIS artifact
        AvailableVersionRole,
        UpdateKindRole,
    };
    Q_ENUM(Roles)

    explicit ArtifactsSubModel(QObject *parent = nullptr);

    // QML-visible install state (QAbstractItemModel::data() is not
    // invokable from QML — the page must not scrape roles by hand)
    // QML-reactive form of hasInstalledArtifact(): QML bindings cannot
    // track Q_INVOKABLE calls, so the detail page's status text went stale
    // after a remove/uninstall flipped the install state (found live: the
    // header kept "Installed" while the action row already said "Install")
    Q_PROPERTY(bool hasInstalled READ hasInstalledArtifact NOTIFY hasInstalledChanged)
    // identity-level stale-metadata note, recomputed on every reset so the
    // detail page's note cannot outlive the install state that produced it
    Q_PROPERTY(QString metadataNote READ metadataNote NOTIFY metadataNoteChanged)

    Q_INVOKABLE bool hasInstalledArtifact() const;
    QString metadataNote() const { return m_metadataNote; }

    // EVR comparison for QML action decisions (the detail page must not
    // string-compare versions: "5:153.9.0-2" != "153.9.0-2" as text but is
    // the SAME version by EVR — the IceCat "Remove" button turned into a
    // no-op "Update" through string inequality)
    Q_INVOKABLE static int compareVersionStrings(const QString &a, const QString &b);
    // role payload of one artifact row for QML action-list building
    // (required-property delegates cannot iterate a QAIM model from JS)
    Q_INVOKABLE QVariantMap artifactAt(int row) const;

    // in-place update: same QObject across identityArtifactsChanged (§6.2)
    void reset(const QVector<Catalog::Artifact> &artifacts,
               const QVector<Catalog::Installation> &installations);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void hasInstalledChanged();
    void metadataNoteChanged();

private:
    QVector<Catalog::Artifact> m_artifacts;
    QVector<Catalog::Installation> m_installations;
    QString m_metadataNote;
};

class InstallationsSubModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        ArtifactKeyRole = Qt::UserRole + 1,
        KindLabelRole,
        ScopeRole,
        ScopeLabelRole,
        InstalledVersionRole,
    };
    Q_ENUM(Roles)

    explicit InstallationsSubModel(QObject *parent = nullptr);

    void reset(const QVector<Catalog::Installation> &installations);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    QVector<Catalog::Installation> m_installations;
};

class CatalogModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(Section section READ section WRITE setSection NOTIFY sectionChanged)
    Q_PROPERTY(Catalog::CatalogStore *store READ store WRITE setStore NOTIFY storeChanged)
    // QML models do not get an automatic count property (M2 task 6 bug:
    // .count was undefined, hiding every empty-state binding)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum class Section { Home, Discover, Updates, Installed, Sources };
    Q_ENUM(Section)

    // M1 plan §6.3: identity-level derived status (was per-artifact-row in M0)
    enum class Status { Unknown, Available, IsInstalled, UpdateAvailable };
    Q_ENUM(Status)

    enum Roles {
        IdRole = Qt::UserRole + 1,
        IdentityIdRole,
        IdentityQualityRole,
        AppstreamCoveredRole,
        NameRole,
        SummaryRole,
        IconTextRole,
        IconColorRole,
        StatusRole,
        ArtifactIdRole,
        SourceIdRole,
        SourceOriginRole,
        CanonicalSourceLabelRole,
        InstalledVersionRole,
        AvailableVersionRole,
        UpdateKindRole,
        UpdateKindsRole,
        MetadataNoteRole, // §7: "installed newer than repository metadata" note
        DescriptionRole,  // M2 task 1 metadata (full AppStream description)
        ProjectLicenseRole,
        HomepageUrlRole,
        CategoryRole,
        CategoriesRole,
        AmbiguousCountRole, // artifact count of the identity (repurposed)
        SectionRole,
        ArtifactsRole,
        InstallationsRole,
        InstallDateRole, // max installedAt epoch secs, 0 = unknown
        SizeRole,        // installed size (sum); available size fallback
    };
    Q_ENUM(Roles)

    explicit CatalogModel(QObject *parent = nullptr);
    ~CatalogModel() override;

    Section section() const;
    void setSection(Section section);

    // Backing store. Defaults to the shared fixture store (tasks 3-5 will
    // inject the real assembler's store). Reconnecting rebuilds the model.
    Catalog::CatalogStore *store() const;
    void setStore(Catalog::CatalogStore *store);

    // Row helpers used by tests and the filter model.
    Catalog::CatalogStore *catalogStore() const { return m_store; }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // identity-level derived status (M1 plan §6.3/§6.4)
    static Status derivedStatus(const Catalog::AppIdentity &identity);
    static Catalog::UpdateKind derivedUpdateKind(const Catalog::AppIdentity &identity);
    static QString canonicalSourceLabel(const Catalog::AppIdentity &identity);

    const Catalog::AppIdentity *identityAt(int row) const;

    // Display fields of one identity row as a single map for QML. Required
    // -property delegates cannot iterate a QAIM model from JS, and the
    // featured banner needs to scan rows for rich metadata before any
    // delegate exists (same rationale as ArtifactsSubModel::artifactAt).
    // Keys match the detailRequested payload: identityId, name, summary,
    // origin, note, description, license, homepage, artifacts.
    Q_INVOKABLE QVariantMap identityFields(int row) const;

    // model row for a catalog identity id (-1 if absent); tolerant of the
    // ".desktop" suffix variants (KDE's featured list mixes both forms:
    // "org.kde.krita" vs "org.kde.kolourpaint.desktop")
    Q_INVOKABLE int rowForIdentityId(const QString &id) const;
    // Resolve an ordered ID list into catalog identity maps, optionally
    // filtering by one AppStream category; preserves the input ranking.
    Q_INVOKABLE QVariantList identityFieldsForIds(const QVariantList &ids,
                                                  const QString &category = {},
                                                  int limit = 0) const;

    // Fixture loading for tasks 2-4; the assembler replaces this.
    static void loadFixtureCatalog(Catalog::CatalogStore *store);

    // The one store behind every CatalogModel instance (fixture data until
    // the assembler is wired into main). Test/instrumentation seam: callers
    // may swap a new catalog into it and observe all models update.
    Q_INVOKABLE static Catalog::CatalogStore *sharedFixtureStore();

Q_SIGNALS:
    void sectionChanged();
    void storeChanged();
    void countChanged();

private Q_SLOTS:
    void onCatalogReloaded();
    void onIdentityAdded(const QString &id);
    void onIdentityRemoved(const QString &id);
    void onIdentityChanged(const QString &id);
    void onIdentityArtifactsChanged(const QString &id);
    void onIdentityInstallationsChanged(const QString &id);

private:
    ArtifactsSubModel *artifactsSubModel(int row);
    InstallationsSubModel *installationsSubModel(int row);
    QString originLabelFor(const Catalog::Artifact &artifact) const;

    Catalog::CatalogStore *m_store = nullptr;
    Section m_section = Section::Discover;
    QVector<QString> m_rowIds; // identity ids in stable store order
    QHash<QString, ArtifactsSubModel *> m_artifactsSubModels;
    QHash<QString, InstallationsSubModel *> m_installationsSubModels;
};

class CatalogFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT
    Q_PROPERTY(CatalogModel *source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(CatalogModel::Section section READ section WRITE setSection NOTIFY sectionChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY categoryChanged)
    Q_PROPERTY(QStringList identityIds READ identityIds WRITE setIdentityIds NOTIFY identityIdsChanged)
    Q_PROPERTY(QString sourceId READ sourceId WRITE setSourceId NOTIFY sourceIdChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    // Section-context presentation role (M1 plan §6.4): one identity appears
    // in several sections; presentationStatus derives the display state from
    // identity status + this filter's section.
    enum Roles { PresentationStatusRole = Qt::UserRole + 1000 };
    Q_ENUM(Roles)

    // Gamepad sort control (M3): mode + direction cycled by two buttons in
    // SortBar.qml. Sorting happens in lessThan() — the row ORDER only, the
    // underlying store order never changes.
    enum class SortMode { Name, Version, InstallDate, Size };
    Q_ENUM(SortMode)

    explicit CatalogFilterModel(QObject *parent = nullptr);

    CatalogModel *source() const;
    void setSource(CatalogModel *source);

    CatalogModel::Section section() const;
    void setSection(CatalogModel::Section section);

    const QString &searchText() const;
    void setSearchText(const QString &text);

    const QString &category() const;
    void setCategory(const QString &category);

    QStringList identityIds() const;
    void setIdentityIds(const QStringList &identityIds);

    // Source filter (M1 plan §6.3): identity passes when ANY artifact
    // belongs to that source — listings never fragment (audit Q2).
    const QString &sourceId() const;
    void setSourceId(const QString &sourceId);

    CatalogFilterModel::SortMode sortMode() const;
    void setSortMode(CatalogFilterModel::SortMode mode);
    // QML-friendly active-mode name (mirrors SortMode)
    Q_PROPERTY(QString sortModeName READ sortModeName WRITE setSortModeByName NOTIFY sortModeChanged)
    QString sortModeName() const;
    Q_PROPERTY(bool sortAscending READ sortAscending WRITE setSortAscending NOTIFY sortAscendingChanged)
    bool sortAscending() const;
    void setSortAscending(bool ascending);
    // QML seam: assign mode by name ("Name", "Version", "InstallDate",
    // "Size") — avoids exposing enum machinery to QML.
    Q_INVOKABLE void setSortModeByName(const QString &modeName);
    // QML seam: toggles ascending <-> descending when mode is already active.
    Q_INVOKABLE void toggleSortDirection();

    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void sourceChanged();
    void sectionChanged();
    void searchTextChanged();
    void categoryChanged();
    void identityIdsChanged();
    void sourceIdChanged();
    void countChanged();
    void sortModeChanged();
    void sortAscendingChanged();

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;
    // QSortFilterProxyModel sorts dynamically on role data changes — but our
    // role set is computed on demand; rely on the source's own change signals.
    void setSourceModel(QAbstractItemModel *sourceModel) override;

private Q_SLOTS:
    void applyPendingSearch();

private:
    void applySortMode();
    CatalogModel *m_source = nullptr;
    CatalogModel::Section m_section = CatalogModel::Section::Discover;
    QString m_searchText;      // applied search text
    QString m_pendingSearch;   // debounced incoming text (plan §6.5)
    QTimer *m_searchTimer = nullptr;
    QString m_category = QStringLiteral("All");
    QStringList m_identityIds;
    QString m_sourceId;
    SortMode m_sortMode = SortMode::Name;
    bool m_sortAscending = true;
    QMetaObject::Connection m_sourceCountConnection;
};
