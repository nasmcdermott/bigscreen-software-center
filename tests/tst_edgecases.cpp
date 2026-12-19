/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Metadata edge cases + error/last-good paths (M1 task 7, plan §7 table):

      1. weak identity (no AppStream component): pkg name, "No description
         available", appstreamCovered=false
      2. installed newer than every candidate: no update offer; the
         metadataNote role explains the repository metadata is stale
      3. rpm-md cache missing for ONE repo of several: that repo contributes
         no candidates, the cached one still parses; availability unknown
         (≠ unavailable), not fatal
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
#include "catalogmodel.h"
#include "catalog/catalogstore.h"
#include "catalog/rpmmcachereader.h"

#include <QDir>
#include <QTemporaryDir>
#include <zlib.h>

using namespace Catalog;

namespace
{
const char *PRIMARY_XML =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<metadata xmlns=\"http://linux.duke.edu/metadata/common\" packages=\"1\">\n"
    "<package type=\"rpm\"><name>cachedapp</name><arch>x86_64</arch>"
    "<version epoch=\"0\" ver=\"2.0.0\" rel=\"1.fc45\"/></package>\n"
    "</metadata>";

bool writeGzip(const QString &path, const QByteArray &data)
{
    gzFile f = gzopen(path.toUtf8().constData(), "wb");
    if (!f)
        return false;
    const int written = gzwrite(f, data.constData(), data.size());
    gzclose(f);
    return written == data.size();
}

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
    a.kind = ArtifactKind::Rpm;
    a.pkgName = pkgName;
    a.arch = QStringLiteral("x86_64");
    a.repoId = QStringLiteral("fedora");
    ai.artifacts.append(a);
    ai.installations.append(Installation{ArtifactKind::Rpm, a.id, Scope::System, version});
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
    a.kind = ArtifactKind::Rpm;
    a.pkgName = pkgName;
    a.arch = QStringLiteral("x86_64");
    a.repoId = QStringLiteral("fedora");
    ai.artifacts.append(a);
    ai.installations.append(Installation{ArtifactKind::Rpm, a.id, Scope::System,
                                         installedVersion});
    return ai;
}
} // namespace

class EdgeCasesTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void weakIdentityFallbackMetadata();
    void installedNewerThanCandidatesNoUpdate();
    void olderDistroReleaseCandidateNotAnUpdate();
    void partialRpmMdCacheTolerated();
    void packageKitCandidatesAreAnchoredAndKeepOpaqueData();
    void contradictoryMetadataResolvesCanonically();
    void assemblerFailureKeepsLastGoodAndRecovers();
    void firstEverFailureLeavesStoreEmpty();
};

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

// §7 row 2 — installed newer than every candidate
void EdgeCasesTest::installedNewerThanCandidatesNoUpdate()
{
    AppIdentity ai = makeCoveredIdentity(QStringLiteral("org.example.staleapp"),
                                         QStringLiteral("staleapp"),
                                         QStringLiteral("A stale app"),
                                         QStringLiteral("2.0.0-1.fc45"));
    Version old1; old1.version = QStringLiteral("1.9.0-1.fc45"); old1.sourceId = QStringLiteral("fedora");
    Version old2; old2.version = QStringLiteral("1.8.0-3.fc45"); old2.sourceId = QStringLiteral("updates");
    ai.artifacts.first().versions = {old1, old2};

    QVERIFY(!ai.hasUpdate()); // no update offered

    CatalogStore store;
    store.swapCatalog({ai});
    CatalogModel model;
    model.setStore(&store);
    const QModelIndex idx = model.index(0, 0, {});
    QCOMPARE(model.data(idx, CatalogModel::StatusRole).value<CatalogModel::Status>(),
             CatalogModel::Status::IsInstalled);
    QCOMPARE(model.data(idx, CatalogModel::MetadataNoteRole).toString(),
             QStringLiteral("Installed version is newer than repository metadata"));

    // counterpart: a newer candidate exists → update offered, note cleared
    Version newer; newer.version = QStringLiteral("2.1.0-1.fc45"); newer.sourceId = QStringLiteral("updates");
    ai.artifacts.first().versions.append(newer);
    QVERIFY(ai.hasUpdate());
    store.swapCatalog({ai});
    QCOMPARE(model.data(idx, CatalogModel::StatusRole).value<CatalogModel::Status>(),
             CatalogModel::Status::UpdateAvailable);
    QCOMPARE(model.data(idx, CatalogModel::MetadataNoteRole).toString(), QString());
}

