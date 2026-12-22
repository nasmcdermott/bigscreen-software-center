/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    HOST INTEGRATION TEST (ctest label `host`) — the assembler against the
    real AppStream pool, PackageKit package state and Flatpak installations.

    Not part of the gating unit suite. Network-free behavior of the pool
    load is verified separately with strace during task acceptance.
*/

#include <QtTest/QtTest>

#include "catalog/assembler.h"
#include "catalog/catalogstore.h"
#include "catalog/packagereader.h"
#include "catalog/packagekitreader.h"

#include <QSignalSpy>
#include <QSet>

using namespace Catalog;

class AssemblerHostTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void assemblerProducesRealCatalog();
    void coalescesConcurrentRequests();
    void rebuildWithSameDataIsNoOp();
};

void AssemblerHostTest::initTestCase()
{
    PackageKitReader reader;
    QSignalSpy ready(&reader, &PackageKitReader::updatesReady);
    reader.readPackages();
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), 120000);
    if (!ready.first().at(0).toBool())
        QSKIP(qPrintable(ready.first().at(2).toString()));
}

void AssemblerHostTest::assemblerProducesRealCatalog()
{
    CatalogStore store;
    CatalogAssembler assembler(&store);

    QSignalSpy finishedSpy(&assembler, &CatalogAssembler::finished);
    assembler.assemble();
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() >= 1, 120000); // first pool load can be slow (cache building)

    QCOMPARE(finishedSpy.size(), 1);
    const auto args = finishedSpy.first();
    QVERIFY2(args.at(0).toBool(), qPrintable(args.at(1).toString())); // error text if failed

    const auto identities = store.identities();
    QVERIFY(identities.size() > 50); // Fedora 45 has hundreds of desktop apps

    // identity sanity: non-empty ids, unique, deterministic quality fields
    QSet<QString> ids;
    for (const AppIdentity &ai : identities) {
        QVERIFY(!ai.id.isEmpty());
        QVERIFY(!ids.contains(ai.id)); // acceptance: no accidental merges
        ids.insert(ai.id);
        if (ai.quality == IdentityQuality::Ambiguous)
            QVERIFY(!ai.ambiguousCandidates.isEmpty());
    }

    // known-application resolution (plan task 4): firefox is installed
    // and covered by appstream metadata. Installed state comes from the
    // stage-2 resolve() markers (no D-Bus enumeration — the broker
    // disconnects peers flooded by getPackages), so the identity must
    // carry a native installation.
    // (component id has no .desktop suffix — accept either spelling or the
    // weak fallback)
    QVERIFY(store.contains(QStringLiteral("org.mozilla.firefox"))
            || store.contains(QStringLiteral("org.mozilla.firefox.desktop"))
            || store.contains(QStringLiteral("pkg:firefox")));

    // Native installed state surfaces as PackageKit installations on
    // AppStream-anchored identities (resolve markers), and every installed
    // Flatpak app ref surfaces as SOME identity (strong component id or
    // weak flatpak: fallback).
    int installedNativeArtifacts = 0;
    for (const AppIdentity &ai : identities) {
        for (const Installation &installation : ai.installations) {
            if (installation.kind == ArtifactKind::PackageKit)
                ++installedNativeArtifacts;
        }
    }
    QVERIFY(installedNativeArtifacts > 0);
    bool someStrong = false;
    for (const AppIdentity &ai : identities) {
        if (ai.quality == IdentityQuality::Strong && ai.appstreamCovered)
            someStrong = true;
    }
    QVERIFY(someStrong);

    // every installed Flatpak app ref surfaces as SOME identity (strong
    // component id or weak flatpak: fallback)
    QVector<InstalledFlatpakRef> refs;
    QString flatpakError;
    QVERIFY2(flatpakInstalledRefs(&refs, &flatpakError),
             qPrintable(flatpakError));
    for (const InstalledFlatpakRef &ref : refs) {
        if (ref.kindLabel != QLatin1String("app"))
            continue;
        const bool strong = store.contains(ref.name);
        const bool weak = store.contains(QStringLiteral("flatpak:%1:%2").arg(ref.remote, ref.name));
        QVERIFY2(strong || weak,
                 qPrintable(QStringLiteral("installed flatpak app %1 vanished").arg(ref.name)));
    }
}

// task 6 (plan §6.7): at most one build at a time; requests arriving during
// a running build coalesce into exactly ONE follow-up build.
void AssemblerHostTest::coalescesConcurrentRequests()
{
    CatalogStore store;
    CatalogAssembler assembler(&store);

    QSignalSpy finishedSpy(&assembler, &CatalogAssembler::finished);
    assembler.assemble();
    assembler.assemble(); // during the running build → dirty flag
    assembler.assemble(); // still the same build → coalesced, not queued

    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() >= 1, 120000); // build 1
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() >= 2, 120000); // coalesced follow-up build
    QCOMPARE(finishedSpy.size(), 2); // exactly one follow-up, not three

    for (int i = 0; i < finishedSpy.size(); ++i)
        QVERIFY2(finishedSpy.at(i).at(0).toBool(),
                 qPrintable(finishedSpy.at(i).at(1).toString()));
}

// task 6 (D2/no-op swap): a rebuild over unchanged system state must swap
// in identical content — the store emits no change records, so models stay
// untouched and focus cannot be disturbed by background refreshes.
void AssemblerHostTest::rebuildWithSameDataIsNoOp()
{
    CatalogStore store;
    CatalogAssembler assembler(&store);

    QSignalSpy finishedSpy(&assembler, &CatalogAssembler::finished);
    assembler.assemble();
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() >= 1, 120000);
    QVERIFY(finishedSpy.first().at(0).toBool());

    QSignalSpy added(&store, &CatalogStore::identityAdded);
    QSignalSpy removed(&store, &CatalogStore::identityRemoved);
    QSignalSpy changed(&store, &CatalogStore::identityChanged);
    QSignalSpy artifacts(&store, &CatalogStore::identityArtifactsChanged);
    QSignalSpy installations(&store, &CatalogStore::identityInstallationsChanged);

    assembler.assemble();
    QTRY_VERIFY_WITH_TIMEOUT(finishedSpy.size() >= 2, 120000);
    QCOMPARE(finishedSpy.size(), 2);

    QCOMPARE(added.size(), 0);
    QCOMPARE(removed.size(), 0);
    QCOMPARE(changed.size(), 0);
    QCOMPARE(artifacts.size(), 0);
    QCOMPARE(installations.size(), 0);
}

QTEST_MAIN(AssemblerHostTest)
#include "tst_assembler_host.moc"
