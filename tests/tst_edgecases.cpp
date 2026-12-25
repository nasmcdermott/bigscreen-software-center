/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Metadata edge cases + error/last-good paths (M1 task 7, plan §7 table):

      1. weak identity (no AppStream component): pkg name, "No description
         available", appstreamCovered=false
      2. installed newer than every candidate: no update offer; the
         metadataNote role explains the repository metadata is stale
      3. PackageKit candidate query missing: candidate availability is unknown
         (≠ unavailable), installed state remains usable
      4. contradictory metadata across a refresh: canonical fields resolve
         deterministically (AppStream fields beat the pkg-name fallback)
      5. build failure: last-good catalog preserved, finished(false, error);
         recovery on the next successful build; first-ever failure leaves
         the store empty (empty-with-error state)
*/

#include <QtTest/QtTest>
#include <QSignalSpy>

#include "catalog/assembler.h"
#include "catalog/packagekitreader.h"
#include "catalog/snapreader.h"
#include "catalog/snapstoremodel.h"
#include "catalogmodel.h"
#include "catalog/catalogstore.h"

using namespace Catalog;

namespace
{

AppIdentity makeWeakRpmIdentity(const QString &pkgName, const QString &version)
{
    AppIdentity ai;
    ai.id = QStringLiteral("pkg:") + pkgName;
    ai.name = pkgName; // pkg-name fallback (§7 row 1)
    ai.summary.clear();
    ai.iconText = QStringLiteral(" ");
    ai.quality = IdentityQuality::Weak;
    ai.appstreamCovered = false;

    Artifact a;
    a.kind = ArtifactKind::PackageKit;
    a.pkgName = pkgName;
    a.arch = QStringLiteral("x86_64");
    a.repoId = QStringLiteral("fedora");
    ai.artifacts.append(a);
    ai.installations.append(Installation{ArtifactKind::PackageKit, a.id, Scope::System, version});
    return ai;
}

AppIdentity makeCoveredIdentity(const QString &componentId, const QString &pkgName,
                                const QString &summary, const QString &installedVersion)
{
    AppIdentity ai;
    ai.id = componentId;
    ai.name = componentId;
    ai.summary = summary;
    ai.categories = QStringList{QStringLiteral("Utility")};
    ai.quality = IdentityQuality::Strong;
    ai.appstreamCovered = true;

    Artifact a;
    a.kind = ArtifactKind::PackageKit;
    a.pkgName = pkgName;
    a.arch = QStringLiteral("x86_64");
    a.repoId = QStringLiteral("fedora");
    ai.artifacts.append(a);
    ai.installations.append(Installation{ArtifactKind::PackageKit, a.id, Scope::System,
                                         installedVersion});
    return ai;
}
} // namespace

class EdgeCasesTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void weakIdentityFallbackMetadata();
    void installedWithoutBackendUpdateIsNotOffered();
    void packageKitUpdateResultIsAuthoritative();
    void updateCandidatesSynthesizeWeakRows();
    void staleUpdateCandidateDropsUpdateFlag();
    void rpmEvrCompareOrdering();
    void snapCandidatesEnrichInstalledAndConfirmClaims();
    void snapStoreSearchModelKeepsBackendIdentity();
    void packageKitCandidatesAreAnchoredAndKeepOpaqueData();
    void packageKitResolveInstalledMarkersCreateInstallations();
    void contradictoryMetadataResolvesCanonically();
    void assemblerFailureKeepsLastGoodAndRecovers();
    void firstEverFailureLeavesStoreEmpty();
};

