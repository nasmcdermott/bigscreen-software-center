/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Catalog tests — M1 task 2: identity rows, derived-status matrix, section
    predicates, presentationStatus role, submodel ownership stability, and
    store->model change-record translation.
*/

#include <QtTest/QtTest>

#include "catalogmodel.h"

#include <QSignalSpy>
#include <QMetaEnum>

using Catalog::AppIdentity;

namespace
{
CatalogModel::Section sectionOf(CatalogModel &m)
{
    return m.section();
}

int filteredCount(CatalogModel &source, CatalogModel::Section section)
{
    CatalogFilterModel filter;
    filter.setSource(&source);
    filter.setSection(section);
    return filter.rowCount();
}

QVariantList filteredIds(CatalogModel &source, CatalogModel::Section section)
{
    CatalogFilterModel filter;
    filter.setSource(&source);
    filter.setSection(section);
    QVariantList ids;
    for (int i = 0; i < filter.rowCount(); ++i)
        ids.append(filter.index(i, 0).data(CatalogModel::IdentityIdRole).toString());
    return ids;
}
} // namespace

class CatalogTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void identityRowsMerged();
    void rankedIdentityResolutionPreservesOrderAndFiltersCategory();
    void curatedIdentityFilterMatchesCanonicalIds();
    void derivedStatusMatrix();
    void identityLevelVersionRoles();
    void sectionMembership();
    void presentationStatusRole();
    void searchFilter();
    void categoryFilter();
    void canonicalSourceLabels();
    void submodelsStableAcrossArtifactsChanged();
    void storeInsertionAppendsRow();
    void storeRemovalRemovesRow();
    void identityChangedEmitsDataChanged();
    void sourceFilterKeepsIdentityMerged();
    void visibilityPolicyForWeakIdentities();
    void searchMatchesArtifactPkgName();
    void availableVersionPrefersBackendUpdateCandidate();
};

void CatalogTest::identityRowsMerged()
{
    // 12 M0 fixture rows merged into 10 identities; Firefox PackageKit+Flatpak and
    // Kdenlive Flatpak+PackageKit are one row each.
    CatalogModel model;
    QCOMPARE(model.rowCount(), 10);

    // Firefox: single identity row carrying both artifacts
    int firefoxRow = -1;
    for (int i = 0; i < model.rowCount(); ++i)
        if (model.index(i).data(CatalogModel::IdentityIdRole).toString()
            == QStringLiteral("org.mozilla.firefox.desktop"))
            firefoxRow = i;
    QVERIFY(firefoxRow >= 0);
    QCOMPARE(model.index(firefoxRow).data(CatalogModel::AmbiguousCountRole).toInt(), 2);

    auto *artifacts = model.index(firefoxRow)
                          .data(CatalogModel::ArtifactsRole)
                          .value<QObject *>();
    QVERIFY(artifacts);
    int artifactRows = 0;
    QMetaObject::invokeMethod(artifacts, "rowCount", Qt::DirectConnection,
                              Q_RETURN_ARG(int, artifactRows),
                              Q_ARG(QModelIndex, QModelIndex()));
    QCOMPARE(artifactRows, 2);
}

void CatalogTest::rankedIdentityResolutionPreservesOrderAndFiltersCategory()
{
    CatalogModel model;
    QVERIFY(model.rowForIdentityId(QStringLiteral("ORG.MOZILLA.FIREFOX")) >= 0);

    const QVariantList rankedIds = {
        QStringLiteral("net.supertuxkart.SuperTuxKart"),
        QStringLiteral("org.mozilla.firefox"),
        QStringLiteral("missing.app"),
        QStringLiteral("net.supertuxkart.SuperTuxKart.desktop"),
    };
    const QVariantList games = model.identityFieldsForIds(rankedIds,
                                                            QStringLiteral("Game"), 4);
    QCOMPARE(games.size(), 1); // category filter and duplicate identity collapse
    const QVariantMap game = games.first().toMap();
    QCOMPARE(game.value(QStringLiteral("identityId")).toString(),
             QStringLiteral("net.supertuxkart.SuperTuxKart.desktop"));

    const QVariantList firstTwo = model.identityFieldsForIds(rankedIds, {}, 2);
    QCOMPARE(firstTwo.size(), 2);
    QCOMPARE(firstTwo.at(0).toMap().value(QStringLiteral("identityId")).toString(),
             QStringLiteral("net.supertuxkart.SuperTuxKart.desktop"));
    QCOMPARE(firstTwo.at(1).toMap().value(QStringLiteral("identityId")).toString(),
             QStringLiteral("org.mozilla.firefox.desktop"));
}

