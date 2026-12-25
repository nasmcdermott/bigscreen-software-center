/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Navigation tests: directional movement, initial focus, focus restoration,
    back behavior, search interaction, dialogs. Driven by synthetic key events
    through the real Qt Quick focus system.
*/

#include <QtTest>
#include <QQuickItem>
#include <QQuickWindow>
#include <QAbstractItemModel>
#include <QVariantList>

#include <functional>

#include "shellharness.h"

class FeaturedIdsFixture : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList ids READ ids NOTIFY idsChanged)

public:
    explicit FeaturedIdsFixture(QVariantList ids, QObject *parent = nullptr)
        : QObject(parent), m_ids(std::move(ids))
    {
    }

    QVariantList ids() const { return m_ids; }

Q_SIGNALS:
    void idsChanged();

private:
    QVariantList m_ids;
};

namespace
{
// anchor-column bookkeeping on the home page (findChild does not traverse
// Loader-delegated pages; walk the item tree)
QQuickItem *findQuickItem(QQuickItem *root, const QString &name)
{
    if (!root)
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (QQuickItem *child : root->childItems()) {
        if (QQuickItem *found = findQuickItem(child, name))
            return found;
    }
    return nullptr;
}

int homeAnchorCol(ShellHarness &harness, QQuickWindow *win)
{
    std::function<QQuickItem *(QQuickItem *)> findHome =
        [&](QQuickItem *it) -> QQuickItem * {
        if (it->objectName() == QStringLiteral("homePage")) {
            return it;
        }
        for (QQuickItem *c : it->childItems()) {
            if (QQuickItem *r = findHome(c)) {
                return r;
            }
        }
        return nullptr;
    };
    QQuickItem *home = findHome(win->contentItem());
    if (!home) {
        return -1; // the caller's QCOMPARE on the anchor will fail loudly
    }
    return home->property("anchorCol").toInt();
}

// anchor-row bookkeeping on the home page (row 0 is the Featured rail)
int homeAnchorRail(ShellHarness &harness, QQuickWindow *win)
{
    std::function<QQuickItem *(QQuickItem *)> findHome =
        [&](QQuickItem *it) -> QQuickItem * {
        if (it->objectName() == QStringLiteral("homePage")) {
            return it;
        }
        for (QQuickItem *c : it->childItems()) {
            if (QQuickItem *r = findHome(c)) {
                return r;
            }
        }
        return nullptr;
    };
    QQuickItem *home = findHome(win->contentItem());
    if (!home) {
        return -1;
    }
    return home->property("anchorRail").toInt();
}
}

class NavigationTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initialFocusIsRail();
    void railDirectionalNavigation();
    void sectionSwitchMovesFocusIntoPage();
    void eachSectionHasDeterministicInitialFocus();
    void categoriesBrowseAndBack();
    void tvCertifiedCategoryRemoteNavigation();
    void leftFromPageReturnsToRail();
    void backFromPageGoesToRail();
    void searchReceivesAndRetainsFocus();
    void dialogFocusCaptureAndRestore();
    void homeCardGridNavigation();
    void homeRecommendationsIgnoreUnrankedStoreRows();
    void bannerPickCycling();
    void homeRowNavigatesEveryApp();
    void discoverGridAndChipsNavigation();
    void snapStoreSearchIsRemoteOperable();
    void newStuffSectionIsRemoteOperable();
    void listSectionsNavigation();
    void updatesCheckButtonReachable();
    void sortBarInitialLabelsMatchModelState();
    void discoverGridIsVirtualized();
    void settingsAdjustmentsAreRemoteOperable();
    void detailActionVerbsSurviveEvrEquivalence();

private:
    ShellHarness harness;
};

void NavigationTest::initialFocusIsRail()
{
    auto *win = harness.loadShell(QSize(1600, 900));
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.0"));
    Q_UNUSED(win);
}

void NavigationTest::railDirectionalNavigation()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    // Down/Up moves between the 5 rail items, clamped at the ends.
    // (indices in the objectName — a no-op Down used to hide as "still rail")
    ShellHarness::press(win, Qt::Key_Down);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.1"));
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.0"));
    ShellHarness::press(win, Qt::Key_Up); // clamp at top
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.0"));
    QVERIFY(harness.activeFocusItem()); // focus never leaves the window
}

void NavigationTest::sectionSwitchMovesFocusIntoPage()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    // Down to "Categories" rail item, Enter -> focus moves into the tiles
    ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("categoryTile"));
}

void NavigationTest::categoriesBrowseAndBack()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    // Categories is item 1 on the rail
    ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("categoryTile"));

    // Right moves between tiles, Return drills into the app grid
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("categoryTile"));
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("appCard"), 2000);

    // Up at the grid's first row returns to the tiles
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("categoryTile"));

    // drill again; Back (Esc) returns to the tiles, then to the rail
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("appCard"), 2000);
    ShellHarness::press(win, Qt::Key_Escape);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("categoryTile"));
    ShellHarness::press(win, Qt::Key_Escape); // tiles -> rail
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.1"));
}