void EdgeCasesTest::snapStoreSearchModelKeepsBackendIdentity()
{
    CatalogStore store;
    AppIdentity claimed;
    claimed.id = QStringLiteral("org.example.claimed.desktop");
    claimed.name = QStringLiteral("Claimed app");
    claimed.appstreamCovered = true;
    claimed.availableSnapNames = {QStringLiteral("claimed-snap")};
    store.addOrUpdateIdentity(claimed);
    AppIdentity refreshedClaim = claimed;
    refreshedClaim.availableSnapNames.append(QStringLiteral("another-claimed-snap"));
    refreshedClaim.description = QStringLiteral("Refreshed app description");
    store.addOrUpdateIdentity(refreshedClaim);
    QCOMPARE(store.identity(claimed.id)->availableSnapNames.size(), 2);
    QCOMPARE(store.identity(claimed.id)->description, QStringLiteral("Refreshed app description"));

    AppIdentity weakPackage;
    weakPackage.id = QStringLiteral("pkg:weak-only");
    weakPackage.name = QStringLiteral("weak-only");
    Artifact nativeArtifact;
    nativeArtifact.kind = ArtifactKind::PackageKit;
    nativeArtifact.pkgName = QStringLiteral("weak-only");
    weakPackage.artifacts.append(nativeArtifact);
    store.addOrUpdateIdentity(weakPackage);

    SnapStoreModel model([](const QString &query, QVector<InstalledSnapRef> *out,
                            QString *error, int limit) {
        if (query == QLatin1String("fail")) {
            out->clear();
            *error = QStringLiteral("snapd timeout");
            return false;
        }
        Q_UNUSED(limit);
        InstalledSnapRef snap;
        snap.name = query.isEmpty() ? QStringLiteral("featured-snap")
                                    : (query == QLatin1String("claimed")
                                           ? QStringLiteral("claimed-snap") : query);
        snap.title = query == QLatin1String("multipass")
            ? QStringLiteral("Multipass") : QStringLiteral("Store result");
        snap.summary = query == QLatin1String("multipass")
            ? QStringLiteral("Instant Ubuntu VMs") : QString();
        out->append(snap);
        return true;
    });
    model.setCatalogStore(&store);

    QTRY_COMPARE_WITH_TIMEOUT(model.count(), 1, 2000);
    QCOMPARE(model.data(model.index(0), SnapStoreModel::SnapIdRole).toString(),
             QStringLiteral("snap:featured-snap"));
    QCOMPARE(model.data(model.index(0), SnapStoreModel::SnapTitleRole).toString(),
             QStringLiteral("Store result"));
    QVERIFY(store.contains(QStringLiteral("snap:featured-snap")));
    QVERIFY(!store.identity(QStringLiteral("snap:featured-snap"))->appstreamCovered);

    CatalogModel catalog;
    catalog.setStore(&store);
    CatalogFilterModel discover;
    discover.setSource(&catalog);
    discover.setSection(CatalogModel::Section::Discover);
    QCOMPARE(discover.rowCount(), 2); // AppStream + Snap; weak native-package-only stays hidden

    // Reproduce the real-store case: snapd returns name=multipass and
    // title=Multipass, while AppStream has no component for it. The Snap
    // search result must enter the same catalog filter and match its title.
    model.setSearchText(QStringLiteral("multipass"));
    QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0), SnapStoreModel::SnapIdRole).toString(),
                              QStringLiteral("snap:multipass"), 3000);
    discover.setSearchText(QStringLiteral("multipass"));
    QTRY_COMPARE_WITH_TIMEOUT(discover.rowCount(), 1, 3000);
    QCOMPARE(discover.index(0, 0).data(CatalogModel::IdentityIdRole).toString(),
             QStringLiteral("snap:multipass"));
    QCOMPARE(discover.index(0, 0).data(CatalogModel::NameRole).toString(),
             QStringLiteral("Multipass"));

    // Virtual keyboards commit text with a trailing newline; search must
    // still match (live bug: every vkb search returned "No results").
    model.setSearchText(QStringLiteral("multipass\n"));
    QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0), SnapStoreModel::SnapIdRole).toString(),
                              QStringLiteral("snap:multipass"), 3000);
    discover.setSearchText(QStringLiteral("multipass\n"));
    QTRY_COMPARE_WITH_TIMEOUT(discover.rowCount(), 1, 3000);

    discover.setSearchText({});

    model.setSearchText(QStringLiteral("editor"));
    QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0), SnapStoreModel::SnapIdRole).toString(),
                              QStringLiteral("snap:editor"), 3000);
    QVERIFY(!store.contains(QStringLiteral("snap:featured-snap")));
    AppIdentity installed = *store.identity(QStringLiteral("snap:editor"));
    Installation snapInstallation;
    snapInstallation.kind = ArtifactKind::Snap;
    snapInstallation.artifactKey = QStringLiteral("snap:editor");
    snapInstallation.scope = Scope::System;
    installed.installations.append(snapInstallation);
    store.addOrUpdateIdentity(installed);

    model.setSearchText(QStringLiteral("claimed"));
    QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0), SnapStoreModel::SnapIdRole).toString(),
                              QStringLiteral("snap:claimed-snap"), 3000);
    QVERIFY(store.contains(QStringLiteral("snap:editor"))); // installed identity survives query change
    QVERIFY(store.contains(QStringLiteral("org.example.claimed.desktop")));
    QVERIFY(!store.contains(QStringLiteral("snap:claimed-snap")));
    QVERIFY(store.identity(QStringLiteral("org.example.claimed.desktop"))
                ->hasSnapArtifact());
    QCOMPARE(discover.rowCount(), 2); // installed editor + claimed app in the shared listing

    model.setSearchText(QStringLiteral("other-result"));
    QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0), SnapStoreModel::SnapIdRole).toString(),
                              QStringLiteral("snap:other-result"), 3000);
    QVERIFY(store.contains(QStringLiteral("org.example.claimed.desktop")));
    QVERIFY(!store.identity(QStringLiteral("org.example.claimed.desktop"))
                 ->hasSnapArtifact()); // stale search source removed, canonical app remains
    QVERIFY(store.contains(QStringLiteral("snap:editor")));

    // A failed search must not destroy the last good results (live symptom:
    // one network hiccup turned Discover into "No results" mid-typing).
    const int countBeforeFailure = model.count();
    model.setSearchText(QStringLiteral("fail"));
    QTRY_COMPARE_WITH_TIMEOUT(model.error(), QStringLiteral("snapd timeout"), 3000);
    QCOMPARE(model.count(), countBeforeFailure);
    QVERIFY(store.contains(QStringLiteral("snap:other-result")));
}