// M3.2 downgrade protection — repo metadata for an OLDER distro release
// (fc44 candidate while fc45 installed) must never read as an update, even
// when its version number compares higher (qt 84.fc45 vs 85.fc44 class).
void EdgeCasesTest::olderDistroReleaseCandidateNotAnUpdate()
{
    // direct: the exact artifact seen live (repo ships 85.fc44, 84.fc45 installed)
    QVERIFY(!Catalog::isUpdateCandidate(QStringLiteral("1:4.8.7-84.fc45"),
                                        QStringLiteral("1:4.8.7-85.fc44")));
    QVERIFY(!Catalog::isUpdateCandidate(QStringLiteral("0.4.2-4.fc45"),
                                        QStringLiteral("1:0.4.2-4.fc44")));
    // same-release bumps stay updates (epoch bump on same release)
    QVERIFY(Catalog::isUpdateCandidate(QStringLiteral("0.4.2-4.fc44"),
                                       QStringLiteral("1:0.4.2-4.fc44")));
    QVERIFY(Catalog::isUpdateCandidate(QStringLiteral("6.19.6-cachyos1.fc43"),
                                       QStringLiteral("6.19.9-cachyos1.fc43")));
    // untagged (rolling) candidates never blocked; rpm numeric segment order
    QVERIFY(Catalog::isUpdateCandidate(QStringLiteral("2.9-2"), QStringLiteral("2.13-3")));
    // only the installed side tagged: candidate without tag is not held back
    QVERIFY(Catalog::isUpdateCandidate(QStringLiteral("1.0-1.fc45"), QStringLiteral("2.0")));

    // end-to-end: identity shows NO update offer for the cross-release artifact
    AppIdentity ai = makeCoveredIdentity(QStringLiteral("org.example.qtlegacy"),
                                         QStringLiteral("qtlegacy"),
                                         QStringLiteral("Qt legacy"),
                                         QStringLiteral("1:4.8.7-84.fc45"));
    Version crossRelease; crossRelease.version = QStringLiteral("1:4.8.7-85.fc44");
    crossRelease.sourceId = QStringLiteral("updates");
    ai.artifacts.first().versions = {crossRelease};
    QVERIFY(!ai.hasUpdate());

    CatalogStore store;
    store.swapCatalog({ai});
    CatalogModel model;
    model.setStore(&store);
    const QModelIndex idx = model.index(0, 0, {});
    QCOMPARE(model.data(idx, CatalogModel::StatusRole).value<CatalogModel::Status>(),
             CatalogModel::Status::IsInstalled);
    QCOMPARE(model.data(idx, CatalogModel::MetadataNoteRole).toString(),
             QStringLiteral("Installed version is newer than repository metadata"));
}

// §7 row 3 — one repo cached, one repo missing its metadata
void EdgeCasesTest::partialRpmMdCacheTolerated()
{
    QTemporaryDir tmp;
    const QString cached = tmp.path() + QStringLiteral("/cached-repo-0123456789abcdef/repodata");
    const QString empty = tmp.path() + QStringLiteral("/empty-repo-0123456789abcdef/repodata");
    QDir().mkpath(cached);
    QDir().mkpath(empty);
    QVERIFY(writeGzip(cached + QStringLiteral("/primary.xml.gz"), QByteArray(PRIMARY_XML)));

    QString error;
    const auto out = rpmMdCandidates({tmp.path()}, &error);
    QCOMPARE(out.size(), 1); // only the cached repo contributes
    QCOMPARE(out.first().name, QStringLiteral("cachedapp"));
    QCOMPARE(out.first().repo, QStringLiteral("cached-repo"));
    QVERIFY2(error.isEmpty(), qPrintable(error)); // partial cache is not an error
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

    // refresh: same rpm package now resolves to an AppStream component —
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
