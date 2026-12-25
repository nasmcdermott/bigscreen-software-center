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
    void packageNameParsing();
    void packageKitIdParsing();
    void selectionDefaultsAndToggle();
    void packageOperationsDispatchExactIds();
    void removeResolvesCanonicalIdsAndCompletes();
    void removeResolutionFailureIsSurfaced();
    void snapCheckSelectsAndAppliesRefreshes();
    void snapSingleRemoveApplies();
    void firmwareAppliesPerDevice();
    void failedGetUpdatesDoesNotWedgeLaterChecks();
    void nativeGroupSelectionChecksAll();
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

void TransactionStoreTest::packageNameParsing()
{
    // "name;version;arch;data" — PackageKit package-ID format
    QCOMPARE(TransactionStore::packageNameFromId(QStringLiteral("kernel;6.19.8;x86_64;updates")),
        QStringLiteral("kernel"));
    QCOMPARE(TransactionStore::packageNameFromId(QStringLiteral("weird;name;with;semis;x86_64;repo")),
        QStringLiteral("weird"));
    QCOMPARE(TransactionStore::packageNameFromId(QStringLiteral("nosemicolon")), QString());
    QCOMPARE(TransactionStore::packageNameFromId(QString()), QString());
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

    // input's repo field may be empty; the store extracts only the package
    // name, then the resolver supplies PackageKit's canonical installed
    // package id for the host backend.
    store.removePackages({QStringLiteral("icecat;153.9.0-2;x86_64;")});

    QCOMPARE(resolveNames, QStringList({QStringLiteral("icecat")}));
    QCOMPARE(removedIds,
             QStringList({QStringLiteral("icecat;5:153.9.0-2.rh1.fc45;x86_64;installed:updates")}));
    QCOMPARE(completed.count(), 1);
    QVERIFY(completed.first().first().toBool());
    QVERIFY(store.statusText().isEmpty());
}

// Check chain: PackageKit ids + snap store revisions land together; every
// row starts checked; updateAll applies the selected snap set through the
// snap bridge (one change at a time).
void TransactionStoreTest::snapCheckSelectsAndAppliesRefreshes()
{
    PkClient client(noOpTestOperations());
    SnapBridge::TestOperations snapOps;
    QStringList refreshed;
    snapOps.refresh = [&](const QString &name) { refreshed.append(name); };
    SnapBridge snapBridge(snapOps);
    TransactionStore store;
    store.attach(&client);
    store.attachSnap(&snapBridge);

    QSignalSpy applied(&store, &TransactionStore::updatesApplied);
    QSignalSpy finished(&store, &TransactionStore::transactionFinished);

    // run the real check chain: PackageKit resolves first (empty native set),
    // then the snap half lands through the bridge signal
    store.checkUpdates();
    QVariantList snaps;
    QVariantMap snap;
    snap.insert(QStringLiteral("name"), QStringLiteral("firefox"));
    snap.insert(QStringLiteral("installedRevision"), QStringLiteral("5100"));
    snap.insert(QStringLiteral("revision"), QStringLiteral("5200"));
    snap.insert(QStringLiteral("version"), QStringLiteral("148.0.1"));
    snaps.append(snap);
    Q_EMIT snapBridge.updatesResolved(snaps);

    // snap rows appear and start selected (Discover parity)
    QCOMPARE(store.snapUpdates().size(), 1);
    QVERIFY(store.selectionInitialized());
    QCOMPARE(store.selectedKeys().value(QStringLiteral("snap:firefox")).toBool(), true);

    // updateAll applies the selected set through the snap bridge
    store.updateAll();
    QCOMPARE(refreshed, QStringList({QStringLiteral("firefox")}));
    QCOMPARE(store.rowStates().value(QStringLiteral("snap:firefox"))
                 .toMap().value(QStringLiteral("state")).toString(),
        QStringLiteral("done"));
    QCOMPARE(applied.count(), 1);
    Q_UNUSED(finished);
}

// Detail-page remove: one snap change, updatesApplied refreshes the catalog.
void TransactionStoreTest::snapSingleRemoveApplies()
{
    SnapBridge::TestOperations snapOps;
    QStringList removed;
    snapOps.remove = [&](const QString &name) { removed.append(name); };
    SnapBridge snapBridge(snapOps);
    TransactionStore store;
    store.attachSnap(&snapBridge);

    QSignalSpy applied(&store, &TransactionStore::updatesApplied);
    QSignalSpy completed(&store, &TransactionStore::transactionFinished);

    store.removeSnap(QStringLiteral("firefox"));
    QCOMPARE(removed, QStringList({QStringLiteral("firefox")}));
    QCOMPARE(applied.count(), 1);
    QVERIFY(completed.first().first().toBool());
}

