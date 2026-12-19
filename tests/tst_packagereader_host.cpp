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
    void packageKitEnumeratesInstalledPackages();
    void flatpakEnumeratesRefsAndRemotes();
    void appstreamMetadataExtracted();

};

void PackageReaderHostTest::packageKitEnumeratesInstalledPackages()
{
    if (!PackageKit::Daemon::isRunning())
        QSKIP("PackageKitQt does not report the daemon as running");
    const auto roles = PackageKit::Daemon::roles();
    const qulonglong getPackagesMask = qulonglong{1} << PackageKit::Transaction::RoleGetPackages;
    if (!(roles & getPackagesMask))
        QSKIP("PackageKit backend does not support GetPackages");

    PackageKitReader reader;
    QSignalSpy ready(&reader, &PackageKitReader::packagesReady);
    reader.readPackages();
    QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty(), 120000);
    QCOMPARE(ready.size(), 1);
    if (!ready.first().at(0).toBool()) {
        const QString error = ready.first().at(3).toString();
        if (error.contains(QLatin1String("does not support installed-package enumeration"))
            || error.contains(QLatin1String("Could not start PackageKit"))) {
            QSKIP(qPrintable(error));
        }
        QFAIL(qPrintable(error));
    }

    const QString candidateError = ready.first().at(3).toString();
    if (candidateError.contains(QLatin1String("does not support the NotInstalled filter")))
        QSKIP(qPrintable(candidateError));
    QVERIFY2(candidateError.isEmpty(), qPrintable(candidateError));

    const auto installed = qvariant_cast<QVector<InstalledPackage>>(ready.first().at(1));
    const auto available = qvariant_cast<QVector<InstalledPackage>>(ready.first().at(2));
    QVERIFY(!installed.isEmpty());
    for (const InstalledPackage &package : installed) {
        QVERIFY(!package.name.isEmpty());
        QVERIFY(!package.packageId.isEmpty());
        QCOMPARE(package.packageId.split(QLatin1Char(';')).size(), 4);
        QCOMPARE(package.name, package.packageId.section(QLatin1Char(';'), 0, 0));
    }
    for (const InstalledPackage &package : available) {
        QVERIFY(!package.name.isEmpty());
        QVERIFY(!package.packageId.isEmpty());
        QCOMPARE(package.packageId.split(QLatin1Char(';')).size(), 4);
        QCOMPARE(package.name, package.packageId.section(QLatin1Char(';'), 0, 0));
    }
}

void PackageReaderHostTest::flatpakEnumeratesRefsAndRemotes()
{
    QVector<InstalledFlatpakRef> refs;
    QString error;
    // success means "enumeration ran"; zero refs is a valid host state
    QVERIFY2(flatpakInstalledRefs(&refs, &error), qPrintable(error));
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