// §7 row 1 — no AppStream component
void EdgeCasesTest::weakIdentityFallbackMetadata()
{
    CatalogStore store;
    store.swapCatalog({makeWeakRpmIdentity(QStringLiteral("htop"), QStringLiteral("3.3.0"))});

    CatalogModel model;
    model.setStore(&store);
    QCOMPARE(model.rowCount(), 1);

    const QModelIndex idx = model.index(0, 0, {});
    QCOMPARE(model.data(idx, CatalogModel::NameRole).toString(),
             QStringLiteral("htop")); // pkg-name fallback
    QCOMPARE(model.data(idx, CatalogModel::SummaryRole).toString(),
             QStringLiteral("No description available"));
    QCOMPARE(model.data(idx, CatalogModel::AppstreamCoveredRole).toBool(), false);
    QCOMPARE(model.data(idx, CatalogModel::IdentityQualityRole)
                 .value<Catalog::IdentityQuality>(),
             Catalog::IdentityQuality::Weak);
}

// Native update decisions come from backend-designated candidates, not
// package-version syntax or distro release tags.
void EdgeCasesTest::installedWithoutBackendUpdateIsNotOffered()
{
    AppIdentity identity = makeCoveredIdentity(QStringLiteral("org.example.staleapp"),
                                               QStringLiteral("staleapp"),
                                               QStringLiteral("A stale app"),
                                               QStringLiteral("2.0.0-1"));
    Version candidate;
    candidate.version = QStringLiteral("99.0.0-1");
    identity.artifacts.first().versions = {candidate};
    QVERIFY(!identity.hasUpdate());

    candidate.updateCandidate = true;
    candidate.updateKind = UpdateKind::Stable;
    identity.artifacts.first().versions = {candidate};
    QVERIFY(identity.hasUpdate());
}