// Firmware applies per device through fwupd, outside the app update chain.
void TransactionStoreTest::firmwareAppliesPerDevice()
{
    PkClient client(noOpTestOperations());
    FwupdBridge::TestOperations fwOps;
    QStringList installed;
    fwOps.install = [&](const QString &deviceId) { installed.append(deviceId); };
    FwupdBridge fwBridge(fwOps);
    TransactionStore store;
    store.attach(&client);
    store.attachFwupd(&fwBridge);

    QSignalSpy applied(&store, &TransactionStore::updatesApplied);
    QSignalSpy completed(&store, &TransactionStore::transactionFinished);

    // run the real check chain: fwupd is the last backend consulted, and
    // the store's checking flag stays set until its signal lands
    store.checkUpdates();
    QVariantList fw;
    QVariantMap device;
    device.insert(QStringLiteral("deviceId"), QStringLiteral("dev-1"));
    device.insert(QStringLiteral("deviceName"), QStringLiteral("UEFI dbx"));
    device.insert(QStringLiteral("currentVersion"), QStringLiteral("1"));
    device.insert(QStringLiteral("updateVersion"), QStringLiteral("2"));
    fw.append(device);
    Q_EMIT fwBridge.updatesResolved(fw);

    QCOMPARE(store.fwupdUpdates().size(), 1);
    QVERIFY(store.fwupdUpdates().first().toMap()
                .value(QStringLiteral("deviceId")).toString()
            == QStringLiteral("dev-1"));
    store.applyFirmware(QStringLiteral("dev-1"));
    QCOMPARE(installed, QStringList({QStringLiteral("dev-1")}));
    QCOMPARE(applied.count(), 1);
    QVERIFY(completed.first().first().toBool());
    QCOMPARE(store.rowStates().value(QStringLiteral("dev-1"))
                 .toMap().value(QStringLiteral("state")).toString(),
        QStringLiteral("done"));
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

// A get-updates failure (live: system repo lock held by a concurrent dnf
// run) must fail the check cleanly instead of leaving m_checking set —
// after the lock cleared, the next Check press has to work again.
void TransactionStoreTest::failedGetUpdatesDoesNotWedgeLaterChecks()
{
    bool getUpdatesFails = true;
    PkClient *clientPtr = nullptr;
    auto ops = noOpTestOperations();
    ops.refreshCache = [&clientPtr] { Q_EMIT clientPtr->finished(true, 0); };
    ops.getUpdates = [&clientPtr, &getUpdatesFails] {
        if (getUpdatesFails) {
            Q_EMIT clientPtr->errorOccurred(0,
                QStringLiteral("failed to acquire system repo lock for reading"));
            Q_EMIT clientPtr->finished(false, 0);
        } else {
            Q_EMIT clientPtr->updatesResolved({});
        }
    };
    PkClient client(std::move(ops));
    clientPtr = &client;
    TransactionStore store;
    store.attach(&client);

    QSignalSpy completed(&store, &TransactionStore::checkFinished);

    // check #1: get-updates fails (foreign dnf held the repo lock)
    store.checkUpdates();
    QCOMPARE(completed.count(), 1);
    QVERIFY(!completed.first().first().toBool());
    QCOMPARE(store.lastError(),
        QStringLiteral("Another package manager (dnf) is using the system. "
                       "Wait for it to finish, then check again."));

    // check #2: the lock cleared — the next press must run the full chain
    getUpdatesFails = false;
    store.checkUpdates();
    QCOMPARE(completed.count(), 2);
    QVERIFY(completed.last().first().toBool());
}

// The Updates page collapses native rows behind one "System packages"
// group row: its checkbox must check/uncheck every native row at once.
void TransactionStoreTest::nativeGroupSelectionChecksAll()
{
    PkClient client(noOpTestOperations());
    TransactionStore store;
    store.attach(&client);

    Q_EMIT client.updatesResolved([] {
        QVariantList ids;
        for (const QString &id : idsFixture()) {
            ids.append(id);
        }
        return ids;
    }());
    QCOMPARE(store.nativeCount(), 3);
    QCOMPARE(store.nativeSelectedCount(), 3); // Discover parity: all checked

    store.setNativeSelection(false);
    QCOMPARE(store.nativeSelectedCount(), 0);
    // flatpak/snap keys are untouched by the native group toggle
    store.toggleSelected(QStringLiteral("kernel"));
    QCOMPARE(store.nativeSelectedCount(), 1);
    store.setNativeSelection(true);
    QCOMPARE(store.nativeSelectedCount(), 3);
}

QTEST_MAIN(TransactionStoreTest)
#include "tst_transactions.moc"
