/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    CatalogModel v2 — identity rows backed by CatalogStore (M1 task 2).

    See catalogmodel.h for the role contract and documented semantic changes.
    Until the real assembler lands (tasks 3-5), loadFixtureCatalog() builds
    the M0 fixture data as proper Catalog::AppIdentity structures — merged
    per identity (Firefox RPM+Flatpak is ONE row; Kdenlive Flatpak+RPM is
    ONE row).
*/

#include "catalogmodel.h"
#include <QDebug>

#include <QColor>
#include <QSet>

// ------------------------------------------------------------------ helpers

namespace
{
QString iconColorFor(const QString &name)
{
    const QList<QColor> palette = {
        QColor(QStringLiteral("#5294e2")), QColor(QStringLiteral("#52b788")),
        QColor(QStringLiteral("#e0a458")), QColor(QStringLiteral("#c97b84")),
        QColor(QStringLiteral("#9d7bd8")), QColor(QStringLiteral("#57a6a1")),
    };
    return palette.at(qHash(name) % palette.size()).name();
}

QString originLabelForSourceId(const QString &sourceId)
{
    // Fixture-level mapping; the assembler (task 4/5) replaces this with
    // source metadata from the SourceModel.
    if (sourceId == QLatin1String("fedora"))
        return QStringLiteral("Fedora 45");
    if (sourceId == QLatin1String("rpmfusion"))
        return QStringLiteral("RPM Fusion");
    if (sourceId == QLatin1String("flathub"))
        return QStringLiteral("Flathub");
    return sourceId;
}
} // namespace

// ------------------------------------------------------- ArtifactsSubModel

ArtifactsSubModel::ArtifactsSubModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

void ArtifactsSubModel::reset(const QVector<Catalog::Artifact> &artifacts,
                              const QVector<Catalog::Installation> &installations)
{
    beginResetModel();
    m_artifacts = artifacts;
    m_installations = installations;
    endResetModel();

    // §7 stale-metadata note, mirrored from CatalogModel::data(): installed
    // but no candidate is newer than the highest installation
    QString installed;
    for (const Catalog::Installation &inst : m_installations)
        if (Catalog::compareVersions(inst.installedVersion, installed) > 0)
            installed = inst.installedVersion;
    bool hasCandidates = false;
    bool newerCandidate = false;
    for (const Catalog::Artifact &a : m_artifacts) {
        bool isInstalledArtifact = false;
        for (const Catalog::Installation &inst : m_installations)
            if (inst.artifactKey == a.id)
                isInstalledArtifact = true;
        if (!isInstalledArtifact)
            continue;
        for (const Catalog::Version &v : a.versions) {
            if (v.version.isEmpty())
                continue;
            hasCandidates = true;
            if (Catalog::isUpdateCandidate(installed, v.version))
                newerCandidate = true;
        }
    }
    const QString note = (installed.isEmpty() || !hasCandidates || newerCandidate)
        ? QString()
        : QStringLiteral("Installed version is newer than repository metadata");
    if (note != m_metadataNote) {
        m_metadataNote = note;
        Q_EMIT metadataNoteChanged();
    }
    Q_EMIT hasInstalledChanged();
}

bool ArtifactsSubModel::hasInstalledArtifact() const
{
    for (const Catalog::Installation &inst : m_installations)
        if (!inst.installedVersion.isEmpty())
            return true;
    return false;
}

int ArtifactsSubModel::compareVersionStrings(const QString &a, const QString &b)
{
    // a = candidate/available, b = installed — provenance-aware
    return Catalog::compareInstalledVsCandidate(b, a);
}

QVariantMap ArtifactsSubModel::artifactAt(int row) const
{
    QVariantMap m;
    const QModelIndex idx = index(row);
    if (!checkIndex(idx, CheckIndexOption::IndexIsValid))
        return m;
    m.insert(QStringLiteral("artifactId"), data(idx, ArtifactIdRole));
    const bool packageKit = data(idx, KindRole).value<Catalog::ArtifactKind>()
        == Catalog::ArtifactKind::PackageKit;
    m.insert(QStringLiteral("kindPackageKit"), packageKit);
    m.insert(QStringLiteral("kindRpm"), packageKit); // legacy fixture role alias.
    m.insert(QStringLiteral("sourceOrigin"), data(idx, SourceOriginRole));
    m.insert(QStringLiteral("packageData"), data(idx, PackageDataRole));
    m.insert(QStringLiteral("installedVersion"), data(idx, InstalledVersionRole));
    m.insert(QStringLiteral("availableVersion"), data(idx, AvailableVersionRole));
    return m;
}

int ArtifactsSubModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_artifacts.size();
}

QVariant ArtifactsSubModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Catalog::Artifact &a = m_artifacts.at(index.row());

    // highest installation of this artifact (any scope) — EVR compare,
    // NOT string compare ("1.28.9" > "1.28.10" lexicographically)
    QString installed;
    for (const Catalog::Installation &inst : m_installations) {
        if (inst.artifactKey != a.id)
            continue;
        if (installed.isEmpty()
            || Catalog::compareVersions(inst.installedVersion, installed) > 0)
            installed = inst.installedVersion;
    }
    // candidate newest version + its update kind (vs this artifact's install)
    // — EVR compare: "1.28.10-1.fc45" must beat "1.28.9-1.fc44" (libsolv
    // cache fossils carry older-release builds; string compare picked them
    // as the "available" target and the Updates page offered downgrades)
    QString available;
    QString availableSource;
    QString availablePackageData;
    bool foundAvailableCandidate = false;
    Catalog::UpdateKind kind = Catalog::UpdateKind::None;
    for (const Catalog::Version &v : a.versions) {
        if (a.kind == Catalog::ArtifactKind::PackageKit
            && v.sourceId == QLatin1String("appstream"))
            continue; // release announcements are not actionable PackageKit IDs
        const int candidateOrder = available.isEmpty()
            ? 1 : Catalog::compareVersions(v.version, available);
        if (candidateOrder > 0
            || (candidateOrder == 0
                && (v.sourceId < availableSource
                    || (v.sourceId == availableSource
                        && v.packageData < availablePackageData)))) {
            available = v.version;
            availableSource = v.sourceId;
            availablePackageData = v.packageData;
            foundAvailableCandidate = true;
        }
        if (!installed.isEmpty()
            && Catalog::compareVersions(v.version, installed) > 0
            && (kind == Catalog::UpdateKind::None
                || v.updateKind == Catalog::UpdateKind::Security))
            kind = v.updateKind;
    }

    switch (role) {
    case ArtifactIdRole: return a.id;
    case KindRole: return QVariant::fromValue(a.kind);
    case KindLabelRole: return a.kind == Catalog::ArtifactKind::PackageKit
            ? QStringLiteral("System package") : QStringLiteral("Flatpak");
    case SourceIdRole:
        return a.kind == Catalog::ArtifactKind::PackageKit
            ? (foundAvailableCandidate ? availableSource : a.repoId) : a.remote;
    case PackageDataRole: return availablePackageData;
    case SourceOriginRole:
        return originLabelForSourceId(a.kind == Catalog::ArtifactKind::PackageKit
                                          ? (foundAvailableCandidate ? availableSource : a.repoId)
                                          : a.remote);
    case BranchRole: return a.branch;
    case InstalledVersionRole: return installed;
    case AvailableVersionRole: return available;
    case UpdateKindRole: return QVariant::fromValue(kind);
    }
    return {};
}