// Installed Snap candidates enrich confirmed identities and AppStream claims;
// Store search may separately introduce weak snap:<name> catalog rows.
void EdgeCasesTest::snapCandidatesEnrichInstalledAndConfirmClaims()
{
    AppIdentity covered;
    covered.id = QStringLiteral("org.example.snappy.desktop");
    covered.name = QStringLiteral("Snappy app");
    covered.appstreamCovered = true;
    covered.availableSnapNames = {QStringLiteral("snappy-app")};

    AppIdentity installed;
    installed.id = QStringLiteral("snap:installed-snap");
    installed.name = QStringLiteral("installed-snap");
    Artifact snapArtifact;
    snapArtifact.kind = ArtifactKind::Snap;
    snapArtifact.pkgName = QStringLiteral("installed-snap");
    snapArtifact.branch = QStringLiteral("latest/stable");
    snapArtifact.id = QStringLiteral("snap:installed-snap");
    installed.artifacts.append(snapArtifact);
    Installation snapInstallation;
    snapInstallation.kind = ArtifactKind::Snap;
    snapInstallation.artifactKey = QStringLiteral("snap:installed-snap");
    snapInstallation.installedVersion = QStringLiteral("9.8");
    installed.installations.append(snapInstallation);

    QVector<AppIdentity> identities{covered, installed};
    QVector<InstalledSnapRef> candidates;
    InstalledSnapRef store1;
    store1.name = QStringLiteral("snappy-app");
    store1.version = QStringLiteral("2.0");
    store1.channel = QStringLiteral("latest/stable");
    candidates.append(store1);
    InstalledSnapRef store2;
    store2.name = QStringLiteral("installed-snap");
    store2.version = QStringLiteral("9.9");
    store2.updateVersion = QStringLiteral("9.9");
    store2.updateCandidate = true;
    candidates.append(store2);

    mergeSnapCandidates(identities, candidates);

    QCOMPARE(identities.size(), 2); // candidate data never creates listings
    // AppStream claim confirmed: one installable snap artifact
    const AppIdentity *coveredId = nullptr;
    for (const AppIdentity &ai : identities)
        if (ai.id == QStringLiteral("org.example.snappy.desktop"))
            coveredId = &ai;
    QVERIFY(coveredId);
    QCOMPARE(coveredId->artifacts.size(), 1);
    QCOMPARE(coveredId->artifacts.first().id, QStringLiteral("snap:snappy-app"));
    QVERIFY(!coveredId->artifacts.first().versions.isEmpty());
    // installed snap artifact enriched with the backend-marked update
    const AppIdentity *installedId = nullptr;
    for (const AppIdentity &ai : identities)
        if (ai.id == QStringLiteral("snap:installed-snap"))
            installedId = &ai;
    QVERIFY(installedId);
    QVERIFY(installedId->hasUpdate());
    QCOMPARE(installedId->artifacts.first().versions.last().version,
        QStringLiteral("9.9"));
}

void EdgeCasesTest::packageKitUpdateResultIsAuthoritative()
{
    QVector<AppIdentity> identities;
    AppIdentity identity = makeWeakRpmIdentity(QStringLiteral("sample"), QStringLiteral("1.0"));
    identities.append(identity);

    InstalledPackage candidate;
    candidate.name = QStringLiteral("sample");
    candidate.arch = QStringLiteral("x86_64");
    candidate.version = QStringLiteral("0.9");
    mergePackageKitCandidates(identities, {candidate});
    QVERIFY(!identities.first().hasUpdate());

    candidate.version = QStringLiteral("0.8");
    candidate.updateCandidate = true;
    candidate.updateKind = UpdateKind::Security;
    mergePackageKitCandidates(identities, {candidate});
    QVERIFY(identities.first().hasUpdate());
    QCOMPARE(identities.first().artifacts.first().versions.last().updateKind, UpdateKind::Security);
}

