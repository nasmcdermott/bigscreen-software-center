/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    HOST INTEGRATION TESTS (ctest label `host`) — exercise PackageKit,
    AppStream and real Flatpak installations on this machine.

    These are NOT part of the gating unit suite:
        ctest -LE host        # standard gate
        ctest -L host         # host integration only

    They assert read-only behavior against whatever is installed here, so
    they must be tolerant of host variability: unavailable PackageKit
    capabilities or Flatpak installations are skips, never failures. No test refreshes,
    downloads, or mutates anything (D3 boundary).
*/

#include <QtTest/QtTest>

#include "catalog/appstreampool.h"
#include "catalog/packagereader.h"
#include "catalog/packagekitreader.h"

#include <PackageKit/Daemon>
#include <PackageKit/Transaction>
#include <QSignalSpy>

using namespace Catalog;

class PackageReaderHostTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void packageKitReturnsAuthoritativeUpdates();
    void packageKitResolvesClaimedNames();
    void flatpakEnumeratesRefsAndRemotes();
    void appstreamMetadataExtracted();

};

void PackageReaderHostTest::packageKitReturnsAuthoritativeUpdates()
{
    // NOTE: no isRunning() pre-check here. PackageKitQt resolves the daemon's
    // service owner asynchronously, so an immediate isRunning() read is a
    // false negative even when packagekitd is on the system bus. PackageKitReader
    // waits (bounded) for isRunningChanged itself and reports honestly if the
    // daemon never appears.
    PackageKitReader reader;
    QSignalSpy ready(&reader, &PackageKitReader::updatesReady);
    reader.readPackages();
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), 120000);
    QCOMPARE(ready.size(), 1);
    if (!ready.first().at(0).toBool()) {
        const QString error = ready.first().at(2).toString();
        if (error.contains(QLatin1String("Could not start PackageKit"))
            || error.contains(QLatin1String("timed out"))) {
            QSKIP(qPrintable(error));
        }
        QFAIL(qPrintable(error));
    }

    // The update set is whatever the backend says: on a fully up-to-date
    // host it is legitimately EMPTY, so emptiness is not a failure.
    const auto updates = qvariant_cast<QVector<InstalledPackage>>(ready.first().at(1));
    for (const InstalledPackage &package : updates) {
        QVERIFY(!package.name.isEmpty());
        QVERIFY(!package.packageId.isEmpty());
        QVERIFY(package.updateCandidate);
        QCOMPARE(package.packageId.split(QLatin1Char(';')).size(), 4);
        QCOMPARE(package.name, package.packageId.section(QLatin1Char(';'), 0, 0));
        // GetUpdates carries the update type in the data field, never an
        // installed marker — update candidates are not installations.
        QVERIFY2(!PackageKitReader::isInstalled(package),
                 qPrintable(package.packageId));
    }
}

// Discover parity: the catalog resolves exactly the package names AppStream
// claims instead of enumerating every package (one D-Bus signal per package
// gets the peer disconnected by the broker on busy hosts). This exercises
// the bounded resolve path against the real backend, including the
// installed-state marker in the package-ID data field.
void PackageReaderHostTest::packageKitResolvesClaimedNames()
{
    PackageKitReader reader;
    QSignalSpy resolved(&reader, &PackageKitReader::candidatesReady);
    reader.resolveCandidates({QStringLiteral("glibc")}); // installed on any Fedora host
    QTRY_VERIFY_WITH_TIMEOUT(!resolved.isEmpty(), 120000);
    QCOMPARE(resolved.size(), 1);
    if (!resolved.first().at(0).toBool())
        QSKIP(qPrintable(resolved.first().at(2).toString()));
    const auto packages = qvariant_cast<QVector<InstalledPackage>>(resolved.first().at(1));
    QVERIFY(!packages.isEmpty());
    bool someInstalled = false;
    for (const InstalledPackage &package : packages) {
        QCOMPARE(package.name, QStringLiteral("glibc"));
        QCOMPARE(package.packageId.split(QLatin1Char(';')).size(), 4);
        someInstalled = someInstalled || PackageKitReader::isInstalled(package);
    }
    QVERIFY2(someInstalled, "resolve() must carry installed markers for installed packages");
}

void PackageReaderHostTest::flatpakEnumeratesRefsAndRemotes()
{
    QVector<InstalledFlatpakRef> refs;
    QString error;
    QString updateError;
    // success means installed-state enumeration ran; zero refs is valid.
    QVERIFY2(flatpakInstalledRefs(&refs, &error, &updateError), qPrintable(error));
    if (!updateError.isEmpty())
        qInfo() << "Flatpak update query unavailable:" << updateError;
    for (const InstalledFlatpakRef &r : refs) {
        QVERIFY(r.name.contains(QLatin1Char('.')));
        QVERIFY(r.kindLabel == QLatin1String("app") || r.kindLabel == QLatin1String("runtime"));
        QVERIFY(!r.branch.isEmpty());
    }

    QVector<FlatpakRemoteState> remotes;
    QVERIFY2(flatpakRemotes(&remotes, &error), qPrintable(error));
    for (const FlatpakRemoteState &r : remotes) {
        QVERIFY(!r.id.isEmpty());
        if (!r.disabled && !r.url.isEmpty())
            // http(s), file and oci+https registry schemes are all seen on
            // real Fedora hosts
            QVERIFY(r.url.startsWith(QStringLiteral("http"))
                    || r.url.startsWith(QStringLiteral("file"))
                    || r.url.startsWith(QStringLiteral("oci+")));
    }
}

void PackageReaderHostTest::appstreamMetadataExtracted()
{
    Catalog::AppStreamPool pool;
    QString error;
    QVERIFY2(pool.load(&error), qPrintable(error));
    const auto &entries = pool.desktopAppEntries();
    QVERIFY(!entries.isEmpty());

    // M2 task 1 acceptance: the real pool yields descriptions and icon
    // candidates for a healthy share of desktop apps (LOCAL state only).
    int withDescription = 0;
    int withIcon = 0;
    int withLicense = 0;
    for (const auto &e : entries) {
        if (!e.description.isEmpty())
            ++withDescription;
        if (!e.iconThemeNames.isEmpty() || !e.iconFilePaths.isEmpty())
            ++withIcon;
        if (!e.projectLicense.isEmpty())
            ++withLicense;
    }
    const int total = entries.size();
    qInfo() << "pool entries:" << total << "withDescription:" << withDescription
            << "withIcon:" << withIcon << "withLicense:" << withLicense;
    QVERIFY(withDescription > total / 2);           // descriptions are ubiquitous
    QVERIFY(withIcon > total / 4);                  // icons common but not universal
    QVERIFY(withLicense > total / 4);

    // no network sources ever enter the icon candidate lists
    for (const auto &e : entries) {
        for (const auto &p : e.iconFilePaths)
            QVERIFY2(!p.startsWith(QLatin1String("http")), qPrintable(p));
    }
}

QTEST_MAIN(PackageReaderHostTest)
#include "tst_packagereader_host.moc"