QHash<int, QByteArray> ArtifactsSubModel::roleNames() const
{
    return {
        {ArtifactIdRole, "artifactId"},
        {KindRole, "kind"},
        {KindLabelRole, "kindLabel"},
        {SourceIdRole, "sourceId"},
        {SourceOriginRole, "sourceOrigin"},
        {PackageDataRole, "packageData"},
        {BranchRole, "branch"},
        {InstalledVersionRole, "installedVersion"},
        {AvailableVersionRole, "availableVersion"},
        {UpdateKindRole, "updateKind"},
    };
}

// --------------------------------------------------- InstallationsSubModel

InstallationsSubModel::InstallationsSubModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

void InstallationsSubModel::reset(const QVector<Catalog::Installation> &installations)
{
    beginResetModel();
    m_installations = installations;
    endResetModel();
}

int InstallationsSubModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_installations.size();
}

QVariant InstallationsSubModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Catalog::Installation &inst = m_installations.at(index.row());
    switch (role) {
    case ArtifactKeyRole: return inst.artifactKey;
    case KindLabelRole: return inst.kind == Catalog::ArtifactKind::PackageKit
            ? QStringLiteral("System package") : QStringLiteral("Flatpak");
    case ScopeRole: return QVariant::fromValue(inst.scope);
    case ScopeLabelRole: return inst.scope == Catalog::Scope::System
            ? QStringLiteral("System")
            : QStringLiteral("User");
    case InstalledVersionRole: return inst.installedVersion;
    }
    return {};
}

QHash<int, QByteArray> InstallationsSubModel::roleNames() const
{
    return {
        {ArtifactKeyRole, "artifactKey"},
        {KindLabelRole, "kindLabel"},
        {ScopeRole, "scope"},
        {ScopeLabelRole, "scopeLabel"},
        {InstalledVersionRole, "installedVersion"},
    };
}

// ------------------------------------------------------------ CatalogModel

CatalogModel::CatalogModel(QObject *parent)
    : QAbstractListModel(parent)
{
    // Shared fixture store: every QML/C++ instance sees the same catalog.
    setStore(sharedFixtureStore());
}

Catalog::CatalogStore *CatalogModel::sharedFixtureStore()
{
    static Catalog::CatalogStore *shared = nullptr;
    if (!shared) {
        shared = new Catalog::CatalogStore();
        loadFixtureCatalog(shared);
    }
    return shared;
}

CatalogModel::~CatalogModel()
{
    if (m_store)
        m_store->disconnect(this);
    qDeleteAll(m_artifactsSubModels);
    qDeleteAll(m_installationsSubModels);
}

Catalog::CatalogStore *CatalogModel::store() const
{
    return m_store;
}

void CatalogModel::setStore(Catalog::CatalogStore *store)
{
    if (m_store == store)
        return;
    if (m_store)
        m_store->disconnect(this);

    m_store = store;
    qDeleteAll(m_artifactsSubModels);
    m_artifactsSubModels.clear();
    qDeleteAll(m_installationsSubModels);
    m_installationsSubModels.clear();

    beginResetModel();
    m_rowIds.clear();
    if (m_store) {
        for (const Catalog::AppIdentity &ai : m_store->identities())
            m_rowIds.append(ai.id);
        connect(m_store, &Catalog::CatalogStore::identityAdded,
                this, &CatalogModel::onIdentityAdded);
        connect(m_store, &Catalog::CatalogStore::identityRemoved,
                this, &CatalogModel::onIdentityRemoved);
        connect(m_store, &Catalog::CatalogStore::identityChanged,
                this, &CatalogModel::onIdentityChanged);
        connect(m_store, &Catalog::CatalogStore::identityArtifactsChanged,
                this, &CatalogModel::onIdentityArtifactsChanged);
        connect(m_store, &Catalog::CatalogStore::identityInstallationsChanged,
                this, &CatalogModel::onIdentityInstallationsChanged);
        connect(m_store, &Catalog::CatalogStore::catalogReloaded,
                this, &CatalogModel::onCatalogReloaded);
    }
    endResetModel();
    Q_EMIT storeChanged();
    Q_EMIT countChanged();
}

CatalogModel::Section CatalogModel::section() const
{
    return m_section;
}

void CatalogModel::setSection(Section section)
{
    if (m_section == section)
        return;
    m_section = section;
    Q_EMIT sectionChanged();
}

int CatalogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rowIds.size();
}

const Catalog::AppIdentity *CatalogModel::identityAt(int row) const
{
    if (row < 0 || row >= m_rowIds.size() || !m_store)
        return nullptr;
    return m_store->identity(m_rowIds.at(row));
}

