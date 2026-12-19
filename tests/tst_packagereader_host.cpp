/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    HOST INTEGRATION TESTS (ctest label `host`) — exercise the real rpmdb
    and real Flatpak installations on this machine.

    These are NOT part of the gating unit suite:
        ctest -LE host        # standard gate
        ctest -L host         # host integration only

    They assert read-only behavior against whatever is installed here, so
    they must be tolerant of host variability: absence of rpmdb or of any
    Flatpak installation is a skip, never a failure. No test refreshes,
    downloads, or mutates anything (D3 boundary).
*/

#include <QtTest/QtTest>

#include "catalog/appstreampool.h"
#include "catalog/packagereader.h"

#include <QFile>

using namespace Catalog;

class PackageReaderHostTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void rpmReadsInstalledPackages();
    void flatpakEnumeratesRefsAndRemotes();
    void appstreamMetadataExtracted();

private:
    static bool rpmDbPresent() { return QFile::exists(QStringLiteral("/var/lib/rpm")); }
};

void PackageReaderHostTest::rpmReadsInstalledPackages()
{
    if (!rpmDbPresent()) {
        QSKIP("no rpmdb on this host");
    }
    QVector<InstalledPackage> packages;
    QString error;
    QVERIFY2(rpmInstalledPackages(&packages, &error), qPrintable(error));
    QVERIFY(!packages.isEmpty()); // a Fedora machine always has packages

    // spot-checks: core packages must be present with full identity; some
    // oddities (e.g. gpg-pubkey entries) may lack arch — tolerate them, but
    // the overwhelming majority must be complete
    int complete = 0;
    bool hasRpm = false, hasGlibc = false;
    for (const InstalledPackage &p : packages) {
        if (p.name == QLatin1String("rpm"))
            hasRpm = true;
        if (p.name == QLatin1String("glibc"))
            hasGlibc = true;
        if (!p.version.isEmpty() && !p.arch.isEmpty())
            ++complete;
    }
    QVERIFY(hasRpm);
    QVERIFY(hasGlibc);
    QVERIFY2(complete > packages.size() * 95 / 100,
             "expected >95% of packages to have version and arch");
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