// Live symptom: dnf/PackageKit listed 129 update packages the Updates page
// never showed. getUpdates candidates carry the repository in their data
// field (never "installed:"), so weak-identity synthesis skipped them; and
// when a resolved twin created the identity first, the candidate's update
// flag was dropped. An update candidate is installed-state confirmation on
// its own and its flags must merge.
void EdgeCasesTest::updateCandidatesSynthesizeWeakRows()
{
    QVector<AppIdentity> identities;

    InstalledPackage resolved;
    QVERIFY(PackageKitReader::parsePackageId(
        QStringLiteral("kernel-core;6.12.5;x86_64;installed:fedora"), &resolved));

    InstalledPackage update;
    QVERIFY(PackageKitReader::parsePackageId(
        QStringLiteral("kernel-core;6.12.9;x86_64;updates"), &update));
    update.updateCandidate = true;
    update.updateKind = UpdateKind::Stable;

    // a resolved twin plus its update candidate merge into ONE weak identity
    // carrying the update flag
    synthesizeWeakIdentities(identities, {resolved, update});
    QCOMPARE(identities.size(), 1);
    QVERIFY(identities.first().hasUpdate());
    QVERIFY(identities.first().hasInstallation());
    QCOMPARE(identities.first().artifacts.first().versions.size(), 2);

    // an update-only candidate (resolve degraded/failed) still becomes a
    // listed update row
    InstalledPackage updateOnly;
    QVERIFY(PackageKitReader::parsePackageId(
        QStringLiteral("ffmpeg-libs;8.0;x86_64;updates"), &updateOnly));
    updateOnly.updateCandidate = true;
    updateOnly.updateKind = UpdateKind::Security;
    synthesizeWeakIdentities(identities, {updateOnly});
    QCOMPARE(identities.size(), 2);
    const AppIdentity weak = identities.last();
    QCOMPARE(weak.id, QStringLiteral("pkg:ffmpeg-libs"));
    QVERIFY(weak.hasUpdate());
    QVERIFY(weak.hasInstallation());
    QCOMPARE(weak.artifacts.first().versions.last().updateKind, UpdateKind::Security);

    // resolved entries without installed markers and without an update flag
    // (resolve returned available state only) never create listings
    InstalledPackage available;
    QVERIFY(PackageKitReader::parsePackageId(
        QStringLiteral("some-tool;2.0;x86_64;fedora"), &available));
    synthesizeWeakIdentities(identities, {available});
    QCOMPARE(identities.size(), 2);
}

void EdgeCasesTest::staleUpdateCandidateDropsUpdateFlag()
{
    // live report: after the user's own dnf run applied the packages, the
    // catalog still listed "3.26.10-1.fc45 → 3.26.10-1.fc45" update rows
    // (candidate EVR equals installed EVR) and would reinstall needlessly.
    QVector<AppIdentity> identities;
    InstalledPackage resolved;
    QVERIFY(PackageKitReader::parsePackageId(
        QStringLiteral("hplip;3.26.10-1.fc45;x86_64;installed:fedora"), &resolved));
    InstalledPackage stale;
    QVERIFY(PackageKitReader::parsePackageId(
        QStringLiteral("hplip;3.26.10-1.fc45;x86_64;updates"), &stale));
    stale.updateCandidate = true;
    stale.updateKind = UpdateKind::Bugfix;

    QHash<QString, QString> installedEvr;
    installedEvr.insert(QStringLiteral("hplip/x86_64"),
                        QStringLiteral("3.26.10-1.fc45"));
    synthesizeWeakIdentities(identities, {resolved, stale}, installedEvr);
    QCOMPARE(identities.size(), 1);
    QVERIFY(!identities.first().hasUpdate());
    QVERIFY(identities.first().hasInstallation());
    QCOMPARE(identities.first().installations.first().installedVersion,
             QStringLiteral("3.26.10-1.fc45"));
}