QVariantMap CatalogModel::identityFields(int row) const
{
    QVariantMap m;
    const QModelIndex idx = index(row, 0);
    if (!checkIndex(idx, CheckIndexOption::IndexIsValid))
        return m;
    m.insert(QStringLiteral("identityId"), data(idx, IdentityIdRole));
    m.insert(QStringLiteral("name"), data(idx, NameRole));
    m.insert(QStringLiteral("summary"), data(idx, SummaryRole));
    m.insert(QStringLiteral("origin"), data(idx, SourceOriginRole));
    m.insert(QStringLiteral("note"), data(idx, MetadataNoteRole));
    m.insert(QStringLiteral("description"), data(idx, DescriptionRole));
    m.insert(QStringLiteral("license"), data(idx, ProjectLicenseRole));
    m.insert(QStringLiteral("homepage"), data(idx, HomepageUrlRole));
    m.insert(QStringLiteral("iconText"), data(idx, IconTextRole));
    m.insert(QStringLiteral("iconColor"), data(idx, IconColorRole));
    m.insert(QStringLiteral("artifacts"), data(idx, ArtifactsRole));
    return m;
}

QVariantList CatalogModel::identityFieldsForIds(const QVariantList &ids,
                                                   const QString &category,
                                                   int limit) const
{
    QVariantList result;
    QSet<int> seenRows;
    for (const QVariant &entry : ids) {
        const int row = rowForIdentityId(entry.toString());
        if (row < 0 || seenRows.contains(row))
            continue;
        const Catalog::AppIdentity *identity = identityAt(row);
        if (!identity || (!category.isEmpty() && !identity->categories.contains(category)))
            continue;
        seenRows.insert(row);
        result.append(identityFields(row));
        if (limit > 0 && result.size() >= limit)
            break;
    }
    return result;
}

int CatalogModel::rowForIdentityId(const QString &id) const
{
    if (!m_store)
        return -1;
    const QStringList candidates = {
        id,
        id + QStringLiteral(".desktop"),
        id.endsWith(QStringLiteral(".desktop"))
            ? id.left(id.size() - QStringLiteral(".desktop").size())
            : QString(),
    };
    for (const QString &candidate : candidates) {
        if (candidate.isEmpty())
            continue;
        const int row = m_rowIds.indexOf(candidate);
        if (row >= 0 && m_store->identity(m_rowIds.at(row)))
            return row;
    }
    // ODRS keys and AppStream IDs are inconsistently cased between sources
    // (e.g. org.mozilla.Firefox vs org.mozilla.firefox.desktop).
    const QStringList foldedCandidates = {
        id.toCaseFolded(),
        (id + QStringLiteral(".desktop")).toCaseFolded(),
        id.endsWith(QStringLiteral(".desktop"), Qt::CaseInsensitive)
            ? id.left(id.size() - QStringLiteral(".desktop").size()).toCaseFolded()
            : QString(),
    };
    for (int row = 0; row < m_rowIds.size(); ++row) {
        if (foldedCandidates.contains(m_rowIds.at(row).toCaseFolded())
            && m_store->identity(m_rowIds.at(row)))
            return row;
    }
    return -1;
}

QString CatalogModel::originLabelFor(const Catalog::Artifact &artifact) const
{
    return originLabelForSourceId(artifact.kind == Catalog::ArtifactKind::PackageKit
                                      ? artifact.repoId : artifact.remote);
}

CatalogModel::Status CatalogModel::derivedStatus(const Catalog::AppIdentity &identity)
{
    if (identity.hasUpdate())
        return Status::UpdateAvailable;
    if (identity.hasInstallation())
        return Status::IsInstalled;
    for (const Catalog::Artifact &a : identity.artifacts)
        if (!a.versions.isEmpty())
            return Status::Available;
    return Status::Unknown;
}

Catalog::UpdateKind CatalogModel::derivedUpdateKind(const Catalog::AppIdentity &identity)
{
    // Security beats everything; otherwise the newest update's kind wins.
    Catalog::UpdateKind result = Catalog::UpdateKind::None;
    QString newest;
    for (const Catalog::Artifact &a : identity.artifacts) {
        for (const Catalog::Version &v : a.versions) {
            bool isInstalledArtifact = false;
            for (const Catalog::Installation &inst : identity.installations)
                if (inst.artifactKey == a.id)
                    isInstalledArtifact = true;
            if (!isInstalledArtifact || v.version <= newest)
                continue;
            newest = v.version;
            if (v.updateKind != Catalog::UpdateKind::None)
                result = v.updateKind;
        }
    }
    for (const Catalog::Artifact &a : identity.artifacts) {
        for (const Catalog::Version &v : a.versions) {
            if (v.updateKind == Catalog::UpdateKind::Security) {
                bool isInstalledArtifact = false;
                for (const Catalog::Installation &inst : identity.installations)
                    if (inst.artifactKey == a.id)
                        isInstalledArtifact = true;
                if (isInstalledArtifact)
                    return Catalog::UpdateKind::Security;
            }
        }
    }
    return result;
}

QString CatalogModel::canonicalSourceLabel(const Catalog::AppIdentity &identity)
{
    // D1: canonical presentation, deterministic. Single artifact: its origin;
    // several: a neutral multi-source label (no source priority ordering).
    if (identity.artifacts.isEmpty())
        return {};
    QString first;
    bool haveFirst = false;
    for (const Catalog::Artifact &a : identity.artifacts) {
        const QString label = originLabelForSourceId(a.kind == Catalog::ArtifactKind::PackageKit
                                                         ? a.repoId : a.remote);
        if (!haveFirst) {
            first = label;
            haveFirst = true;
        } else if (label != first) {
            return QStringLiteral("Multiple sources");
        }
    }
    return first;
}