void NavigationTest::tvCertifiedCategoryRemoteNavigation()
{
    const QStringList ids = {
        QStringLiteral("com.valvesoftware.Steam"),
        QStringLiteral("org.libretro.RetroArch"),
        QStringLiteral("rocks.shy.VacuumTube"),
        QStringLiteral("tv.plex.PlexHTPC"),
        QStringLiteral("org.jellyfin.JellyfinDesktop"),
        QStringLiteral("com.unicornsonlsd.finamp"),
    };
    QVector<Catalog::AppIdentity> apps;
    for (const QString &id : ids) {
        Catalog::AppIdentity app;
        app.id = id + QStringLiteral(".desktop");
        app.name = id;
        app.quality = Catalog::IdentityQuality::Strong;
        app.appstreamCovered = true;
        apps.append(app);
    }

    ShellHarness tvHarness;
    tvHarness.installCatalogFixture(apps);
    auto *win = tvHarness.loadShell(QSize(1600, 900));
    QVERIFY(win);
    ShellHarness::press(win, Qt::Key_Down); // Categories on the navigation rail
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(tvHarness.activeFocusName(), QStringLiteral("categoryTile"));

    // All tiles, including TV Certified, must remain reachable with arrows.
    std::function<QQuickItem *(QQuickItem *)> findTiles =
        [&](QQuickItem *item) -> QQuickItem * {
        if (item->objectName() == QStringLiteral("categories.tiles"))
            return item;
        for (QQuickItem *child : item->childItems())
            if (QQuickItem *found = findTiles(child))
                return found;
        return nullptr;
    };
    QQuickItem *tiles = findTiles(win->contentItem());
    QVERIFY(tiles);
    const int columns = tiles->property("cellsPerRow").toInt();
    QVERIFY(columns > 0);
    for (int i = 0; i < 12 / columns; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    for (int i = 0; i < 12 % columns; ++i)
        ShellHarness::press(win, Qt::Key_Right);
    auto activeIsTvCertified = [&]() {
        return tvHarness.activeFocusItem()
            && tvHarness.activeFocusItem()->property("isTvCertified").toBool();
    };
    QVERIFY(activeIsTvCertified());
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(tvHarness.activeFocusName(), QStringLiteral("appCard"), 2000);
    ShellHarness::press(win, Qt::Key_Escape);
    QTRY_COMPARE_WITH_TIMEOUT(tvHarness.activeFocusName(), QStringLiteral("categoryTile"), 1000);
}

void NavigationTest::eachSectionHasDeterministicInitialFocus()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    const QStringList expectedFirst = {
        QStringLiteral("featuredBanner"),  // home
        QStringLiteral("categoryTile"),   // categories
        QStringLiteral("discover.search"),
        QStringLiteral("updates.systemGroup"), // updates (grouped native rows)
        QStringLiteral("listRow"),        // installed
        QStringLiteral("listRow"),        // sources
        QStringLiteral("newstuff.config"),
        QStringLiteral("settings.scaleDown"),
    };

    for (int i = 0; i < expectedFirst.size(); ++i) {
        // go to rail, move to top item, then down i items, activate
        ShellHarness::press(win, Qt::Key_Escape); // back to rail (unless already there)
        for (int k = 0; k < 7; ++k) {
            ShellHarness::press(win, Qt::Key_Up); // clamp to top
        }
        for (int k = 0; k < i; ++k) {
            ShellHarness::press(win, Qt::Key_Down);
        }
        ShellHarness::press(win, Qt::Key_Return);

        const QString name = harness.activeFocusName();
        QVERIFY2(name == expectedFirst.at(i),
                 qPrintable(QStringLiteral("section %1: got focus '%2', expected '%3'")
                                .arg(i).arg(name, expectedFirst.at(i))));
    }
}

void NavigationTest::leftFromPageReturnsToRail()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    // Enter home from the rail (initial focus: the featured banner)
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("featuredBanner"));

    ShellHarness::press(win, Qt::Key_Left); // banner's Left edge -> rail
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.0"));

    ShellHarness::press(win, Qt::Key_Right); // rail -> back into page
    QVERIFY(harness.activeFocusName() != QStringLiteral("railDelegate.0"));
}

void NavigationTest::backFromPageGoesToRail()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    ShellHarness::press(win, Qt::Key_Return); // into home page
    QVERIFY(harness.activeFocusName() != QStringLiteral("railDelegate.0"));

    ShellHarness::press(win, Qt::Key_Escape); // Back -> rail
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.0"));
}

void NavigationTest::searchReceivesAndRetainsFocus()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    // Activate Discover section (item 2 on the rail)
    for (int i = 0; i < 2; ++i) {
        ShellHarness::press(win, Qt::Key_Down);
    }
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.search"));

    // Typing retains focus and filters results
    ShellHarness::typeText(win, QStringLiteral("vlc"));
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.search"));
    QVERIFY(win->property("visible").toBool());

    // Down leaves search into chips, back Up returns to search
    ShellHarness::press(win, Qt::Key_Down);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.chip"));
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.search"));
}

void NavigationTest::dialogFocusCaptureAndRestore()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    ShellHarness::press(win, Qt::Key_Return); // home page, featured banner focused
    const QString before = harness.activeFocusName();
    QCOMPARE(before, QStringLiteral("featuredBanner"));

    ShellHarness::press(win, Qt::Key_Return); // open the detail page

    // focus must move into the detail page's first action row
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(),
        QStringLiteral("appDetailPage.actionRow"), 2000);

    ShellHarness::press(win, Qt::Key_Escape); // Back closes detail
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("featuredBanner"), 2000);


}

