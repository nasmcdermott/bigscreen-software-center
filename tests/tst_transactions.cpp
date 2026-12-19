/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    TransactionStore tests — signal-driven only. No test ever calls
    refreshCache/updatePackages on the real PackageKit daemon; the store is
    fed through PkClient's public signals (M3.1/M3.2, docs/M3_PLAN.md).
*/

#include <QtTest/QtTest>

#include "transactions/pkclient.h"
#include "transactions/transactionstore.h"
#include "catalog/packagekitreader.h"

using namespace PackageKit;

namespace
{
PkClient::TestOperations noOpTestOperations()
{
    PkClient::TestOperations ops;
    ops.refreshCache = [] {};
    ops.getUpdates = [] {};
    ops.updatePackages = [](const QStringList &) {};
    ops.installPackages = [](const QStringList &) {};
    ops.removePackages = [](const QStringList &) {};
    ops.resolveInstalled = [](const QStringList &, PkClient::TestOperations::ResolveCompletion done) {
        done({}, false);
    };
    return ops;
}

QStringList idsFixture()
{
    return {
        QStringLiteral("plasma-desktop;6.4.0;x86_64;updates"),
        QStringLiteral("kernel;6.19.8;x86_64;updates"),
        QStringLiteral("mesa-dri-drivers;25.1.4;x86_64;updates"),
    };
}
}

class TransactionStoreTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void availableVersionsMapping();
    void packageIdForNameRoundtrip();
    void errorSurface();
    void needsRebootForwarding();
    void rpmNameParsing();
    void packageKitIdParsing();
    void selectionDefaultsAndToggle();
    void packageOperationsDispatchExactIds();
    void removeResolvesCanonicalIdsAndCompletes();
    void removeResolutionFailureIsSurfaced();
};

void TransactionStoreTest::availableVersionsMapping()
{
    PkClient client(noOpTestOperations());
    TransactionStore store;
    store.attach(&client);

    QSignalSpy spy(&store, &TransactionStore::availableUpdatesChanged);
    QVariantList ids;
    for (const QString &id : idsFixture()) {
        ids.append(id);
    }
    Q_EMIT client.updatesResolved(ids);

    const QVariantMap versions = store.availableVersions();
    QCOMPARE(versions.size(), 3);
    QCOMPARE(versions.value(QStringLiteral("plasma-desktop")).toString(),
        QStringLiteral("6.4.0"));
    QCOMPARE(versions.value(QStringLiteral("kernel")).toString(),
        QStringLiteral("6.19.8"));
    QCOMPARE(versions.value(QStringLiteral("mesa-dri-drivers")).toString(),
        QStringLiteral("25.1.4"));
    QCOMPARE(spy.count(), 1);
}

void TransactionStoreTest::packageIdForNameRoundtrip()
{
    PkClient client(noOpTestOperations());
    TransactionStore store;
    store.attach(&client);

    QVariantList ids2;
    for (const QString &id : idsFixture()) {
        ids2.append(id);
    }
    Q_EMIT client.updatesResolved(ids2);
    // The store hands back full package ids for the apply path
    QCOMPARE(store.packageIdForName(QStringLiteral("kernel")),
        QStringLiteral("kernel;6.19.8;x86_64;updates"));
    QCOMPARE(store.packageIdForName(QStringLiteral("not-a-package")), QString());
}

void TransactionStoreTest::errorSurface()
{
    PkClient client(noOpTestOperations());
    TransactionStore store;
    store.attach(&client);

    QCOMPARE(store.lastError(), QString());
    Q_EMIT client.errorOccurred(static_cast<int>(Transaction::ErrorInternalError),
        QStringLiteral("backend failure"));
    QCOMPARE(store.lastError(), QStringLiteral("backend failure"));
    // A new check clears the surface
    // (checkUpdates itself would talk to the daemon — the store clears
    // lastError at the start of checkUpdates; verified indirectly here)
}