QVariant CatalogModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Catalog::AppIdentity *ai = identityAt(index.row());
    if (!ai)
        return {};

    const Status status = derivedStatus(*ai);
    QString installedVersion, availableVersion;
    // EVR compare — string compare picked libsolv cache fossils (e.g.
    // "1.28.9-1.fc44" over "1.28.10-1.fc45") as the update target
    for (const Catalog::Installation &inst : ai->installations)
        if (installedVersion.isEmpty()
            || Catalog::compareVersions(inst.installedVersion, installedVersion) > 0)
            installedVersion = inst.installedVersion;
    for (const Catalog::Artifact &a : ai->artifacts)
        for (const Catalog::Version &v : a.versions)
            if (availableVersion.isEmpty()
                || Catalog::compareVersions(v.version, availableVersion) > 0)
                availableVersion = v.version;

    // §7: installed but NOT updateable while the installed artifact has
    // candidates that are all older — the repository metadata is stale for
    // this package, not the installation
    QString metadataNote;
    if (status == Status::IsInstalled) {
        bool hasCandidates = false;
        bool newerCandidate = false;
        for (const Catalog::Artifact &a : ai->artifacts) {
            bool isInstalledArtifact = false;
            for (const Catalog::Installation &inst : ai->installations)
                if (inst.artifactKey == a.id)
                    isInstalledArtifact = true;
            if (!isInstalledArtifact)
                continue;
            for (const Catalog::Version &v : a.versions) {
                if (v.version.isEmpty())
                    continue;
                hasCandidates = true;
                if (Catalog::isUpdateCandidate(installedVersion, v.version))
                    newerCandidate = true;
            }
        }
        if (hasCandidates && !newerCandidate)
            metadataNote = QStringLiteral("Installed version is newer than repository metadata");
    }

    switch (role) {
    case IdRole:
    case IdentityIdRole: return ai->id;
    case IdentityQualityRole: return QVariant::fromValue(ai->quality);
    case AppstreamCoveredRole: return ai->appstreamCovered;
    case NameRole: return ai->name;
    case SummaryRole:
        // weak identities carry no metadata (plan §7 fallback)
        return ai->summary.isEmpty() ? QStringLiteral("No description available")
                                     : ai->summary;
    case IconTextRole: return ai->name.left(2).toUpper();
    case IconColorRole: return iconColorFor(ai->name);
    case StatusRole: return QVariant::fromValue(status);
    case ArtifactIdRole: return ai->artifacts.isEmpty() ? QString() : ai->artifacts.first().id;
    case SourceIdRole:
        return ai->artifacts.isEmpty()
            ? QString()
            : (ai->artifacts.first().kind == Catalog::ArtifactKind::PackageKit
                   ? ai->artifacts.first().repoId
                   : ai->artifacts.first().remote);
    case SourceOriginRole:
    case CanonicalSourceLabelRole: return canonicalSourceLabel(*ai);
    case InstalledVersionRole: return installedVersion;
    case AvailableVersionRole: return availableVersion;
    case MetadataNoteRole: return metadataNote;
    case DescriptionRole: return ai->description;
    case ProjectLicenseRole: return ai->projectLicense;
    case HomepageUrlRole: return ai->homepageUrl;
    case UpdateKindRole: return QVariant::fromValue(derivedUpdateKind(*ai));
    case UpdateKindsRole: {
        QVariantList kinds;
        for (const Catalog::Artifact &a : ai->artifacts)
            for (const Catalog::Version &v : a.versions)
                if (v.updateKind != Catalog::UpdateKind::None)
                    if (!kinds.contains(QVariant::fromValue(v.updateKind)))
                        kinds.append(QVariant::fromValue(v.updateKind));
        return kinds;
    }
    case CategoryRole: return ai->categories.isEmpty() ? QString() : ai->categories.first();
    case CategoriesRole: return ai->categories;
    case AmbiguousCountRole: return ai->artifacts.size();
    case SectionRole: return QVariant::fromValue(m_section);
    case InstallDateRole: {
        qint64 latest = 0;
        for (const Catalog::Installation &inst : ai->installations)
            latest = qMax(latest, inst.installedAt);
        return latest;
    }
    case SizeRole: {
        // installed size first (sum over distinct artifacts); fall back to
        // the largest available artifact size so Available rows still sort
        qint64 total = 0, fallback = 0;
        for (const Catalog::Installation &inst : ai->installations)
            total += inst.sizeBytes;
        if (total > 0)
            return total;
        for (const Catalog::Artifact &a : ai->artifacts)
            fallback = qMax(fallback, a.sizeBytes);
        return fallback;
    }
    case ArtifactsRole:
        return QVariant::fromValue<QObject *>(const_cast<CatalogModel *>(this)->artifactsSubModel(index.row()));
    case InstallationsRole:
        return QVariant::fromValue<QObject *>(const_cast<CatalogModel *>(this)->installationsSubModel(index.row()));
    }
    return {};
}

QHash<int, QByteArray> CatalogModel::roleNames() const
{
    return {
        {IdRole, "id"},
        {IdentityIdRole, "identityId"},
        {IdentityQualityRole, "identityQuality"},
        {AppstreamCoveredRole, "appstreamCovered"},
        {NameRole, "name"},
        {SummaryRole, "summary"},
        {IconTextRole, "iconText"},
        {IconColorRole, "iconColor"},
        {StatusRole, "status"},
        {ArtifactIdRole, "artifactId"},
        {SourceIdRole, "sourceId"},
        {SourceOriginRole, "sourceOrigin"},
        {CanonicalSourceLabelRole, "canonicalSourceLabel"},
        {InstalledVersionRole, "installedVersion"},
        {AvailableVersionRole, "availableVersion"},
        {UpdateKindRole, "updateKind"},
        {UpdateKindsRole, "updateKinds"},
        {MetadataNoteRole, "metadataNote"},
        {DescriptionRole, "description"},
        {ProjectLicenseRole, "projectLicense"},
        {HomepageUrlRole, "homepageUrl"},
        {CategoryRole, "category"},
        {CategoriesRole, "categories"},
        {AmbiguousCountRole, "ambiguousCount"},
        {SectionRole, "section"},
        {ArtifactsRole, "artifacts"},
        {InstallationsRole, "installations"},
        {InstallDateRole, "installDate"},
        {SizeRole, "sizeBytes"},
    };
}

ArtifactsSubModel *CatalogModel::artifactsSubModel(int row)
{
    const QString id = m_rowIds.at(row);
    auto it = m_artifactsSubModels.constFind(id);
    if (it == m_artifactsSubModels.constEnd()) {
        // stable object ownership: created lazily, updated in place, deleted
        // only when the row/identity goes away (plan §6.2)
        auto *sub = new ArtifactsSubModel(this);
        const Catalog::AppIdentity *ai = identityAt(row);
        if (ai)
            sub->reset(ai->artifacts, ai->installations);
        m_artifactsSubModels.insert(id, sub);
        return sub;
    }
    return it.value();
}

InstallationsSubModel *CatalogModel::installationsSubModel(int row)
{
    const QString id = m_rowIds.at(row);
    auto it = m_installationsSubModels.constFind(id);
    if (it == m_installationsSubModels.constEnd()) {
        auto *sub = new InstallationsSubModel(this);
        const Catalog::AppIdentity *ai = identityAt(row);
        if (ai)
            sub->reset(ai->installations);
        m_installationsSubModels.insert(id, sub);
        return sub;
    }
    return it.value();
}