void NavigationTest::homeCardGridNavigation()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    ShellHarness::press(win, Qt::Key_Return); // into home page, featured banner
    QCOMPARE(harness.activeFocusName(), QStringLiteral("featuredBanner"));

    // Right on the banner keeps focus (single pick in this fixture)
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("featuredBanner"));

    // with only one pick, the banner's Left edge is the rail
    ShellHarness::press(win, Qt::Key_Left);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.0"));
    ShellHarness::press(win, Qt::Key_Right); // rail -> back into page, banner
    QCOMPARE(harness.activeFocusName(), QStringLiteral("featuredBanner"));

    // Down from the banner lands on the first category row's first card
    // (virtualized instantiation completes on the next layout tick)
    ShellHarness::press(win, Qt::Key_Down);
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("appCard"), 2000);

    // Identify the focused rail by the page's anchor bookkeeping: Down must
    // land on a DIFFERENT rail (regression: rowColumn.index was undefined,
    // so navigate() computed NaN and Down silently did nothing).
    // QObject findChild is unreliable for Loader-delegated pages (QML keeps
    // the visual tree via childItems); walk the item tree instead.
    std::function<QQuickItem *(QQuickItem *)> findHome =
        [&](QQuickItem *it) -> QQuickItem * {
        if (it->objectName() == QStringLiteral("homePage")) {
            return it;
        }
        for (QQuickItem *c : it->childItems()) {
            if (QQuickItem *r = findHome(c)) {
                return r;
            }
        }
        return nullptr;
    };
    QQuickItem *home = findHome(win->contentItem());
    QVERIFY(home);
    std::function<QQuickItem *(QQuickItem *, const QString &)> findNamed =
        [&](QQuickItem *it, const QString &name) -> QQuickItem * {
        if (it->objectName() == name) {
            return it;
        }
        for (QQuickItem *child : it->childItems()) {
            if (QQuickItem *found = findNamed(child, name)) {
                return found;
            }
        }
        return nullptr;
    };
    QQuickItem *editorRail = findNamed(home, QStringLiteral("homeCardRow.Editor’s Choice"));
    QVERIFY(editorRail);
    QQuickItem *firstCard = findNamed(editorRail, QStringLiteral("appCard"));
    QVERIFY(firstCard);
    QVERIFY2(editorRail->width() + 2 >= firstCard->width() * 4,
             "Home rail viewport must fit a full 4-card row");
    QCOMPARE(home->property("anchorRail").toInt(), 1);

    ShellHarness::press(win, Qt::Key_Right); // card 0 -> card 1
    QCOMPARE(harness.activeFocusName(), QStringLiteral("appCard"));
    ShellHarness::press(win, Qt::Key_Left); // card 1 -> card 0
    QCOMPARE(home->property("anchorCol").toInt(), 0);
    ShellHarness::press(win, Qt::Key_Left); // row edge -> navigation rail
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.0"));
}

void NavigationTest::homeRecommendationsIgnoreUnrankedStoreRows()
{
    ShellHarness homeHarness;
    Catalog::AppIdentity snap;
    snap.id = QStringLiteral("snap:store-result");
    snap.name = QStringLiteral("Store result");
    snap.summary = QStringLiteral("Unranked store search result");
    snap.quality = Catalog::IdentityQuality::Weak;
    snap.appstreamCovered = false;
    snap.description = QStringLiteral("Store search description");
    snap.homepageUrl = QStringLiteral("https://snap.example/");
    Catalog::Artifact snapArtifact;
    snapArtifact.id = snap.id;
    snapArtifact.kind = Catalog::ArtifactKind::Snap;
    snapArtifact.pkgName = QStringLiteral("store-result");
    snap.artifacts.append(snapArtifact);

    Catalog::AppIdentity app;
    app.id = QStringLiteral("org.example.catalog-app.desktop");
    app.name = QStringLiteral("Catalog app");
    app.summary = QStringLiteral("AppStream application");
    app.quality = Catalog::IdentityQuality::Strong;
    app.appstreamCovered = true;
    app.description = QStringLiteral("Catalog app description");
    app.homepageUrl = QStringLiteral("https://catalog.example/");

    homeHarness.installCatalogFixture({snap, app});
    auto *win = homeHarness.loadShell(QSize(1600, 900));
    QVERIFY(win);
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(homeHarness.activeFocusName(), QStringLiteral("featuredBanner"));

    QQuickItem *banner = findQuickItem(win->contentItem(), QStringLiteral("featuredBanner"));
    QVERIFY(banner);
    const QVariantList picks = banner->property("picks").toList();
    QCOMPARE(picks.size(), 1);
    QCOMPARE(picks.first().toMap().value(QStringLiteral("identityId")).toString(), app.id);
}