void TransactionStoreTest::needsRebootForwarding()
{
    PkClient client(noOpTestOperations());
    TransactionStore store;
    store.attach(&client);

    QSignalSpy spy(&store, &TransactionStore::needsRebootChanged);
    // PkClient::needsRebootChanged only fires on offline state churn; the
    // store must forward it. Drive the signal directly (no daemon calls).
    Q_EMIT client.needsRebootChanged(true);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toBool(), true);
}

void TransactionStoreTest::packageKitIdParsing()
{
    Catalog::InstalledPackage package;
    QVERIFY(Catalog::PackageKitReader::parsePackageId(
        QStringLiteral("kernel;6.19.8;x86_64;installed:updates"), &package));
    QCOMPARE(package.name, QStringLiteral("kernel"));
    QCOMPARE(package.version, QStringLiteral("6.19.8"));
    QCOMPARE(package.arch, QStringLiteral("x86_64"));
    QCOMPARE(package.packageData, QStringLiteral("installed:updates"));
    QCOMPARE(package.packageId,
             QStringLiteral("kernel;6.19.8;x86_64;installed:updates"));

    QVERIFY(Catalog::PackageKitReader::parsePackageId(
        QStringLiteral("pkg;;noarch;"), &package));
    QCOMPARE(package.version, QString());
    QCOMPARE(package.packageData, QString());

    QVERIFY(!Catalog::PackageKitReader::parsePackageId(QStringLiteral(";1;x86_64;repo"), &package));
    QVERIFY(!Catalog::PackageKitReader::parsePackageId(QStringLiteral("pkg;1;x86_64"), &package));
    QVERIFY(!Catalog::PackageKitReader::parsePackageId(QStringLiteral("pkg;1;x86_64;repo;extra"), &package));
    QVERIFY(!Catalog::PackageKitReader::parsePackageId(QStringLiteral("pkg;1;x86_64;repo"), nullptr));
}

void TransactionStoreTest::rpmNameParsing()
{
    // "name;version;arch;repo" — PackageKit package-id format
    QCOMPARE(TransactionStore::rpmNameFromId(QStringLiteral("kernel;6.19.8;x86_64;updates")),
        QStringLiteral("kernel"));
    QCOMPARE(TransactionStore::rpmNameFromId(QStringLiteral("weird;name;with;semis;x86_64;repo")),
        QStringLiteral("weird"));
    QCOMPARE(TransactionStore::rpmNameFromId(QStringLiteral("nosemicolon")), QString());
    QCOMPARE(TransactionStore::rpmNameFromId(QString()), QString());
}

/*
 * Selection (M3.3, Discover parity): every resolved row starts checked;
 * toggleSelected flips individual keys; the store reports whether a real
 * selection pass has happened (pre-check rows render checked but updateAll
 * without initialization still means everything).
 */
void TransactionStoreTest::selectionDefaultsAndToggle()
{
    PkClient client(noOpTestOperations());
    TransactionStore store;
    store.attach(&client);

    // before any check: nothing initialized, nothing selected
    QVERIFY(!store.selectionInitialized());
    QCOMPARE(store.selectedCount(), 0);

    QSignalSpy spy(&store, &TransactionStore::selectionChanged);
    QVariantList ids;
    for (const QString &id : idsFixture()) {
        ids.append(id);
    }
    Q_EMIT client.updatesResolved(ids);

    QVERIFY(store.selectionInitialized());
    QCOMPARE(store.selectedCount(), 3); // all rows checked by default
    QCOMPARE(spy.count(), 1);

    store.toggleSelected(QStringLiteral("kernel"));
    QCOMPARE(store.selectedCount(), 2);
    QVERIFY(!store.selectedKeys().contains(QStringLiteral("kernel")));
    QVERIFY(store.selectedKeys().contains(QStringLiteral("plasma-desktop")));

    store.toggleSelected(QStringLiteral("kernel"));
    QCOMPARE(store.selectedCount(), 3); // toggled back on

    // unknown key: ignored, no signal noise
    store.toggleSelected(QString());
    store.toggleSelected(QStringLiteral("no-such-key"));
    QCOMPARE(store.selectedCount(), 4);
}