void CatalogTest::curatedIdentityFilterMatchesCanonicalIds()
{
    Catalog::CatalogStore store;
    Catalog::AppIdentity tvApp;
    tvApp.id = QStringLiteral("rocks.shy.VacuumTube.desktop");
    tvApp.quality = Catalog::IdentityQuality::Strong;
    tvApp.name = QStringLiteral("VacuumTube");
    tvApp.appstreamCovered = true;
    Catalog::AppIdentity otherApp;
    otherApp.id = QStringLiteral("org.example.Other.desktop");
    otherApp.quality = Catalog::IdentityQuality::Strong;
    otherApp.name = QStringLiteral("Other App");
    otherApp.appstreamCovered = true;
    store.swapCatalog({tvApp, otherApp});

    CatalogModel source;
    source.setStore(&store);
    CatalogFilterModel filtered;
    filtered.setSource(&source);
    filtered.setSection(CatalogModel::Section::Discover);
    filtered.setIdentityIds({QStringLiteral("ROCKS.SHY.VACUUMTUBE")});
    QCOMPARE(filtered.rowCount(), 1);
    QCOMPARE(filtered.index(0, 0).data(CatalogModel::IdentityIdRole).toString(),
             QStringLiteral("rocks.shy.VacuumTube.desktop"));

    filtered.setIdentityIds({QStringLiteral("missing.app"),
                             QStringLiteral("org.example.Other.desktop")});
    QCOMPARE(filtered.rowCount(), 1);
    QCOMPARE(filtered.index(0, 0).data(CatalogModel::IdentityIdRole).toString(),
             QStringLiteral("org.example.Other.desktop"));
}