// Every category row must be Right-navigable through ALL of its apps (the
// rail scrolls; focus stays on a card the whole way) — a regression here
// showed up as Right stopping at the visible cards.
void NavigationTest::homeRowNavigatesEveryApp()
{
    ShellHarness bigHarness; // own engine: large catalog, fresh context
    bigHarness.installLargeCatalogFixture(200); // synthetic catalog for rail scrolling
    QVariantList featuredIds;
    for (int i = 0; i < 200; ++i) {
        featuredIds.append(QStringLiteral("com.bigtest.app%1.desktop")
                               .arg(i, 4, 10, QLatin1Char('0')));
    }
    auto *featuredFixture = new FeaturedIdsFixture(featuredIds, bigHarness.engine.get());
    bigHarness.engine->rootContext()->setContextProperty(QStringLiteral("featuredModel"),
                                                          featuredFixture);
    auto *win = bigHarness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    ShellHarness::press(win, Qt::Key_Return); // home, featured banner
    QCOMPARE(bigHarness.activeFocusName(), QStringLiteral("featuredBanner"));

    // Down skips the empty Most Popular section into Editor’s Choice. The
    // fixture provides 200 featured IDs to exercise the virtualized rail.
    ShellHarness::press(win, Qt::Key_Down);
    QTRY_COMPARE_WITH_TIMEOUT(bigHarness.activeFocusName(), QStringLiteral("appCard"), 2000);

    // The first row is Editor’s Choice (index 1; Most Popular is empty).
    ShellHarness::press(win, Qt::Key_Down);
    for (int i = 0; i < 40 && homeAnchorRail(bigHarness, win) != 1; ++i) {
        QTest::qWait(50);
    }
    QCOMPARE(homeAnchorRail(bigHarness, win), 1);
    QCOMPARE(bigHarness.activeFocusName(), QStringLiteral("appCard"));

    std::function<QQuickItem *(QQuickItem *)> findEditorRail =
        [&](QQuickItem *item) -> QQuickItem * {
        if (item->objectName() == QStringLiteral("homeCardRow.Editor’s Choice"))
            return item;
        for (QQuickItem *child : item->childItems())
            if (QQuickItem *found = findEditorRail(child))
                return found;
        return nullptr;
    };
    QQuickItem *editorRail = findEditorRail(win->contentItem());
    QVERIFY(editorRail);

    // The outer page must never scroll horizontally while the rail scrolls:
    // the whole-page right-to-left crawl regression came from the outer
    // ScrollablePage chasing the rail's mid-animation card positions.
    std::function<QQuickItem *(QQuickItem *, const QString &)> findNamed =
        [&](QQuickItem *item, const QString &name) -> QQuickItem * {
        if (item->objectName() == name) {
            return item;
        }
        for (QQuickItem *child : item->childItems()) {
            if (QQuickItem *found = findNamed(child, name)) {
                return found;
            }
        }
        return nullptr;
    };
    QQuickItem *scrollPage = findNamed(win->contentItem(), QStringLiteral("homeScrollPage"));
    QVERIFY(scrollPage);
    QObject *pageFlickable = scrollPage->property("flickable").value<QObject *>();
    QVERIFY(pageFlickable);
    auto pageContentX = [&pageFlickable]() {
        return pageFlickable->property("contentX").toReal();
    };
    QVERIFY2(qAbs(pageContentX()) < 1, "outer page must start at contentX 0");

    // Right must reach every one of the 200 apps in the row. At the first
    // viewport edge, verify contentX continues moving after the key event,
    // proving the transition is animated rather than an immediate jump.
    bool observedAnimatedScroll = false;
    qreal previousScrollX = editorRail->property("scrollX").toReal();
    for (int i = 1; i < 200; ++i) {
        ShellHarness::press(win, Qt::Key_Right);
        QTRY_COMPARE_WITH_TIMEOUT(bigHarness.activeFocusName(),
                                   QStringLiteral("appCard"), 2000);
        QTest::qWait(35);
        const qreal currentScrollX = editorRail->property("scrollX").toReal();
        const qreal scrollDelta = currentScrollX - previousScrollX;
        QVERIFY2(scrollDelta >= -1, "right navigation must not reverse the rail");
        QVERIFY2(qAbs(pageContentX()) < 1,
                 qPrintable(QStringLiteral("index=%1 outer page moved to contentX %2")
                                .arg(i).arg(pageContentX())));
        if (!observedAnimatedScroll && scrollDelta > 0) {
            QTest::qWait(35);
            QVERIFY(editorRail->property("scrollX").toReal() > currentScrollX);
            observedAnimatedScroll = true;
        }
        previousScrollX = editorRail->property("scrollX").toReal();
    }
    QVERIFY(observedAnimatedScroll);
    QCOMPARE(homeAnchorCol(bigHarness, win), 199);
    ShellHarness::press(win, Qt::Key_Right); // clamp at the last app
    QCOMPARE(homeAnchorCol(bigHarness, win), 199);

    // and Left walks all the way back
    for (int i = 0; i < 199; ++i) {
        ShellHarness::press(win, Qt::Key_Left);
        if (!QTest::qWaitFor([&]() {
                return bigHarness.activeFocusName() == QStringLiteral("appCard");
            }, 500)) {
            QQuickItem *f = bigHarness.activeFocusItem();
            if (f) {
                qWarning("left step %d: focus class=%s name='%s' parentName='%s' "
                         "grandparentName='%s'",
                         i, f->metaObject()->className(),
                         qPrintable(f->objectName()),
                         f->parentItem() ? qPrintable(f->parentItem()->objectName())
                                         : "<none>",
                         f->parentItem() && f->parentItem()->parentItem()
                             ? qPrintable(f->parentItem()->parentItem()->objectName())
                             : "<none>");
            } else {
                qWarning("left step %d: focus is null", i);
            }
        }
        QCOMPARE(bigHarness.activeFocusName(), QStringLiteral("appCard"));
    }
    QCOMPARE(homeAnchorCol(bigHarness, win), 0);
}