void EdgeCasesTest::rpmEvrCompareOrdering()
{
    QCOMPARE(rpmEvrCompare(QStringLiteral("1.0"), QStringLiteral("1.0")), 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("6.12.9"), QStringLiteral("6.12.5")) > 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("6.12.9"), QStringLiteral("6.12.10")) < 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("159.0.8154.112"),
                          QStringLiteral("159.0.8154.107")) > 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("2:1.0"), QStringLiteral("1:9.0")) > 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("1.0"), QStringLiteral("2:1.0")) < 0);
    QCOMPARE(rpmEvrCompare(QStringLiteral("1.05"), QStringLiteral("1.5")), 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("1.0.1"), QStringLiteral("1.0")) > 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("1.0a"), QStringLiteral("1.0")) < 0);
    QVERIFY(rpmEvrCompare(QStringLiteral("1.0~rc1"), QStringLiteral("1.0")) < 0);
}

void EdgeCasesTest::packageKitCandidatesAreAnchoredAndKeepOpaqueData()
{
    AppIdentity covered;
    covered.id = QStringLiteral("org.example.covered.desktop");
    covered.name = QStringLiteral("Covered app");
    covered.appstreamCovered = true;
    covered.availablePkgNames = {QStringLiteral("covered-pkg")};

    AppIdentity installed;
    installed.id = QStringLiteral("pkg:installed-pkg");
    installed.name = QStringLiteral("installed-pkg");
    Artifact installedArtifact;
    installedArtifact.kind = ArtifactKind::PackageKit;
    installedArtifact.pkgName = QStringLiteral("installed-pkg");
    installedArtifact.arch = QStringLiteral("x86_64");
    installedArtifact.id = QStringLiteral("package:installed-pkg:x86_64");
    installed.artifacts.append(installedArtifact);

    QVector<AppIdentity> identities{covered, installed};
    QVector<InstalledPackage> candidates;
    for (const QString &id : {
             QStringLiteral("covered-pkg;2.0;x86_64;opaque-repo-token"),
             QStringLiteral("covered-pkg;1.9;x86_64;older-token"),
             QStringLiteral("covered-pkg;3.0;aarch64;other-arch-token"),
             QStringLiteral("installed-pkg;4.0;x86_64;installed-candidate-token"),
             QStringLiteral("installed-pkg;5.0;aarch64;wrong-arch-token"),
             QStringLiteral("unclaimed-pkg;9.0;x86_64;unclaimed-token")}) {
        InstalledPackage package;
        QVERIFY(PackageKitReader::parsePackageId(id, &package));
        candidates.append(package);
    }

    mergePackageKitCandidates(identities, candidates);

    QCOMPARE(identities.size(), 2); // candidate data never creates listings
    QCOMPARE(identities.first().id, QStringLiteral("org.example.covered.desktop"));
    QCOMPARE(identities.first().artifacts.size(), 2); // two arches from AppStream claim
    const Artifact *coveredX86 = nullptr;
    const Artifact *coveredArm = nullptr;
    for (const Artifact &artifact : identities.first().artifacts) {
        if (artifact.arch == QLatin1String("x86_64"))
            coveredX86 = &artifact;
        else if (artifact.arch == QLatin1String("aarch64"))
            coveredArm = &artifact;
        QVERIFY(artifact.repoId.isEmpty()); // opaque packageData is not provenance
        QVERIFY(artifact.id.startsWith(QStringLiteral("package:covered-pkg:")));
    }
    QVERIFY(coveredX86);
    QVERIFY(coveredArm);
    QCOMPARE(coveredX86->id, QStringLiteral("package:covered-pkg:x86_64"));
    QCOMPARE(coveredX86->versions.size(), 2);
    bool foundOpaqueData = false;
    for (const Version &version : coveredX86->versions) {
        QCOMPARE(version.sourceId, QString());
        if (version.version == QLatin1String("2.0"))
            foundOpaqueData = version.packageData == QLatin1String("opaque-repo-token");
    }
    QVERIFY(foundOpaqueData);
    ArtifactsSubModel artifactModel;
    artifactModel.reset({*coveredX86}, {});
    const QVariantMap actionFields = artifactModel.artifactAt(0);
    QCOMPARE(actionFields.value(QStringLiteral("packageData")).toString(),
             QStringLiteral("opaque-repo-token"));
    QCOMPARE(actionFields.value(QStringLiteral("sourceOrigin")).toString(), QString());
    QCOMPARE(coveredArm->versions.size(), 1);
    QCOMPARE(coveredArm->versions.first().packageData, QStringLiteral("other-arch-token"));

    QCOMPARE(identities.last().artifacts.size(), 1);
    QCOMPARE(identities.last().artifacts.first().versions.size(), 1);
    QCOMPARE(identities.last().artifacts.first().versions.first().version, QStringLiteral("4.0"));
    QCOMPARE(identities.last().artifacts.first().versions.first().packageData,
             QStringLiteral("installed-candidate-token"));
}