void CatalogTest::derivedStatusMatrix()
{
    CatalogModel model;
    QCOMPARE(model.rowCount(), 10);

    auto idOf = [&model](int row) {
        return model.index(row).data(CatalogModel::IdentityIdRole).toString();
    };
    auto statusOf = [&model](int row) {
        return model.index(row).data(CatalogModel::StatusRole)
            .value<CatalogModel::Status>();
    };

    for (int i = 0; i < model.rowCount(); ++i) {
        const QString id = idOf(i);
        if (id == QStringLiteral("org.mozilla.firefox.desktop"))
            // PackageKit installed; Flatpak candidate only (no install) must NOT
            // flip the identity to UpdateAvailable
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::IsInstalled));
        else if (id == QStringLiteral("org.libreoffice.LibreOffice.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::IsInstalled));
        else if (id == QStringLiteral("org.videolan.VLC.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::UpdateAvailable));
        else if (id == QStringLiteral("htop.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::IsInstalled));
        else if (id == QStringLiteral("net.supertuxkart.SuperTuxKart.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::Available));
        else if (id == QStringLiteral("org.strawberrymusicplayer.Strawberry.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::Available));
        else if (id == QStringLiteral("org.kde.kdenlive.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::UpdateAvailable));
        else if (id == QStringLiteral("org.blender.Blender.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::Available));
        else if (id == QStringLiteral("com.obsproject.Studio.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::Available));
        else if (id == QStringLiteral("org.keepassxc.KeePassXC.desktop"))
            QCOMPARE(int(statusOf(i)), int(CatalogModel::Status::IsInstalled));
        else
            QFAIL(qPrintable(QStringLiteral("unexpected identity: %1").arg(id)));
    }
}

void CatalogTest::identityLevelVersionRoles()
{
    CatalogModel model;
    for (int i = 0; i < model.rowCount(); ++i) {
        if (model.index(i).data(CatalogModel::IdentityIdRole).toString()
            != QStringLiteral("org.videolan.VLC.desktop"))
            continue;
        QCOMPARE(model.index(i).data(CatalogModel::InstalledVersionRole).toString(),
                 QStringLiteral("3.0.22"));
        QCOMPARE(model.index(i).data(CatalogModel::AvailableVersionRole).toString(),
                 QStringLiteral("3.0.23"));
        QCOMPARE(model.index(i).data(CatalogModel::UpdateKindRole)
                     .value<Catalog::UpdateKind>(),
                 Catalog::UpdateKind::Security);
        return;
    }
    QFAIL("VLC identity not found");
}

void CatalogTest::availableVersionPrefersBackendUpdateCandidate()
{
    // Version syntax is opaque. The backend-marked candidate takes precedence
    // over ordinary available versions regardless of their string ordering.
    Catalog::CatalogStore store;
    CatalogModel model;
    model.setStore(&store);

    Catalog::AppIdentity ai;
    ai.id = QStringLiteral("test.app.desktop");
    ai.name = QStringLiteral("TestApp");
    ai.quality = Catalog::IdentityQuality::Strong;
    ai.appstreamCovered = true;
    Catalog::Artifact a;
    a.kind = Catalog::ArtifactKind::PackageKit;
    a.pkgName = QStringLiteral("testapp");
    a.arch = QStringLiteral("x86_64");
    a.id = QStringLiteral("package:testapp:x86_64:");
    Catalog::Version fossil;
    fossil.version = QStringLiteral("1.28.9-1.fc44");
    fossil.sourceId = QStringLiteral("updates");
    Catalog::Version real;
    real.version = QStringLiteral("1.28.10-1.fc45");
    real.sourceId = QStringLiteral("updates");
    real.updateCandidate = true;
    real.updateKind = Catalog::UpdateKind::Stable;
    a.versions.append(fossil);
    a.versions.append(real);
    ai.artifacts.append(a);
    ai.installations.append(
        Catalog::Installation{Catalog::ArtifactKind::PackageKit, a.id, Catalog::Scope::System,
                              QStringLiteral("1.28.9-1.fc45")});
    QVERIFY(store.addOrUpdateIdentity(ai));

    int row = -1;
    for (int i = 0; i < model.rowCount(); ++i)
        if (model.index(i).data(CatalogModel::IdentityIdRole).toString()
            == QStringLiteral("test.app.desktop"))
            row = i;
    QVERIFY(row >= 0);
    auto *sub = qobject_cast<QAbstractItemModel *>(
        model.index(row).data(CatalogModel::ArtifactsRole).value<QObject *>());
    QVERIFY(sub);
    const QMetaObject *mo = sub->metaObject();
    const QMetaEnum rolesEnum = mo->enumerator(mo->indexOfEnumerator("Roles"));
    const int availRole = rolesEnum.keyToValue("AvailableVersionRole");
    QVariant avail;
    QMetaObject::invokeMethod(sub, "data", Qt::DirectConnection,
                              Q_RETURN_ARG(QVariant, avail),
                              Q_ARG(QModelIndex, sub->index(0, 0)),
                              Q_ARG(int, availRole));
    QCOMPARE(avail.toString(), QStringLiteral("1.28.10-1.fc45")); // not the fossil
    QVERIFY(ai.hasUpdate());
    // Arbitrary package versions do not become updates just because their
    // strings appear newer; only a backend-designated update is actionable.
    AppIdentity fossilOnly = ai;
    fossilOnly.artifacts.first().versions.last().updateCandidate = false;
    QVERIFY(!fossilOnly.hasUpdate());
}

void CatalogTest::sectionMembership()
{
    CatalogModel model;
    // Home/Discover: all available-or-installed identities
    QCOMPARE(filteredCount(model, CatalogModel::Section::Home), 10);
    QCOMPARE(filteredCount(model, CatalogModel::Section::Discover), 10);
    // Updates: identities with an update-bearing installed artifact
    QVariantList updates = filteredIds(model, CatalogModel::Section::Updates);
    QCOMPARE(updates.size(), 2);
    QVERIFY(updates.contains(QStringLiteral("org.videolan.VLC.desktop")));
    QVERIFY(updates.contains(QStringLiteral("org.kde.kdenlive.desktop")));
    // Installed: identities with any installation (an update-bearing
    // identity is also listed — update is a refinement of installed).
    // Desktop-Discover parity: applications only, weak native-package-only system
    // packages are not listed.
    QVariantList installed = filteredIds(model, CatalogModel::Section::Installed);
    QCOMPARE(installed.size(), 6);
    QVERIFY(installed.contains(QStringLiteral("org.mozilla.firefox.desktop")));
    QVERIFY(installed.contains(QStringLiteral("org.libreoffice.LibreOffice.desktop")));
    QVERIFY(installed.contains(QStringLiteral("htop.desktop")));
    QVERIFY(installed.contains(QStringLiteral("org.kde.kdenlive.desktop")));
    QVERIFY(installed.contains(QStringLiteral("org.keepassxc.KeePassXC.desktop")));
    QVERIFY(installed.contains(QStringLiteral("org.videolan.VLC.desktop")));
    // Sources are listed by SourceModel, not the catalog
    QCOMPARE(filteredCount(model, CatalogModel::Section::Sources), 0);
}

void CatalogTest::presentationStatusRole()
{
    CatalogModel model;

    // Discover context: identity status passes through
    {
        CatalogFilterModel discover;
        discover.setSource(&model);
        discover.setSection(CatalogModel::Section::Discover);
        for (int i = 0; i < discover.rowCount(); ++i) {
            const QModelIndex idx = discover.index(i, 0, {});
            if (idx.data(CatalogModel::IdentityIdRole).toString()
                != QStringLiteral("org.videolan.VLC.desktop"))
                continue;
            QCOMPARE(idx.data(CatalogFilterModel::PresentationStatusRole)
                         .value<CatalogModel::Status>(),
                     CatalogModel::Status::UpdateAvailable);
        }
    }
    // Installed context: membership implies installed display state
    {
        CatalogFilterModel installed;
        installed.setSource(&model);
        installed.setSection(CatalogModel::Section::Installed);
        for (int i = 0; i < installed.rowCount(); ++i) {
            QCOMPARE(installed.index(i, 0, {}).data(CatalogFilterModel::PresentationStatusRole)
                         .value<CatalogModel::Status>(),
                     CatalogModel::Status::IsInstalled);
        }
    }
    // Updates context: membership implies update display state
    {
        CatalogFilterModel updates;
        updates.setSource(&model);
        updates.setSection(CatalogModel::Section::Updates);
        for (int i = 0; i < updates.rowCount(); ++i) {
            QCOMPARE(updates.index(i, 0, {}).data(CatalogFilterModel::PresentationStatusRole)
                         .value<CatalogModel::Status>(),
                     CatalogModel::Status::UpdateAvailable);
        }
    }
}

void CatalogTest::searchFilter()
{
    CatalogModel model;
    CatalogFilterModel filter;
    filter.setSource(&model);
    filter.setSection(CatalogModel::Section::Discover);

    filter.setSearchText(QStringLiteral("fire"));
    QTRY_COMPARE(filter.rowCount(), 1); // debounced application (plan §6.5)
    QCOMPARE(filter.index(0, 0, {}).data(CatalogModel::IdentityIdRole).toString(),
             QStringLiteral("org.mozilla.firefox.desktop"));

    filter.setSearchText(QStringLiteral("FIREFOX")); // case-insensitive
    QTRY_COMPARE(filter.rowCount(), 1);

    filter.setSearchText(QStringLiteral("zzzz-no-match"));
    QTRY_COMPARE(filter.rowCount(), 0);

    filter.setSearchText(QString());
    QTRY_COMPARE(filter.rowCount(), 10);
}

void CatalogTest::categoryFilter()
{
    CatalogModel model;
    CatalogFilterModel filter;
    filter.setSource(&model);
    filter.setSection(CatalogModel::Section::Discover);
    filter.setCategory(QStringLiteral("AudioVideo"));
    QCOMPARE(filter.rowCount(), 4); // VLC, Strawberry, Kdenlive, OBS
    filter.setCategory(QStringLiteral("Game"));
    QCOMPARE(filter.rowCount(), 1);
    filter.setCategory(QStringLiteral("All"));
    QCOMPARE(filter.rowCount(), 10);
}

void CatalogTest::canonicalSourceLabels()
{
    CatalogModel model;
    for (int i = 0; i < model.rowCount(); ++i) {
        const QModelIndex idx = model.index(i);
        const QString id = idx.data(CatalogModel::IdentityIdRole).toString();
        const QString label = idx.data(CatalogModel::SourceOriginRole).toString();
        if (id == QStringLiteral("org.mozilla.firefox.desktop")
            || id == QStringLiteral("org.kde.kdenlive.desktop")) {
            // one PackageKit + one Flatpak artifact: neutral multi-source label,
            // no source priority (M1 plan D1)
            QCOMPARE(label, QStringLiteral("Multiple sources"));
        } else if (id == QStringLiteral("htop.desktop")
                   || id == QStringLiteral("org.libreoffice.LibreOffice.desktop")) {
            QCOMPARE(label, QStringLiteral("fedora"));
        } else if (id == QStringLiteral("org.videolan.VLC.desktop")) {
            QCOMPARE(label, QStringLiteral("rpmfusion"));
        } else if (id == QStringLiteral("org.keepassxc.KeePassXC.desktop")) {
            QCOMPARE(label, QStringLiteral("Flathub"));
        }
    }
}

void CatalogTest::submodelsStableAcrossArtifactsChanged()
{
    Catalog::CatalogStore store;
    CatalogModel::loadFixtureCatalog(&store);
    CatalogModel model;
    model.setStore(&store);

    // find firefox row
    int firefoxRow = -1;
    for (int i = 0; i < model.rowCount(); ++i)
        if (model.index(i).data(CatalogModel::IdentityIdRole).toString()
            == QStringLiteral("org.mozilla.firefox.desktop"))
            firefoxRow = i;
    QVERIFY(firefoxRow >= 0);

    QObject *artifactsBefore = model.index(firefoxRow)
                                   .data(CatalogModel::ArtifactsRole)
                                   .value<QObject *>();
    QVERIFY(artifactsBefore);

    // mutate artifacts through the store: model must update the SAME
    // submodel object in place (plan §6.2) and notify via dataChanged
    QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
    AppIdentity updated = *store.identity(QStringLiteral("org.mozilla.firefox.desktop"));
    updated.artifacts.first().versions.first().version = QStringLiteral("149.0");
    QVERIFY(store.addOrUpdateIdentity(updated));

    QCOMPARE(dataSpy.size(), 1);
    QObject *artifactsAfter = model.index(firefoxRow)
                                  .data(CatalogModel::ArtifactsRole)
                                  .value<QObject *>();
    QCOMPARE(artifactsAfter, artifactsBefore); // ownership stability
    QVERIFY(artifactsAfter);
}

void CatalogTest::storeInsertionAppendsRow()
{
    Catalog::CatalogStore store;
    CatalogModel model;
    model.setStore(&store);
    CatalogModel::loadFixtureCatalog(&store);
    QCOMPARE(model.rowCount(), 10);

    QSignalSpy insertSpy(&model, &QAbstractItemModel::rowsInserted);
    AppIdentity extra;
    extra.id = QStringLiteral("extra.app.desktop");
    extra.name = QStringLiteral("Extra");
    extra.quality = Catalog::IdentityQuality::Weak;
    extra.categories.append(QStringLiteral("Utilities"));
    QVERIFY(store.addOrUpdateIdentity(extra));
    QCOMPARE(model.rowCount(), 11);
    QCOMPARE(insertSpy.size(), 1);
}

void CatalogTest::storeRemovalRemovesRow()
{
    Catalog::CatalogStore store;
    CatalogModel model;
    model.setStore(&store);
    CatalogModel::loadFixtureCatalog(&store);

    QSignalSpy removeSpy(&model, &QAbstractItemModel::rowsRemoved);
    QVERIFY(store.removeIdentity(QStringLiteral("org.blender.Blender.desktop")));
    QCOMPARE(model.rowCount(), 9);
    QCOMPARE(removeSpy.size(), 1);
    for (int i = 0; i < model.rowCount(); ++i)
        QVERIFY(model.index(i).data(CatalogModel::IdentityIdRole).toString()
                != QStringLiteral("org.blender.Blender.desktop"));
}

void CatalogTest::sourceFilterKeepsIdentityMerged()
{
    CatalogModel model;
    CatalogFilterModel filter;
    filter.setSource(&model);
    filter.setSection(CatalogModel::Section::Discover);

    // Firefox carries a PackageKit artifact (fedora) AND a Flatpak artifact
    // (flathub) in one identity — a source filter must never fragment it
    // (M1 acceptance: identity-level filtering without fragmentation)
    const auto idsInFilter = [&filter]() {
        QVariantList list;
        for (int i = 0; i < filter.rowCount(); ++i)
            list.append(filter.index(i, 0, {}).data(CatalogModel::IdentityIdRole).toString());
        return list;
    };
    filter.setSourceId(QStringLiteral("flathub"));
    QVERIFY(idsInFilter().contains(QStringLiteral("org.mozilla.firefox.desktop")));
    filter.setSourceId(QStringLiteral("fedora"));
    QVERIFY(idsInFilter().contains(QStringLiteral("org.mozilla.firefox.desktop")));
    filter.setSourceId(QStringLiteral("nonexistent"));
    QCOMPARE(filter.rowCount(), 0);
    filter.setSourceId(QString());
    QCOMPARE(filter.rowCount(), 10);
}

void CatalogTest::visibilityPolicyForWeakIdentities()
{
    // Desktop-Discover parity (user directive): Home/Discover/Installed list
    // applications (appstream covered or flatpak-bearing); weak native-package-only
    // identities appear in no browsable listing.
    Catalog::CatalogStore store;
    CatalogModel model;
    model.setStore(&store);

    Catalog::AppIdentity weakApp;
    weakApp.id = QStringLiteral("pkg:weakthing");
    weakApp.name = QStringLiteral("weakthing");
    weakApp.quality = Catalog::IdentityQuality::Weak;
    weakApp.appstreamCovered = false;
    Catalog::Artifact a;
    a.kind = Catalog::ArtifactKind::PackageKit;
    a.pkgName = QStringLiteral("weakthing");
    a.arch = QStringLiteral("x86_64");
    a.id = QStringLiteral("package:weakthing:x86_64:");
    weakApp.artifacts.append(a);
    weakApp.installations.append(
        Catalog::Installation{Catalog::ArtifactKind::PackageKit, a.id, Catalog::Scope::System,
                              QStringLiteral("1.0")});
    store.addOrUpdateIdentity(weakApp);

    CatalogFilterModel discover;
    discover.setSource(&model);
    discover.setSection(CatalogModel::Section::Discover);
    QVariantList ids = filteredIds(model, CatalogModel::Section::Discover);
    QVERIFY(!ids.contains(QStringLiteral("pkg:weakthing"))); // hidden from Discover

    CatalogFilterModel installed;
    installed.setSource(&model);
    installed.setSection(CatalogModel::Section::Installed);
    QVERIFY(!filteredIds(model, CatalogModel::Section::Installed)
                 .contains(QStringLiteral("pkg:weakthing"))); // not an application listing
}

void CatalogTest::searchMatchesArtifactPkgName()
{
    CatalogModel model;
    CatalogFilterModel filter;
    filter.setSource(&model);
    filter.setSection(CatalogModel::Section::Discover);

    // "libreoffice-core" is the package name; the identity name is LibreOffice
    filter.setSearchText(QStringLiteral("libreoffice-core"));
    QTRY_COMPARE(filter.rowCount(), 1);
    QCOMPARE(filter.index(0, 0, {}).data(CatalogModel::IdentityIdRole).toString(),
             QStringLiteral("org.libreoffice.LibreOffice.desktop"));
}

void CatalogTest::identityChangedEmitsDataChanged()
{
    Catalog::CatalogStore store;
    CatalogModel model;
    model.setStore(&store);
    CatalogModel::loadFixtureCatalog(&store);

    QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
    AppIdentity htop = *store.identity(QStringLiteral("htop.desktop"));
    htop.summary = QStringLiteral("Updated summary");
    QVERIFY(store.addOrUpdateIdentity(htop));
    QCOMPARE(dataSpy.size(), 1);

    for (int i = 0; i < model.rowCount(); ++i) {
        if (model.index(i).data(CatalogModel::IdentityIdRole).toString()
            == QStringLiteral("htop.desktop")) {
            QCOMPARE(model.index(i).data(CatalogModel::SummaryRole).toString(),
                     QStringLiteral("Updated summary"));
            return;
        }
    }
    QFAIL("htop row missing");
}

QTEST_MAIN(CatalogTest)
#include "tst_catalog.moc"