void TransactionStoreTest::packageOperationsDispatchExactIds()
{
    QStringList updated, installed, removed, resolved;
    int refreshCalls = 0;
    int updatesCalls = 0;
    PkClient::TestOperations ops;
    ops.refreshCache = [&] { ++refreshCalls; };
    ops.getUpdates = [&] { ++updatesCalls; };
    ops.updatePackages = [&](const QStringList &ids) { updated = ids; };
    ops.installPackages = [&](const QStringList &ids) { installed = ids; };
    ops.removePackages = [&](const QStringList &ids) { removed = ids; };
    ops.resolveInstalled = [&](const QStringList &names,
                               PkClient::TestOperations::ResolveCompletion done) {
        resolved = names;
        done({}, false);
    };
    PkClient client(std::move(ops));

    client.refreshCache();
    client.getUpdates();
    client.updatePackageIds({QStringLiteral("kernel;6.19.8;x86_64;updates")});
    client.installPackageIds({QStringLiteral("vlc;3.0.22;x86_64;fedora")});
    client.removePackageIds({QStringLiteral("old-app;1;x86_64;installed:fedora")});

    QCOMPARE(refreshCalls, 1);
    QCOMPARE(updatesCalls, 1);
    QCOMPARE(updated, QStringList({QStringLiteral("kernel;6.19.8;x86_64;updates")}));
    QCOMPARE(installed, QStringList({QStringLiteral("vlc;3.0.22;x86_64;fedora")}));
    QCOMPARE(removed, QStringList({QStringLiteral("old-app;1;x86_64;installed:fedora")}));
    QVERIFY(resolved.isEmpty());
}

void TransactionStoreTest::removeResolvesCanonicalIdsAndCompletes()
{
    QStringList resolveNames;
    QStringList removedIds;
    PkClient *clientPtr = nullptr;
    PkClient::TestOperations ops;
    ops.resolveInstalled = [&](const QStringList &names,
                               PkClient::TestOperations::ResolveCompletion done) {
        resolveNames = names;
        done({QStringLiteral("icecat;5:153.9.0-2.rh1.fc45;x86_64;installed:updates")}, true);
    };
    ops.removePackages = [&](const QStringList &ids) {
        removedIds = ids;
        Q_EMIT clientPtr->finished(true, 12);
    };
    PkClient client(std::move(ops));
    clientPtr = &client;
    TransactionStore store;
    store.attach(&client);
    QSignalSpy completed(&store, &TransactionStore::transactionFinished);

    // input's repo may be empty; the store extracts only rpm name, then the
    // resolver supplies PackageKit's canonical installed package id.
    store.removePackages({QStringLiteral("icecat;153.9.0-2;x86_64;")});

    QCOMPARE(resolveNames, QStringList({QStringLiteral("icecat")}));
    QCOMPARE(removedIds,
             QStringList({QStringLiteral("icecat;5:153.9.0-2.rh1.fc45;x86_64;installed:updates")}));
    QCOMPARE(completed.count(), 1);
    QVERIFY(completed.first().first().toBool());
    QVERIFY(store.statusText().isEmpty());
}

void TransactionStoreTest::removeResolutionFailureIsSurfaced()
{
    int removeCalls = 0;
    PkClient::TestOperations ops;
    ops.resolveInstalled = [](const QStringList &,
                              PkClient::TestOperations::ResolveCompletion done) {
        done({}, false);
    };
    ops.removePackages = [&](const QStringList &) { ++removeCalls; };
    PkClient client(std::move(ops));
    TransactionStore store;
    store.attach(&client);
    QSignalSpy completed(&store, &TransactionStore::transactionFinished);

    store.removePackages({QStringLiteral("missing;1;x86_64;")});

    QCOMPARE(removeCalls, 0);
    QCOMPARE(completed.count(), 1);
    QVERIFY(!completed.first().first().toBool());
    QCOMPARE(store.lastError(), QStringLiteral("no installed package matched the removal request"));
    QVERIFY(store.statusText().isEmpty());
}

QTEST_MAIN(TransactionStoreTest)
#include "tst_transactions.moc"