// ------------------------------------------------- store record translation

// bulk swap finished: rebuild row list in ONE reset instead of thousands
// of per-row inserts (M2: first populate must not freeze the GUI thread)
void CatalogModel::onCatalogReloaded()
{
    // only the first bulk populate needs a reset; granular refreshes were
    // already applied row-by-row (D2: anchors survive refreshes)
    if (!m_store || m_store->count() == 0 || !m_rowIds.isEmpty())
        return;
    beginResetModel();
    m_rowIds.clear();
    for (const Catalog::AppIdentity &ai : m_store->identities())
        m_rowIds.append(ai.id);
    endResetModel();
    Q_EMIT countChanged();
}

void CatalogModel::onIdentityAdded(const QString &id)
{
    if (!m_store || m_store->bulkUpdating())
        return;
    const int row = m_rowIds.size();
    beginInsertRows({}, row, row);
    m_rowIds.append(id);
    endInsertRows();
    Q_EMIT countChanged();
}

void CatalogModel::onIdentityRemoved(const QString &id)
{
    if (m_store && m_store->bulkUpdating())
        return;
    const int row = m_rowIds.indexOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_rowIds.removeAt(row);
    endRemoveRows();
    Q_EMIT countChanged();
    delete m_artifactsSubModels.take(id);
    delete m_installationsSubModels.take(id);
}

void CatalogModel::onIdentityChanged(const QString &id)
{
    if (m_store && m_store->bulkUpdating())
        return;
    const int row = m_rowIds.indexOf(id);
    if (row < 0)
        return;
    Q_EMIT dataChanged(index(row), index(row));
}

void CatalogModel::onIdentityArtifactsChanged(const QString &id)
{
    if (m_store && m_store->bulkUpdating())
        return;
    const int row = m_rowIds.indexOf(id);
    if (row < 0)
        return;
    const Catalog::AppIdentity *ai = identityAt(row);
    // in-place update of the SAME submodel object (plan §6.2)
    artifactsSubModel(row)->reset(ai->artifacts, ai->installations);
    Q_EMIT dataChanged(index(row), index(row));
}

void CatalogModel::onIdentityInstallationsChanged(const QString &id)
{
    if (m_store && m_store->bulkUpdating())
        return;
    const int row = m_rowIds.indexOf(id);
    if (row < 0)
        return;
    const Catalog::AppIdentity *ai = identityAt(row);
    installationsSubModel(row)->reset(ai->installations);
    artifactsSubModel(row)->reset(ai->artifacts, ai->installations);
    Q_EMIT dataChanged(index(row), index(row));
}

// --------------------------------------------------------- fixture catalog

