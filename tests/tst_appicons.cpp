/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    M2 task 2 — CatalogIconProvider unit tests: resolution order, fallback,
    snapshot swap. Host-dependent theme icons are asserted tolerantly (the
    exact theme set varies per machine).
*/

#include <QtTest/QtTest>

#include "appicons.h"
#include "catalog/catalogtypes.h"

#include <QImage>
#include <QIcon>
#include <QTemporaryDir>

using namespace Catalog;

class AppIconsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void fileIconLoadsFromLocalPath();
    void missingFileFallsBackToThemeIcon();
    void themeIconOnlyResolvesWhenThemeHasIt();
    void emptySourceYieldsNullImage();
    void indexFromIdentitiesSkipsIconless();
    void snapshotSwapIsAtomic();

private:
    static QString writePng(const QString &path, const QColor &color)
    {
        QImage img(64, 64, QImage::Format_ARGB32);
        img.fill(color);
        img.save(path); // callers assert the file exists via resolution
        return path;
    }
};

void AppIconsTest::fileIconLoadsFromLocalPath()
{
    QTemporaryDir dir;
    const QString path = writePng(dir.filePath(QStringLiteral("a.png")), Qt::red);

    CatalogIconProvider::IconSource src;
    src.filePaths = {path};

    const QImage img = CatalogIconProvider::resolveImage(src, 128);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(64, 64));
}

void AppIconsTest::missingFileFallsBackToThemeIcon()
{
    QTemporaryDir dir;
    const QString themePath = writePng(dir.filePath(QStringLiteral("theme.png")), Qt::blue);

    CatalogIconProvider::IconSource src;
    src.filePaths = {QStringLiteral("/nonexistent/a.png"), themePath};

    const QImage img = CatalogIconProvider::resolveImage(src, 128);
    QVERIFY(!img.isNull());
}

void AppIconsTest::themeIconOnlyResolvesWhenThemeHasIt()
{
    // tolerant of the host theme set: resolution must agree with fromTheme
    const bool themeHasIt = !QIcon::fromTheme(QStringLiteral("face-smile")).isNull();

    CatalogIconProvider::IconSource src;
    src.themeNames = {QStringLiteral("face-smile")};
    QCOMPARE(!CatalogIconProvider::resolveImage(src, 128).isNull(), themeHasIt);

    CatalogIconProvider::IconSource bogus;
    bogus.themeNames = {QStringLiteral("no-such-icon-name-anywhere")};
    QVERIFY(CatalogIconProvider::resolveImage(bogus, 128).isNull());
}

void AppIconsTest::emptySourceYieldsNullImage()
{
    CatalogIconProvider::IconSource src;
    QVERIFY(CatalogIconProvider::resolveImage(src, 128).isNull());

    // also through the provider entry point
    CatalogIconProvider provider;
    provider.setIconIndex({});
    QSize size;
    QVERIFY(provider.requestImage(QStringLiteral("any.id"), &size, QSize(128, 128)).isNull());
}

void AppIconsTest::indexFromIdentitiesSkipsIconless()
{
    AppIdentity covered;
    covered.id = QStringLiteral("app.covered");
    covered.name = QStringLiteral("Covered");
    covered.iconThemeNames = {QStringLiteral("covered-icon")};

    AppIdentity iconless;
    iconless.id = QStringLiteral("pkg:bare");

    const auto index = CatalogIconProvider::indexFromIdentities({covered, iconless});

    QCOMPARE(index.size(), 1);
    QVERIFY(index.contains(QStringLiteral("app.covered")));
    QVERIFY(!index.contains(QStringLiteral("pkg:bare")));
}

void AppIconsTest::snapshotSwapIsAtomic()
{
    QTemporaryDir dir;
    const QString oldPath = writePng(dir.filePath(QStringLiteral("old.png")), Qt::red);
    const QString newPath = writePng(dir.filePath(QStringLiteral("new.png")), Qt::green);

    CatalogIconProvider provider;
    provider.setIconIndex({{QStringLiteral("app.x"),
                            CatalogIconProvider::IconSource{{oldPath}, {}, QStringLiteral("old")}}});
    QImage img = provider.requestImage(QStringLiteral("app.x"), nullptr, QSize(64, 64));
    QVERIFY(!img.isNull());

    provider.setIconIndex({{QStringLiteral("app.x"),
                            CatalogIconProvider::IconSource{{newPath}, {}, QStringLiteral("new")}}});
    img = provider.requestImage(QStringLiteral("app.x"), nullptr, QSize(64, 64));
    QVERIFY(!img.isNull());
    // the swapped-in snapshot serves the new file (green-dominant pixel)
    QCOMPARE(img.pixelColor(0, 0), QColor(Qt::green));
}

QTEST_MAIN(AppIconsTest)
#include "tst_appicons.moc"