// No installed-package enumeration: installed native state comes from the
// backend's own markers in the resolve() package-ID data field. A marker
// match creates the canonical native installation; an unmarked match stays
// availability-only; update candidates (getUpdates) never install.
void EdgeCasesTest::packageKitResolveInstalledMarkersCreateInstallations()
{
    AppIdentity covered;
    covered.id = QStringLiteral("org.example.covered.desktop");
    covered.name = QStringLiteral("Covered app");
    covered.appstreamCovered = true;
    covered.availablePkgNames = {QStringLiteral("covered-pkg")};

    QVector<AppIdentity> identities{covered};
    QVector<InstalledPackage> candidates;
    for (const QString &id : {
             // one installed marker (creates the installation + version)
             QStringLiteral("covered-pkg;1.5;x86_64;installed:fedora"),
             // unmarked available candidate (version only, no installation)
             QStringLiteral("covered-pkg;1.6;x86_64;updates:fedora"),
             // getUpdates-style update candidate (never an installation)
             QStringLiteral("covered-pkg;2.0;x86_64;stable:updates")}) {
        InstalledPackage package;
        QVERIFY(PackageKitReader::parsePackageId(id, &package));
        candidates.append(package);
    }
    candidates.last().updateCandidate = true;
    candidates.last().updateKind = UpdateKind::Stable;

    mergePackageKitCandidates(identities, candidates);

    QCOMPARE(identities.size(), 1);
    const AppIdentity &ai = identities.first();
    QCOMPARE(ai.artifacts.size(), 1);
    QCOMPARE(ai.artifacts.first().id, QStringLiteral("package:covered-pkg:x86_64"));
    QCOMPARE(ai.artifacts.first().versions.size(), 3);

    // exactly ONE installation, from the installed marker only
    QCOMPARE(ai.installations.size(), 1);
    const Installation &inst = ai.installations.first();
    QCOMPARE(inst.kind, ArtifactKind::PackageKit);
    QCOMPARE(inst.artifactKey, QStringLiteral("package:covered-pkg:x86_64"));
    QCOMPARE(inst.scope, Scope::System);
    QCOMPARE(inst.installedVersion, QStringLiteral("1.5"));

    // the backend-marked candidate makes the identity updateable
    QVERIFY(ai.hasUpdate());
}

// §7 row 4 — contradictory metadata resolves deterministically (D1 rule:
// AppStream fields beat the pkg-name fallback, both directions reproducible)
void EdgeCasesTest::contradictoryMetadataResolvesCanonically()
{
    CatalogStore store;
    // start: weak pkg fallback
    store.swapCatalog({makeWeakRpmIdentity(QStringLiteral("htop"), QStringLiteral("3.3.0"))});
    const AppIdentity *ai = store.identity(QStringLiteral("pkg:htop"));
    QVERIFY(ai);
    QCOMPARE(ai->summary, QString());

    // refresh: same native package now resolves to an AppStream component —
    // canonical fields flip to the complete AppStream metadata
    store.swapCatalog({makeCoveredIdentity(QStringLiteral("org.example.htop"),
                                           QStringLiteral("htop"),
                                           QStringLiteral("Interactive process viewer"),
                                           QStringLiteral("3.3.0"))});
    ai = store.identity(QStringLiteral("org.example.htop"));
    QVERIFY(ai);
    QCOMPARE(ai->name, QStringLiteral("org.example.htop"));
    QCOMPARE(ai->summary, QStringLiteral("Interactive process viewer"));
    QCOMPARE(ai->appstreamCovered, true);
    QVERIFY(!store.contains(QStringLiteral("pkg:htop"))); // no duplicate listing

    // swap the same contradictory content again — identical result (stable)
    store.swapCatalog({makeCoveredIdentity(QStringLiteral("org.example.htop"),
                                           QStringLiteral("htop"),
                                           QStringLiteral("Interactive process viewer"),
                                           QStringLiteral("3.3.0"))});
    ai = store.identity(QStringLiteral("org.example.htop"));
    QVERIFY(ai);
    QCOMPARE(ai->summary, QStringLiteral("Interactive process viewer"));
}