// The banner cycles picks with Right/Left; Left at the FIRST pick exits to
// the rail. Multi-pick fixture: three identities with rich metadata (icon
// text + description + homepage) so all three become featured picks.
void NavigationTest::bannerPickCycling()
{
    QVector<Catalog::AppIdentity> batch;
    for (int i = 0; i < 3; ++i) {
        Catalog::AppIdentity ai;
        ai.id = QStringLiteral("com.pick.app%1.desktop").arg(i);
        ai.quality = Catalog::IdentityQuality::Strong;
        ai.name = QStringLiteral("Pick App %1").arg(i);
        ai.summary = QStringLiteral("featured pick %1").arg(i);
        ai.description = QStringLiteral("full description %1").arg(i);
        ai.homepageUrl = QStringLiteral("https://example.com/%1").arg(i);
        ai.appstreamCovered = true;
        ai.categories.append(QStringLiteral("Network"));
        batch.append(ai);
    }
    ShellHarness pickHarness; // own engine: custom catalog store
    pickHarness.installCatalogFixture(batch);
    auto *win = pickHarness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    ShellHarness::press(win, Qt::Key_Return); // into home, banner focused
    QCOMPARE(pickHarness.activeFocusName(), QStringLiteral("featuredBanner"));

    std::function<int()> currentPick = [&]() {
        std::function<QQuickItem *(QQuickItem *)> findBanner =
            [&](QQuickItem *it) -> QQuickItem * {
            if (it->objectName() == QStringLiteral("featuredBanner")) {
                return it;
            }
            for (QQuickItem *c : it->childItems()) {
                if (QQuickItem *r = findBanner(c)) {
                    return r;
                }
            }
            return nullptr;
        };
        QQuickItem *banner = findBanner(win->contentItem());
        if (!banner) {
            return -1;
        }
        return banner->property("current").toInt();
    };

    QCOMPARE(currentPick(), 0);
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(currentPick(), 1);
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(currentPick(), 2);
    ShellHarness::press(win, Qt::Key_Right); // wraps
    QCOMPARE(currentPick(), 0);

    // Left at pick 0 exits to the rail (no wrap); Left past the first pick
    // steps back through the picks on the banner
    ShellHarness::press(win, Qt::Key_Right); // 0 -> 1
    QCOMPARE(currentPick(), 1);
    QCOMPARE(pickHarness.activeFocusName(), QStringLiteral("featuredBanner"));
    ShellHarness::press(win, Qt::Key_Left); // 1 -> 0, stays on the banner
    QCOMPARE(currentPick(), 0);
    QCOMPARE(pickHarness.activeFocusName(), QStringLiteral("featuredBanner"));
    ShellHarness::press(win, Qt::Key_Left); // left edge -> rail
    QCOMPARE(pickHarness.activeFocusName(), QStringLiteral("railDelegate.0"));

    // category rows keep their own non-cycling Left logic: Left at card
    // column 0 is the rail edge (no wrap-around)
    ShellHarness::press(win, Qt::Key_Right); // rail -> banner
    ShellHarness::press(win, Qt::Key_Down); // banner -> first row card 0
    QTRY_COMPARE_WITH_TIMEOUT(pickHarness.activeFocusName(), QStringLiteral("appCard"), 2000);
    ShellHarness::press(win, Qt::Key_Left); // column 0 -> rail, never cycles
    QCOMPARE(pickHarness.activeFocusName(), QStringLiteral("railDelegate.0"));
}

void NavigationTest::discoverGridAndChipsNavigation()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    for (int i = 0; i < 2; ++i) { // Discover: item 2 on the rail
        ShellHarness::press(win, Qt::Key_Down);
    }
    ShellHarness::press(win, Qt::Key_Return); // discover, search focused
    ShellHarness::press(win, Qt::Key_Down); // chips
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.chip"));

    ShellHarness::press(win, Qt::Key_Down); // into grid
    QCOMPARE(harness.activeFocusName(), QStringLiteral("appCard"));

    ShellHarness::press(win, Qt::Key_Right); // grid right
    QCOMPARE(harness.activeFocusName(), QStringLiteral("appCard"));
    ShellHarness::press(win, Qt::Key_Up); // back to chips (row 0)
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.chip"));
}

// Snap Store results live inside Discover (shared search + grid, stable
// snap:<name> identities); there is no standalone rail section anymore.
void NavigationTest::snapStoreSearchIsRemoteOperable()
{
    harness.installCatalogFixture(CatalogModel::sharedFixtureStore()->identities());
    harness.snapStoreModel->setCatalogStore(harness.catalogStore.get());
    auto *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);
    for (int i = 0; i < 2; ++i) // Discover: item 2 on the rail
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.search"));

    ShellHarness::typeText(win, QStringLiteral("zzzz-no-app-hit"));
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.search"));
    ShellHarness::press(win, Qt::Key_Down); // search -> chips; async results never steal focus
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.chip"));
    auto *grid = findQuickItem(win->contentItem(), QStringLiteral("discover.grid"));
    QVERIFY(grid);
    QTRY_VERIFY_WITH_TIMEOUT(harness.catalogStore->contains(QStringLiteral("snap:zzzz-no-app-hit")),
                             5000);
    QTRY_VERIFY_WITH_TIMEOUT(grid->property("count").toInt() > 0, 5000);
    ShellHarness::press(win, Qt::Key_Down); // shared catalog/grid
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("appCard"), 3000);
    QCOMPARE(harness.activeFocusItem()->property("anchorId").toString(),
             QStringLiteral("snap:zzzz-no-app-hit"));
    QVERIFY(!findQuickItem(win->contentItem(), QStringLiteral("discover.snapGrid")));
    ShellHarness::press(win, Qt::Key_Up); // shared grid row 0 -> chips
    QCOMPARE(harness.activeFocusName(), QStringLiteral("discover.chip"));
    ShellHarness::press(win, Qt::Key_Escape);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.2"));
}