void CatalogModel::loadFixtureCatalog(Catalog::CatalogStore *store)
{
    auto version = [](const QString &v, const QString &source,
                      Catalog::UpdateKind kind = Catalog::UpdateKind::None) {
        Catalog::Version ver;
        ver.version = v;
        ver.sourceId = source;
        ver.updateKind = kind;
        return ver;
    };
    auto rpm = [&](const QString &pkg, const QString &arch, const QString &repo,
                   const QVector<Catalog::Version> &versions) {
        Catalog::Artifact a;
        a.kind = Catalog::ArtifactKind::PackageKit;
        a.pkgName = pkg;
        a.arch = arch;
        a.repoId = repo;
        a.id = QStringLiteral("package:%1:%2").arg(pkg, arch);
        a.versions = versions;
        return a;
    };
    auto flatpak = [&](const QString &remote, const QString &ref, const QString &branch,
                       const QVector<Catalog::Version> &versions) {
        Catalog::Artifact a;
        a.kind = Catalog::ArtifactKind::Flatpak;
        a.remote = remote;
        a.ref = QStringLiteral("app/%1/x86_64/%2").arg(ref, branch);
        a.branch = branch;
        a.id = QStringLiteral("flatpak:%1:app/%2/x86_64/%3").arg(remote, ref, branch);
        a.versions = versions;
        return a;
    };
    auto inst = [](Catalog::ArtifactKind kind, const QString &artifactKey, Catalog::Scope scope,
                   const QString &v) {
        Catalog::Installation i;
        i.kind = kind;
        i.artifactKey = artifactKey;
        i.scope = scope;
        i.installedVersion = v;
        return i;
    };
    auto ident = [](const QString &id, const QString &name, const QString &summary,
                    const QString &category) {
        Catalog::AppIdentity ai;
        ai.id = id;
        ai.quality = Catalog::IdentityQuality::Strong;
        ai.name = name;
        ai.summary = summary;
        ai.appstreamCovered = true;
        ai.categories.append(category);
        return ai;
    };

    // Firefox: TWO artifacts (RPM installed, Flatpak available), ONE identity.
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("org.mozilla.firefox.desktop"),
                                        QStringLiteral("Firefox"),
                                        QStringLiteral("Fast, privacy-conscious web browser"),
                                        QStringLiteral("Network"));
        const QString rpmId = QStringLiteral("package:firefox:x86_64");
        const QString fpId = QStringLiteral("flatpak:flathub:app/org.mozilla.firefox/x86_64/stable");
        ai.artifacts.append(rpm(QStringLiteral("firefox"), QStringLiteral("x86_64"),
                                QStringLiteral("fedora"),
                                {version(QStringLiteral("148.0"), QStringLiteral("fedora"))}));
        ai.artifacts.append(flatpak(QStringLiteral("flathub"),
                                    QStringLiteral("org.mozilla.firefox"),
                                    QStringLiteral("stable"),
                                    {version(QStringLiteral("148.0.2"), QStringLiteral("flathub"))}));
        ai.installations.append(
            inst(Catalog::ArtifactKind::Rpm, rpmId, Catalog::Scope::System, QStringLiteral("148.0")));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("org.libreoffice.LibreOffice.desktop"),
                                        QStringLiteral("LibreOffice"),
                                        QStringLiteral("Full-featured office suite"),
                                        QStringLiteral("Office"));
        const QString rpmId = QStringLiteral("package:libreoffice-core:x86_64");
        ai.artifacts.append(rpm(QStringLiteral("libreoffice-core"), QStringLiteral("x86_64"),
                                QStringLiteral("fedora"),
                                {version(QStringLiteral("25.8.3"), QStringLiteral("fedora"))}));
        ai.installations.append(inst(Catalog::ArtifactKind::Rpm, rpmId, Catalog::Scope::System,
                                     QStringLiteral("25.8.3")));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("org.videolan.VLC.desktop"),
                                        QStringLiteral("VLC"),
                                        QStringLiteral("Plays most multimedia files"),
                                        QStringLiteral("AudioVideo"));
        const QString rpmId = QStringLiteral("package:vlc:x86_64");
        ai.artifacts.append(rpm(QStringLiteral("vlc"), QStringLiteral("x86_64"),
                                QStringLiteral("rpmfusion"),
                                {version(QStringLiteral("3.0.23"), QStringLiteral("rpmfusion"),
                                         Catalog::UpdateKind::Security)}));
        ai.installations.append(inst(Catalog::ArtifactKind::Rpm, rpmId, Catalog::Scope::System,
                                     QStringLiteral("3.0.22")));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("htop.desktop"),
                                        QStringLiteral("htop"),
                                        QStringLiteral("Interactive process viewer"),
                                        QStringLiteral("Utility"));
        const QString rpmId = QStringLiteral("package:htop:x86_64");
        ai.artifacts.append(rpm(QStringLiteral("htop"), QStringLiteral("x86_64"),
                                QStringLiteral("fedora"),
                                {version(QStringLiteral("3.4.0"), QStringLiteral("fedora"))}));
        ai.installations.append(inst(Catalog::ArtifactKind::Rpm, rpmId, Catalog::Scope::System,
                                     QStringLiteral("3.4.0")));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("net.supertuxkart.SuperTuxKart.desktop"),
                                        QStringLiteral("SuperTuxKart"),
                                        QStringLiteral("Open-source kart racing game"),
                                        QStringLiteral("Game"));
        ai.artifacts.append(rpm(QStringLiteral("supertuxkart"), QStringLiteral("x86_64"),
                                QStringLiteral("fedora"),
                                {version(QStringLiteral("1.5.0"), QStringLiteral("fedora"))}));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("org.strawberrymusicplayer.Strawberry.desktop"),
                                        QStringLiteral("Strawberry"),
                                        QStringLiteral("Music player and collection organizer"),
                                        QStringLiteral("AudioVideo"));
        ai.artifacts.append(rpm(QStringLiteral("strawberry"), QStringLiteral("x86_64"),
                                QStringLiteral("fedora"),
                                {version(QStringLiteral("1.2.13"), QStringLiteral("fedora"))}));
        store->addOrUpdateIdentity(ai);
    }
    // Kdenlive: Flatpak (installed + update) AND RPM candidate — ONE identity.
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("org.kde.kdenlive.desktop"),
                                        QStringLiteral("Kdenlive"),
                                        QStringLiteral("Video editor"),
                                        QStringLiteral("AudioVideo"));
        const QString fpId = QStringLiteral("flatpak:flathub:app/org.kde.kdenlive/x86_64/stable");
        ai.artifacts.append(flatpak(QStringLiteral("flathub"),
                                    QStringLiteral("org.kde.kdenlive"),
                                    QStringLiteral("stable"),
                                    {version(QStringLiteral("25.08.0"), QStringLiteral("flathub"),
                                             Catalog::UpdateKind::Stable)}));
        ai.artifacts.append(rpm(QStringLiteral("kdenlive"), QStringLiteral("x86_64"),
                                QStringLiteral("fedora"),
                                {version(QStringLiteral("25.08.0"), QStringLiteral("fedora"))}));
        ai.installations.append(inst(Catalog::ArtifactKind::Flatpak, fpId, Catalog::Scope::System,
                                     QStringLiteral("25.04.2")));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("org.blender.Blender.desktop"),
                                        QStringLiteral("Blender"),
                                        QStringLiteral("3D modelling and animation suite"),
                                        QStringLiteral("Graphics"));
        ai.artifacts.append(flatpak(QStringLiteral("flathub"),
                                    QStringLiteral("org.blender.Blender"),
                                    QStringLiteral("stable"),
                                    {version(QStringLiteral("4.5.0"), QStringLiteral("flathub"))}));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("com.obsproject.Studio.desktop"),
                                        QStringLiteral("OBS Studio"),
                                        QStringLiteral("Screen recording and live streaming"),
                                        QStringLiteral("AudioVideo"));
        ai.artifacts.append(flatpak(QStringLiteral("flathub"),
                                    QStringLiteral("com.obsproject.Studio"),
                                    QStringLiteral("stable"),
                                    {version(QStringLiteral("32.0.1"), QStringLiteral("flathub"))}));
        store->addOrUpdateIdentity(ai);
    }
    {
        Catalog::AppIdentity ai = ident(QStringLiteral("org.keepassxc.KeePassXC.desktop"),
                                        QStringLiteral("KeePassXC"),
                                        QStringLiteral("Password manager"),
                                        QStringLiteral("Utility"));
        const QString fpId = QStringLiteral("flatpak:flathub:app/org.keepassxc.KeePassXC/x86_64/stable");
        ai.artifacts.append(flatpak(QStringLiteral("flathub"),
                                    QStringLiteral("org.keepassxc.KeePassXC"),
                                    QStringLiteral("stable"),
                                    {}));
        ai.installations.append(inst(Catalog::ArtifactKind::Flatpak, fpId, Catalog::Scope::System,
                                     QStringLiteral("2.7.10")));
        store->addOrUpdateIdentity(ai);
    }
}

// --------------------------------------------------------------------- filter

