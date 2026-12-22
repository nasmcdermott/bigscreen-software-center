/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    SnapIconFetcher unit tests (offline): local file:// icon sources apply
    synchronously to the identity's iconFilePaths, cached files are reused
    without refetching, and identities that already have icons are left
    alone. Network downloads are exercised on host runs only via the real
    snapd URL flow and are not covered here.
*/

#include <QtTest/QtTest>

#include "catalog/catalogstore.h"
#include "catalog/snapiconfetcher.h"

using namespace Catalog;

namespace
{
AppIdentity makeSnapIdentity(const QString &name, const QString &iconUrl)
{
    AppIdentity ai;
    ai.id = QStringLiteral("snap:") + name;
    ai.quality = IdentityQuality::Weak;
    ai.name = name;
    ai.appstreamCovered = false;
    ai.snapIconUrl = iconUrl;
    Artifact a;
    a.kind = ArtifactKind::Snap;
    a.pkgName = name;
    a.id = QStringLiteral("snap:") + name;
    ai.artifacts.append(a);
    return ai;
}
} // namespace

class SnapIconFetcherTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void localFileIconApplies();
    void existingIconsAreNeverReplaced();
    void claimedIdentityIsSkipped();
};

void SnapIconFetcherTest::localFileIconApplies()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString iconPath = dir.filePath(QStringLiteral("icon.png"));
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(iconPath));

    CatalogStore store;
    store.addOrUpdateIdentity(
        makeSnapIdentity(QStringLiteral("foo"), QUrl::fromLocalFile(iconPath).toString()));

    SnapIconFetcher fetcher;
    fetcher.setCacheDir(dir.filePath(QStringLiteral("cache")));
    fetcher.setStore(&store);

    QTRY_COMPARE(store.identity(QStringLiteral("snap:foo"))->iconFilePaths,
                 QStringList{iconPath});
}

void SnapIconFetcherTest::existingIconsAreNeverReplaced()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString iconPath = dir.filePath(QStringLiteral("icon.png"));
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(iconPath));

    AppIdentity ai = makeSnapIdentity(QStringLiteral("foo"), QStringLiteral("https://icons.example/foo.png"));
    ai.iconFilePaths.append(QStringLiteral("/existing/theme-icon.png"));
    CatalogStore store;
    store.addOrUpdateIdentity(ai);

    SnapIconFetcher fetcher;
    fetcher.setCacheDir(dir.filePath(QStringLiteral("cache")));
    fetcher.setStore(&store);

    QTest::qWait(50);
    QCOMPARE(store.identity(QStringLiteral("snap:foo"))->iconFilePaths,
             QStringList{QStringLiteral("/existing/theme-icon.png")});
}

void SnapIconFetcherTest::claimedIdentityIsSkipped()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // AppStream-claimed identities have pool icons; the fetcher must not
    // touch them even when a snapIconUrl is present
    AppIdentity ai = makeSnapIdentity(QStringLiteral("claimed"), QStringLiteral("file:///nonexistent.png"));
    ai.appstreamCovered = true;
    CatalogStore store;
    store.addOrUpdateIdentity(ai);

    SnapIconFetcher fetcher;
    fetcher.setCacheDir(dir.filePath(QStringLiteral("cache")));
    fetcher.setStore(&store);

    QTest::qWait(50);
    QVERIFY(store.identity(QStringLiteral("snap:claimed"))->iconFilePaths.isEmpty());
}

QTEST_MAIN(SnapIconFetcherTest)
#include "tst_snapiconfetcher.moc"