// §7 row 5 — build failure keeps the last-good catalog, recovery works
void EdgeCasesTest::assemblerFailureKeepsLastGoodAndRecovers()
{
    CatalogStore store;
    CatalogAssembler assembler(&store);

    AppIdentity good = makeCoveredIdentity(QStringLiteral("org.example.app"),
                                           QStringLiteral("app"),
                                           QStringLiteral("Last good app"),
                                           QStringLiteral("1.0.0"));
    int behavior = 0; // 0: succeed with {good}; 1: fail; 2: succeed with {good, second}
    assembler.setBuildFunction([&behavior, good]() -> CatalogAssembler::Result {
        CatalogAssembler::Result r;
        if (behavior == 1) {
            r.ok = false;
            r.error = QStringLiteral("boom: pool load failed");
            return r;
        }
        r.ok = true;
        r.identities = {good};
        if (behavior == 2) {
            AppIdentity second = makeCoveredIdentity(QStringLiteral("org.example.other"),
                                                     QStringLiteral("other"),
                                                     QStringLiteral("Other app"),
                                                     QStringLiteral("1.0.0"));
            r.identities.append(second);
        }
        return r;
    });

    QSignalSpy finishedSpy(&assembler, &CatalogAssembler::finished);

    // first build: last-good established
    behavior = 0;
    assembler.assemble();
    QVERIFY(finishedSpy.wait(5000));
    QCOMPARE(finishedSpy.first().at(0).toBool(), true);
    QVERIFY(store.contains(QStringLiteral("org.example.app")));

    // failing refresh: finished(false, error), store UNCHANGED (last-good)
    behavior = 1;
    assembler.assemble();
    QVERIFY(finishedSpy.wait(5000));
    QCOMPARE(finishedSpy.at(1).at(0).toBool(), false);
    QCOMPARE(finishedSpy.at(1).at(1).toString(), QStringLiteral("boom: pool load failed"));
    QVERIFY(store.contains(QStringLiteral("org.example.app")));
    QVERIFY(!store.contains(QStringLiteral("org.example.other")));

    // recovery: next successful build swaps in fresh content
    behavior = 2;
    assembler.assemble();
    QVERIFY(finishedSpy.wait(5000));
    QCOMPARE(finishedSpy.size(), 3);
    QVERIFY(store.contains(QStringLiteral("org.example.app")));
    QVERIFY(store.contains(QStringLiteral("org.example.other")));
}

// §7 row 5 — first-ever failure: empty-with-error (nothing to preserve)
void EdgeCasesTest::firstEverFailureLeavesStoreEmpty()
{
    CatalogStore store;
    CatalogAssembler assembler(&store);
    assembler.setBuildFunction([]() -> CatalogAssembler::Result {
        CatalogAssembler::Result r;
        r.ok = false;
        r.error = QStringLiteral("first load failed");
        return r;
    });

    QSignalSpy finishedSpy(&assembler, &CatalogAssembler::finished);
    assembler.assemble();
    QVERIFY(finishedSpy.wait(5000));
    QCOMPARE(finishedSpy.first().at(0).toBool(), false);
    QCOMPARE(finishedSpy.first().at(1).toString(), QStringLiteral("first load failed"));
    QCOMPARE(store.identities().size(), 0); // empty-with-error state
}

QTEST_MAIN(EdgeCasesTest)
#include "tst_edgecases.moc"