CatalogFilterModel::CatalogFilterModel(QObject *parent)
    : QSortFilterProxyModel(parent)
    , m_searchTimer(new QTimer(this))
{
    // Search stays debounced (250 ms) before hitting the filter model
    // (plan §6.5): incoming keystrokes coalesce into one invalidation.
    m_searchTimer->setSingleShot(true);
    m_searchTimer->setInterval(250);
    connect(m_searchTimer, &QTimer::timeout, this, &CatalogFilterModel::applyPendingSearch);

    // desktop-Discover parity: default listing order is alphabetical by
    // name (case-insensitive); SortBar can switch mode/direction at runtime
    setSortRole(CatalogModel::Roles::NameRole);
    setSortCaseSensitivity(Qt::CaseInsensitive);
    sort(0, Qt::AscendingOrder);

    // The count Q_PROPERTY's NOTIFY is manual: QSortFilterProxyModel only
    // emits countChanged from our own setters, so source-model resets,
    // re-filtering and re-sorts (catalog build landing AFTER page creation)
    // left every QML binding on count frozen at its creation-time value —
    // the Updates page's "Update selected" button could never appear.
    // Structural changes arrive as QAIM signals (begin/endInsertRows etc.),
    // so forwarding them keeps count honest.
    connect(this, &QAbstractItemModel::modelReset, this, &CatalogFilterModel::countChanged);
    connect(this, &QAbstractItemModel::rowsInserted, this, &CatalogFilterModel::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &CatalogFilterModel::countChanged);
    connect(this, &QAbstractItemModel::layoutChanged, this, &CatalogFilterModel::countChanged);
}

void CatalogFilterModel::applyPendingSearch()
{
    if (m_pendingSearch == m_searchText)
        return;
    m_searchText = m_pendingSearch;
    invalidateFilter();
    Q_EMIT searchTextChanged();
    Q_EMIT countChanged();
}

CatalogModel *CatalogFilterModel::source() const
{
    return m_source;
}

void CatalogFilterModel::setSource(CatalogModel *source)
{
    if (m_source == source)
        return;
    if (m_sourceCountConnection)
        disconnect(m_sourceCountConnection);
    m_source = source;
    setSourceModel(source);
    if (m_source) {
        m_sourceCountConnection = connect(
            m_source, &CatalogModel::countChanged, this,
            [this]() { Q_EMIT countChanged(); });
    }
    Q_EMIT sourceChanged();
}

CatalogModel::Section CatalogFilterModel::section() const
{
    return m_section;
}

void CatalogFilterModel::setSection(CatalogModel::Section section)
{
    if (m_section == section)
        return;
    m_section = section;
    invalidateFilter();
    Q_EMIT sectionChanged();
    Q_EMIT countChanged();
}

const QString &CatalogFilterModel::searchText() const
{
    return m_searchText;
}

void CatalogFilterModel::setSearchText(const QString &text)
{
    if (m_pendingSearch == text)
        return;
    m_pendingSearch = text;
    m_searchTimer->start(); // coalesced; applied by applyPendingSearch()
}

const QString &CatalogFilterModel::category() const
{
    return m_category;
}

void CatalogFilterModel::setCategory(const QString &category)
{
    if (m_category == category)
        return;
    m_category = category;
    invalidateFilter();
    Q_EMIT categoryChanged();
    Q_EMIT countChanged();
}

QStringList CatalogFilterModel::identityIds() const
{
    return m_identityIds;
}

void CatalogFilterModel::setIdentityIds(const QStringList &identityIds)
{
    if (m_identityIds == identityIds)
        return;
    m_identityIds = identityIds;
    invalidateFilter();
    Q_EMIT identityIdsChanged();
    Q_EMIT countChanged();
}

const QString &CatalogFilterModel::sourceId() const
{
    return m_sourceId;
}

void CatalogFilterModel::setSourceId(const QString &sourceId)
{
    if (m_sourceId == sourceId)
        return;
    m_sourceId = sourceId;
    invalidateFilter();
    Q_EMIT sourceIdChanged();
    Q_EMIT countChanged();
}

QVariant CatalogFilterModel::data(const QModelIndex &index, int role) const
{
    if (role == PresentationStatusRole && m_source) {
        const QModelIndex src = mapToSource(index);
        const Catalog::AppIdentity *ai = m_source->identityAt(src.row());
        if (!ai)
            return {};
        const CatalogModel::Status status = CatalogModel::derivedStatus(*ai);
        // Section-context presentation (plan §6.4). Sections whose membership
        // already implies the state collapse their display state:
        switch (m_section) {
        case CatalogModel::Section::Updates:
            return QVariant::fromValue(CatalogModel::Status::UpdateAvailable);
        case CatalogModel::Section::Installed:
            return QVariant::fromValue(CatalogModel::Status::IsInstalled);
        default:
            return QVariant::fromValue(status);
        }
    }
    return QSortFilterProxyModel::data(index, role);
}

QHash<int, QByteArray> CatalogFilterModel::roleNames() const
{
    auto roles = QSortFilterProxyModel::roleNames();
    roles.insert(PresentationStatusRole, "presentationStatus");
    return roles;
}

bool CatalogFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    if (sourceRow == 0)
    if (!m_source)
        return false;
    const QModelIndex idx = m_source->index(sourceRow, 0, sourceParent);
    const Catalog::AppIdentity *ai = m_source->identityAt(sourceRow);
    if (!ai)
        return false;

    if (!m_identityIds.isEmpty()) {
        bool identityMatched = false;
        for (const QString &identityId : m_identityIds) {
            if (m_source->rowForIdentityId(identityId) == sourceRow) {
                identityMatched = true;
                break;
            }
        }
        if (!identityMatched)
            return false;
    }

    // Identity-level section predicates (plan §6.4). Home/Discover/Installed
    // list APPLICATIONS — identities with AppStream coverage (incl.
    // metadata-only available apps) or Flatpak artifacts.
    // CHANGEABLE DEFAULT — confirmed: desktop-Discover parity (user
    // directive): weak rpm-only system packages appear in no browsable
    // listing; they stay reachable via search-on-name at the detail level.
    const CatalogModel::Status status = CatalogModel::derivedStatus(*ai);
    switch (m_section) {
    case CatalogModel::Section::Home:
    case CatalogModel::Section::Discover:
    case CatalogModel::Section::Installed:
        // Applications only — desktop-Discover parity (user directive):
        // appstream coverage or a Flatpak artifact lists an identity;
        // weak rpm-only system packages (kernels, libraries, fonts) stay
        // out of every browsable listing.
        if (!ai->appstreamCovered && !ai->hasFlatpakArtifact())
            return false;
        if (m_section != CatalogModel::Section::Installed)
            break;
        // Installed additionally requires an actual installation (an
        // update-bearing identity is also listed — update refines installed)
        if (status != CatalogModel::Status::IsInstalled
            && status != CatalogModel::Status::UpdateAvailable)
            return false;
        break;
    case CatalogModel::Section::Updates:
        // hasUpdate() only counts installable repo candidates now, so the
        // status check alone is the membership predicate
        if (status != CatalogModel::Status::UpdateAvailable)
            return false;
        break;
    case CatalogModel::Section::Sources:
        return false; // sources are listed by SourceModel, not the catalog
    }

    // Source filter: any artifact in that source keeps the identity listed
    // (never fragments a listing — audit Q2)
    if (!m_sourceId.isEmpty() && !ai->inSource(m_sourceId))
        return false;

    if (!m_searchText.isEmpty()) {
        const QString name = idx.data(CatalogModel::NameRole).toString();
        const QString summary = idx.data(CatalogModel::SummaryRole).toString();
        bool matches = name.contains(m_searchText, Qt::CaseInsensitive)
            || summary.contains(m_searchText, Qt::CaseInsensitive);
        // package-name/ref search (plan §3.3)
        if (!matches) {
            for (const Catalog::Artifact &a : ai->artifacts) {
                if (a.pkgName.contains(m_searchText, Qt::CaseInsensitive)
                    || a.ref.contains(m_searchText, Qt::CaseInsensitive)) {
                    matches = true;
                    break;
                }
            }
        }
        if (!matches)
            return false;
    }
    if (m_category != QStringLiteral("All") && !m_category.isEmpty()) {
        if (!ai->categories.contains(m_category))
            return false;
    }
    return true;
}