// M3.6: the Discover grid must be virtualized — a large catalog shows only
// a bounded window of delegates, and remote-key navigation still reaches
// deep rows (focus-driven internal scrolling).
void NavigationTest::newStuffSectionIsRemoteOperable()
{
    auto *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);
    for (int i = 0; i < 6; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("newstuff.config"));

    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("newstuff.config"));
    ShellHarness::press(win, Qt::Key_Left);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("newstuff.config"));
    ShellHarness::press(win, Qt::Key_Return); // enable browsing and focus search
    QCOMPARE(harness.activeFocusName(), QStringLiteral("newstuff.search"));

    QQuickItem *pageItem = findQuickItem(win->contentItem(), QStringLiteral("page.newstuff"));
    QVERIFY(pageItem);
    auto *engine = pageItem->findChild<QObject *>(QStringLiteral("newstuff.engine"));
    auto *items = pageItem->findChild<QObject *>(QStringLiteral("newstuff.itemsModel"));
    auto *results = pageItem->findChild<QObject *>(QStringLiteral("newstuff.results"));
    QVERIFY(engine);
    QVERIFY(items);
    QVERIFY(results);
    QTRY_VERIFY_WITH_TIMEOUT(engine->property("isValid").toBool()
                                 || !engine->property("providerIDs").toStringList().isEmpty(),
                             10000);
    QTRY_VERIFY_WITH_TIMEOUT(!engine->property("isLoading").toBool(), 30000);
    auto *itemsModel = qobject_cast<QAbstractItemModel *>(items);
    auto *resultsList = qobject_cast<QQuickItem *>(results);
    QVERIFY(itemsModel);
    QVERIFY(resultsList);
    QTRY_VERIFY_WITH_TIMEOUT(itemsModel->rowCount() > 0, 10000);
    QVERIFY(resultsList->isVisible());
    QVERIFY(resultsList->height() > 0);

    ShellHarness::press(win, Qt::Key_Down);
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("newstuff.result"), 3000);
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("newstuff.search"));
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("newstuff.config"));
    ShellHarness::press(win, Qt::Key_Escape);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.6"));
}

void NavigationTest::settingsAdjustmentsAreRemoteOperable()
{
    auto *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);
    for (int i = 0; i < 7; ++i) {
        ShellHarness::press(win, Qt::Key_Down);
    }
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("settings.scaleDown"));

    const double initialScale = harness.uiSettings->scale();
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("settings.scaleUp"));
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.uiSettings->scale(), initialScale + 0.1);

    // Down reaches the Reset action, which restores the default scale
    ShellHarness::press(win, Qt::Key_Down);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("settings.reset"));
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.uiSettings->scale(), 1.0);
}

void NavigationTest::discoverGridIsVirtualized()
{
    ShellHarness bigHarness; // own engine: large catalog, fresh context
    bigHarness.installLargeCatalogFixture(200);
    auto *win = bigHarness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    // Discover section: item 2 on the rail
    for (int i = 0; i < 2; ++i) {
        ShellHarness::press(win, Qt::Key_Down);
    }
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(bigHarness.activeFocusName(), QStringLiteral("discover.search"));

    // Down into the grid: first card focused
    ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Down);
    QCOMPARE(bigHarness.activeFocusName(), QStringLiteral("appCard"));

    // virtualization: fewer delegates than the 200-row model
    // window findChildren does not traverse the full QML item tree in this
    // harness (Loaders); find the grid by walking up from the focused card
    QQuickItem *grid = nullptr;
    for (QQuickItem *it = bigHarness.activeFocusItem(); it; it = it->parentItem()) {
        if (it->objectName() == QStringLiteral("discover.grid")) {
            grid = it;
            break;
        }
    }
    QVERIFY(grid);
    QQuickItem *gridContent = grid->property("contentItem").value<QQuickItem *>();
    QVERIFY(gridContent);
    int delegateCount = 0;
    const auto kids = gridContent->childItems();
    for (QQuickItem *child : kids) {
        if (child->findChild<QQuickItem *>(QStringLiteral("appCard"))
            || child->objectName() == QStringLiteral("appCard"))
            delegateCount++;
    }
    QVERIFY2(delegateCount < 200, "grid must not instantiate every delegate");

    // deep navigation: 40 Down presses -> row 10 (40 cards down), focus
    // lands on a card well past the viewport and the view scrolled
    for (int i = 0; i < 40; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    QCOMPARE(bigHarness.activeFocusName(), QStringLiteral("appCard"));

    // Up at the grid's first row returns to the chips (contract preserved
    // even deep in the catalog after scrolling back)
    for (int i = 0; i < 40; ++i)
        ShellHarness::press(win, Qt::Key_Up);
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(bigHarness.activeFocusName(), QStringLiteral("discover.chip"));
}

void NavigationTest::listSectionsNavigation()
{
    auto *win = harness.loadShell(QSize(1600, 900));

    // Installed section: item 4 on the rail
    for (int i = 0; i < 4; ++i) {
        ShellHarness::press(win, Qt::Key_Down);
    }
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("listRow"));

    ShellHarness::press(win, Qt::Key_Down);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("listRow"));
    ShellHarness::press(win, Qt::Key_Left);
    // Left returns to the rail anchored at the ACTIVE section's delegate (D2)
    QCOMPARE(harness.activeFocusName(), QStringLiteral("railDelegate.4"));
}

// M3: the SortBar chip labels must reflect the filter's actual sort state at
// page creation (a user report showed "Desc" chips while the list rendered
// ascending — labels must never lie about the model).
void NavigationTest::sortBarInitialLabelsMatchModelState()
{
    auto *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    // Installed section: item 4 on the rail
    for (int i = 0; i < 4; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("listRow"), 2000);

    // Up past the topmost row lands on the A-Z chip
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("sort.Name"));

    QQuickItem *chip = harness.activeFocusItem();
    QVERIFY(chip);
    const QString chipText = chip->property("text").toString();
    // default model state: name sort, ascending
    QCOMPARE(chipText, QStringLiteral("A-Z ↑"));
    // the direction toggle chip mirrors it
    QQuickItem *dirChip = chip->parentItem()->findChild<QQuickItem *>(
        QStringLiteral("sort.direction"));
    QVERIFY(dirChip);
    QCOMPARE(dirChip->property("text").toString(), QStringLiteral("Asc"));

    // Right×3 to the Size chip, Return → Size becomes the active mode and
    // the CHIP LABELS follow (regression: labels stayed on A-Z after a
    // mode switch while the model had switched)
    ShellHarness::press(win, Qt::Key_Right);
    ShellHarness::press(win, Qt::Key_Right);
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("sort.Size"));
    ShellHarness::press(win, Qt::Key_Return);
    QCOMPARE(harness.activeFocusItem()->property("text").toString(), QStringLiteral("Size ↑"));

}

void NavigationTest::updatesCheckButtonReachable()
{
    // M3.3 fixture: real PackageKit updates so the selection UI and the action
    // buttons exist (no daemon — the store is fed via PkClient signals).
    // Must be installed before loadShell: the page reads the context
    // properties at creation.
    harness.installTransactionFixture(
        {QStringLiteral("vlc;3.0.24;x86_64;rpmfusion"),
         QStringLiteral("kernel;6.19.8;x86_64;updates")});

    auto *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    // Updates section: item 3 on the rail
    for (int i = 0; i < 3; ++i) {
        ShellHarness::press(win, Qt::Key_Down);
    }
    ShellHarness::press(win, Qt::Key_Return);
    // native (dnf) rows collapse behind the "System packages" group row
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("updates.systemGroup"), 2000);

    // Return expands the per-package list underneath the group row
    ShellHarness::press(win, Qt::Key_Return);
    ShellHarness::press(win, Qt::Key_Down); // into the list: first row (Kdenlive)
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("listRow"), 2000);

    ShellHarness::press(win, Qt::Key_Down); // past the first row (Kdenlive) to VLC
    QCOMPARE(harness.activeFocusName(), QStringLiteral("listRow"));
    ShellHarness::press(win, Qt::Key_Right); // uncheck VLC → "Update selected" appears
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(), QStringLiteral("listRow"), 2000);

    // Up past the top row lands on the group row, then the Check button
    ShellHarness::press(win, Qt::Key_Up);
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("updates.systemGroup"));
    ShellHarness::press(win, Qt::Key_Up);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("updates.checkButton"));

    // Right walks the full action-button chain: Check → Update selected
    // → Update all (M3 fix: "Update selected" was unreachable)
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("updates.updateSelectedButton"));
    ShellHarness::press(win, Qt::Key_Right);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("updates.updateAllButton"));
    // and Left walks back
    ShellHarness::press(win, Qt::Key_Left);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("updates.updateSelectedButton"));
    ShellHarness::press(win, Qt::Key_Left);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("updates.checkButton"));

    // Down returns to the group row
    ShellHarness::press(win, Qt::Key_Down);
    QCOMPARE(harness.activeFocusName(), QStringLiteral("updates.systemGroup"));
}