CatalogFilterModel::SortMode CatalogFilterModel::sortMode() const
{
    return m_sortMode;
}

void CatalogFilterModel::setSortMode(CatalogFilterModel::SortMode mode)
{
    if (mode == m_sortMode)
        return;
    m_sortMode = mode;
    Q_EMIT sortModeChanged();
    applySortMode();
}

bool CatalogFilterModel::sortAscending() const
{
    return m_sortAscending;
}

void CatalogFilterModel::setSortAscending(bool ascending)
{
    if (ascending == m_sortAscending)
        return;
    m_sortAscending = ascending;
    Q_EMIT sortAscendingChanged();
    applySortMode();
}

void CatalogFilterModel::applySortMode()
{
    // lessThan() decides ordering per mode; sort() re-runs it with the
    // requested direction. Qt's sort() early-outs when column AND order are
    // unchanged — a mode switch with the same direction would keep the old
    // row order — so invalidate() forces the mapping rebuild, which re-sorts
    // through lessThan() with the new mode.
    sort(0, m_sortAscending ? Qt::AscendingOrder : Qt::DescendingOrder);
    invalidate();
}

QString CatalogFilterModel::sortModeName() const
{
    switch (m_sortMode) {
    case SortMode::Version: return QStringLiteral("Version");
    case SortMode::InstallDate: return QStringLiteral("InstallDate");
    case SortMode::Size: return QStringLiteral("Size");
    case SortMode::Name: break;
    }
    return QStringLiteral("Name");
}

void CatalogFilterModel::setSortModeByName(const QString &modeName)
{
    if (modeName == QLatin1String("Version"))
        setSortMode(SortMode::Version);
    else if (modeName == QLatin1String("InstallDate"))
        setSortMode(SortMode::InstallDate);
    else if (modeName == QLatin1String("Size"))
        setSortMode(SortMode::Size);
    else
        setSortMode(SortMode::Name);
}

void CatalogFilterModel::toggleSortDirection()
{
    setSortAscending(!m_sortAscending);
}

void CatalogFilterModel::setSourceModel(QAbstractItemModel *sourceModel)
{
    QSortFilterProxyModel::setSourceModel(sourceModel);
    // mode persists across source swaps (catalog rebuild keeps user's sort)
    applySortMode();
}

bool CatalogFilterModel::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    const auto mode = m_sortMode;
    const auto *sm = qobject_cast<CatalogModel *>(sourceModel());
    if (sm) {
        const Catalog::AppIdentity *li = sm->identityAt(left.row());
        const Catalog::AppIdentity *ri = sm->identityAt(right.row());
        if (li && ri) {
            switch (mode) {
            case SortMode::Version: {
                // highest available candidate, else installed version —
                // EVR compare, not string compare
                const auto hi = [](const Catalog::AppIdentity &ai) {
                    QString best;
                    for (const Catalog::Artifact &a : ai.artifacts)
                        for (const Catalog::Version &v : a.versions)
                            if (Catalog::compareVersions(v.version, best) > 0)
                                best = v.version;
                    for (const Catalog::Installation &inst : ai.installations)
                        if (Catalog::compareVersions(inst.installedVersion, best) > 0)
                            best = inst.installedVersion;
                    return best;
                };
                const QString lv = hi(*li), rv = hi(*ri);
                if (const int c = Catalog::compareVersions(lv, rv); c != 0)
                    return c < 0;
                return false; // stable tiebreak stays with name order
            }
            case SortMode::InstallDate: {
                qint64 li2 = 0, ri2 = 0;
                for (const Catalog::Installation &inst : li->installations)
                    li2 = qMax(li2, inst.installedAt);
                for (const Catalog::Installation &inst : ri->installations)
                    ri2 = qMax(ri2, inst.installedAt);
                // unknown dates sort last, regardless of direction
                if (li2 == 0 || ri2 == 0) {
                    if (li2 != ri2)
                        return li2 == 0; // unknown is 'greater'
                    return false;
                }
                if (li2 != ri2)
                    return li2 < ri2;
                return false;
            }
            case SortMode::Size: {
                const auto sz = [](const Catalog::AppIdentity &ai) {
                    qint64 total = 0, fallback = 0;
                    for (const Catalog::Installation &inst : ai.installations)
                        total += inst.sizeBytes;
                    if (total > 0)
                        return total;
                    for (const Catalog::Artifact &a : ai.artifacts)
                        fallback = qMax(fallback, a.sizeBytes);
                    return fallback;
                };
                const qint64 ls = sz(*li), rs = sz(*ri);
                if (ls != rs)
                    return ls < rs;
                return false;
            }
            case SortMode::Name:
                break;
            }
        }
    }
    // Name mode (and tiebreak): case-insensitive display name
    const QString ln = left.data(CatalogModel::Roles::NameRole).toString();
    const QString rn = right.data(CatalogModel::Roles::NameRole).toString();
    const int c = ln.compare(rn, Qt::CaseInsensitive);
    return c < 0;
}