// PackageKit marks native updates authoritatively. An ordinary available
// version must not produce an Update action, while a backend-marked update
// must offer both Update and Remove for an installed artifact.
void NavigationTest::detailActionVerbsSurviveEvrEquivalence()
{
    using Kind = Catalog::ArtifactKind;
    using UKind = Catalog::UpdateKind;

    // identity 1: installed "5:153.9.0-2.rh1.fc45" (PackageKit version field, with
    // epoch); candidate "153.9.0-2.rh1.fc45" without an update marker →
    // only Remove is actionable, regardless of version formatting.
    Catalog::AppIdentity icecat;
    icecat.id = QStringLiteral("org.gnu.icecat");
    icecat.quality = Catalog::IdentityQuality::Strong;
    icecat.name = QStringLiteral("GNU IceCat");
    icecat.summary = QStringLiteral("privacy browser");
    icecat.appstreamCovered = true;
    icecat.categories.append(QStringLiteral("Internet"));
    Catalog::Artifact package;
    package.kind = Kind::PackageKit;
    package.pkgName = QStringLiteral("icecat");
    package.arch = QStringLiteral("x86_64");
    package.repoId = QStringLiteral("updates");
    package.id = QStringLiteral("package:icecat:x86_64:updates");
    Catalog::Version cand;
    cand.version = QStringLiteral("153.9.0-2.rh1.fc45");
    cand.sourceId = QStringLiteral("updates");
    package.versions.append(cand);
    icecat.artifacts.append(package);
    Catalog::Installation inst;
    inst.kind = Kind::PackageKit;
    inst.artifactKey = package.id;
    inst.scope = Catalog::Scope::System;
    inst.installedVersion = QStringLiteral("5:153.9.0-2.rh1.fc45");
    icecat.installations.append(inst);

    // identity 2: PackageKit-designated update candidate.
    Catalog::AppIdentity upd;
    upd.id = QStringLiteral("org.gimp.gimp");
    upd.quality = Catalog::IdentityQuality::Strong;
    upd.name = QStringLiteral("GIMP");
    upd.summary = QStringLiteral("image editor");
    upd.appstreamCovered = true;
    upd.categories.append(QStringLiteral("Graphics"));
    Catalog::Artifact gimp;
    gimp.kind = Kind::PackageKit;
    gimp.pkgName = QStringLiteral("gimp");
    gimp.arch = QStringLiteral("x86_64");
    gimp.repoId = QStringLiteral("updates");
    gimp.id = QStringLiteral("package:gimp:x86_64:updates");
    Catalog::Version older;
    older.version = QStringLiteral("2.10.0-1.fc45");
    older.sourceId = QStringLiteral("updates");
    gimp.versions.append(older);
    Catalog::Version newer;
    newer.version = QStringLiteral("3.0.0-1.fc45");
    newer.sourceId = QStringLiteral("updates");
    newer.updateKind = UKind::Stable;
    newer.updateCandidate = true;
    gimp.versions.append(newer);
    upd.artifacts.append(gimp);
    Catalog::Installation ginst;
    ginst.kind = Kind::PackageKit;
    ginst.artifactKey = gimp.id;
    ginst.scope = Catalog::Scope::System;
    ginst.installedVersion = QStringLiteral("2.10.0-1.fc45");
    upd.installations.append(ginst);
    // The backend marker makes this candidate actionable.
    ShellHarness catHarness; // own engine: custom catalog store
    catHarness.installCatalogFixture({icecat, upd});
    auto *win = catHarness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    // open the icecat DETAIL from Discover: search Down -> chips, Down ->
    // grid; the grid sorts alphabetically — GNU IceCat vs GIMP: search text
    // "gnu" narrows to IceCat. Type, then enter the grid.
    for (int i = 0; i < 2; ++i) { // Discover: item 2 on the rail
        ShellHarness::press(win, Qt::Key_Down);
    }
    ShellHarness::press(win, Qt::Key_Return); // discover, search focused
    ShellHarness::typeText(win, QStringLiteral("gnu"));
    QTest::qWait(400); // search is coalesced through a 250 ms timer
    ShellHarness::press(win, Qt::Key_Down); // chips
    ShellHarness::press(win, Qt::Key_Down); // grid
    QCOMPARE(catHarness.activeFocusName(), QStringLiteral("appCard"));
    ShellHarness::press(win, Qt::Key_Return); // detail page
    QTRY_COMPARE_WITH_TIMEOUT(catHarness.activeFocusName(),
                              QStringLiteral("appDetailPage.actionRow"), 3000);

    // Without an update marker, the ONLY button is Remove. Focus sits on the row
    // FocusScope; the button is a descendant (window findChildren does not
    // traverse the loader tree — walk from the focused item).
    QQuickItem *btn = nullptr;
    const auto rowKids = catHarness.activeFocusItem()->findChildren<QQuickItem *>();
    for (QQuickItem *k : rowKids) {
        if (k->objectName().startsWith(QStringLiteral("appDetailPage.actionButton"))) {
            btn = k;
            break;
        }
    }
    QVERIFY(btn);
    QCOMPARE(btn->objectName(), QStringLiteral("appDetailPage.actionButton.Remove"));
    // suffix shows the package source origin
    QCOMPARE(btn->property("text").toString(), QStringLiteral("Remove (updates)"));

    // open the GIMP detail (genuine update): Back clears to search with
    // the old text; erase it, type the new query, into the grid, open
    ShellHarness::press(win, Qt::Key_Escape);
    QTRY_COMPARE_WITH_TIMEOUT(catHarness.activeFocusName(),
                              QStringLiteral("discover.search"), 3000);
    for (int i = 0; i < 3; ++i)
        ShellHarness::press(win, Qt::Key_Backspace);
    ShellHarness::typeText(win, QStringLiteral("gimp"));
    QTest::qWait(400); // search coalescing
    ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(catHarness.activeFocusName(),
                              QStringLiteral("appDetailPage.actionRow"), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(catHarness.activeFocusName(),
                              QStringLiteral("appDetailPage.actionRow"), 3000);

    // Two buttons: Update first, then Remove (Discover parity) — the first
    // page's button was destroyed with its delegates, re-find from focus
    btn = nullptr;
    const auto gimpRowKids = catHarness.activeFocusItem()->findChildren<QQuickItem *>();
    for (QQuickItem *k : gimpRowKids) {
        if (k->objectName().startsWith(QStringLiteral("appDetailPage.actionButton"))) {
            btn = k;
            break;
        }
    }
    QVERIFY(btn);
    QCOMPARE(btn->property("text").toString(), QStringLiteral("Update (updates)"));
    ShellHarness::press(win, Qt::Key_Down);
    QQuickItem *removeBtn = nullptr;
    const auto row2Kids = catHarness.activeFocusItem()->findChildren<QQuickItem *>();
    for (QQuickItem *k : row2Kids) {
        if (k->objectName() == QStringLiteral("appDetailPage.actionButton.Remove")) {
            removeBtn = k;
            break;
        }
    }
    QVERIFY(removeBtn);
}

QTEST_MAIN(NavigationTest)
#include "tst_navigation.moc"
