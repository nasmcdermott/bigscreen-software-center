/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Refresh & focus-anchoring tests (M1 task 6, plan §6.5):

      C++ — store/model contract:
        - identical swap emits NO change records and NO model notifications
          (no-op swap ⇒ background refreshes never disturb focus)
      QML — identity-anchored focus under mutation (rule D2):
        - focused row removed → nearest surviving row (same index, clamped)
        - row removed ABOVE the focused one → focus stays (identity, not index)
        - only row removed → section default (focusInitial), no crash
        - identity removed while a details dialog is open → dialog closes
          gracefully, focus re-anchors to the nearest surviving row

    Focus assertions use QTRY_COMPARE: focus transfer through the Bigscreen
    components settles asynchronously (scale/behavior animations); the
    behavior under test here is WHERE focus lands, not transfer latency.

    The tests mutate the shared fixture store through
    CatalogModel::sharedFixtureStore() and restore the pristine fixture
    (exact order: full removal, then swap) afterwards, so every test starts
    from the same state.
*/

#include <QtTest>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>

#include "shellharness.h"

#include "../src/catalogmodel.h"

using namespace Catalog;

class RefreshTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void init();
    void cleanup();

    void sortModesOrderRowsPredictably();
    void artifactsActionFieldsSurviveEvrEquivalence();
    void noOpSwapEmitsNoStoreRecords();
    void noOpSwapEmitsNoModelNotifications();
    void filterCountReemittedAfterSourceReset();
    void bulkFirstPopulateResetsOnceNoInsertStorm();
    void dialogCloseAlwaysRestoresFocusIntoShell();
    void listFocusedRowRemovedFocusesNearestSurviving();
    void rowRemovedAboveFocusedKeepsFocus();
    void onlyRowRemovedFallsBackToSectionDefault();
    void gridFocusedCardRemovedFocusesNearestSurviving();
    void identityRemovedUnderDialogReanchorsOnClose();

private:
    static QVector<AppIdentity> s_fixtureSnapshot;
    static CatalogStore *store();
    static void resetToFixture();
    static void swapWithout(const QString &id);

    QString focusedAnchorId() const;
    QString focusedObjectName() const;

    ShellHarness harness;
};

QVector<AppIdentity> RefreshTest::s_fixtureSnapshot;

CatalogStore *RefreshTest::store()
{
    CatalogStore *s = CatalogModel::sharedFixtureStore();
    if (s_fixtureSnapshot.isEmpty())
        s_fixtureSnapshot = s->identities();
    return s;
}

// exact-order restore: removals first (identities re-add in snapshot order)
void RefreshTest::resetToFixture()
{
    CatalogStore *s = CatalogModel::sharedFixtureStore();
    const QVector<AppIdentity> current = s->identities();
    for (const AppIdentity &ai : current)
        s->removeIdentity(ai.id);
    s->swapCatalog(s_fixtureSnapshot);
}

void RefreshTest::initTestCase()
{
    store();
    QVERIFY2(!s_fixtureSnapshot.isEmpty(), "fixture must not be empty");
}

void RefreshTest::init()
{
    resetToFixture();
}

void RefreshTest::cleanup()
{
    resetToFixture();
}

void RefreshTest::swapWithout(const QString &id)
{
    QVector<AppIdentity> next;
    for (const AppIdentity &ai : std::as_const(s_fixtureSnapshot))
        if (ai.id != id)
            next.append(ai);
    store()->swapCatalog(next);
}

QString RefreshTest::focusedAnchorId() const
{
    QQuickItem *item = harness.activeFocusItem();
    return item ? item->property("anchorId").toString() : QString();
}

QString RefreshTest::focusedObjectName() const
{
    QQuickItem *item = harness.activeFocusItem();
    return item ? item->objectName() : QString();
}

// ---------------------------------------------------------------- store/model

void RefreshTest::noOpSwapEmitsNoStoreRecords()
{
    CatalogStore *s = store();

    QSignalSpy added(s, &CatalogStore::identityAdded);
    QSignalSpy removed(s, &CatalogStore::identityRemoved);
    QSignalSpy changed(s, &CatalogStore::identityChanged);
    QSignalSpy artifacts(s, &CatalogStore::identityArtifactsChanged);
    QSignalSpy installations(s, &CatalogStore::identityInstallationsChanged);

    // swap the catalog with EXACTLY the same content — must be a no-op
    s->swapCatalog(s_fixtureSnapshot);

    QCOMPARE(added.size(), 0);
    QCOMPARE(removed.size(), 0);
    QCOMPARE(changed.size(), 0);
    QCOMPARE(artifacts.size(), 0);
    QCOMPARE(installations.size(), 0);
}

// Regression (Updates "Update selected" never appeared): QML reads the
// FILTER model's count property; its NOTIFY is manual, so a source-model
// reset (catalog build landing after page creation) must re-emit it.
void RefreshTest::filterCountReemittedAfterSourceReset()
{
    CatalogModel source;
    source.setStore(store());
    CatalogFilterModel filter;
    filter.setSource(&source);
    filter.setSection(CatalogModel::Section::Updates);

    // expected Updates rows: identities with update-status artifacts
    const int fixtureUpdates = [&] {
        int n = 0;
        for (const auto &ai : s_fixtureSnapshot)
            if (ai.hasUpdate())
                ++n;
        return n;
    }();
    QVERIFY2(fixtureUpdates > 0, "fixture needs at least one update row");

    // simulate the live sequence: page created against an emptied source,
    // then the catalog build lands
    CatalogStore *s = store();
    const auto current = s->identities();
    for (const AppIdentity &ai : current)
        s->removeIdentity(ai.id);
    QCOMPARE(filter.rowCount(), 0);

    QSignalSpy countSpy(&filter, &CatalogFilterModel::countChanged);
    resetToFixture();
    QTRY_VERIFY_WITH_TIMEOUT(countSpy.size() >= 1, 5000); // reset + granular paths may both emit
    QCOMPARE(filter.rowCount(), fixtureUpdates);
}

// M3 sorting: the filter proxy must order rows by name/version/date/size in
// both directions while the underlying store order stays untouched.
// M3.6.1: the detail page's action list is built from artifactAt() —
// installed/available versions must survive, and EVR comparison (not string
// inequality) must judge "5:153.9.0-2" == "153.9.0-2" (the IceCat remove
// bug: the button said "Update" and ran a no-op dnf5 update).
void RefreshTest::artifactsActionFieldsSurviveEvrEquivalence()
{
    AppIdentity ai;
    ai.id = QStringLiteral("org.gnu.icecat");
    ai.quality = IdentityQuality::Strong;
    ai.name = QStringLiteral("GNU IceCat");
    ai.appstreamCovered = true;

    Artifact rpm;
    rpm.kind = ArtifactKind::PackageKit;
    rpm.pkgName = QStringLiteral("icecat");
    rpm.arch = QStringLiteral("x86_64");
    rpm.repoId.clear();
    rpm.id = QStringLiteral("package:icecat:x86_64");
    Version cand;
    cand.version = QStringLiteral("153.9.0-2.rh1.fc45"); // epoch-less candidate
    cand.packageData = QStringLiteral("opaque-backend-token");
    rpm.versions.append(cand);
    Version announcement;
    announcement.version = QStringLiteral("999.0");
    announcement.sourceId = QStringLiteral("appstream");
    rpm.versions.append(announcement);
    ai.artifacts.append(rpm);

    Installation inst;
    inst.kind = ArtifactKind::Rpm;
    inst.artifactKey = rpm.id;
    inst.scope = Scope::System;
    inst.installedVersion = QStringLiteral("5:153.9.0-2.rh1.fc45"); // rpm EVR
    ai.installations.append(inst);

    ArtifactsSubModel sub;
    sub.reset({rpm}, {inst});

    QCOMPARE(sub.rowCount(), 1);
    // epoch decides only when BOTH sides carry one
    QCOMPARE(ArtifactsSubModel::compareVersionStrings(
                 QStringLiteral("153.9.0-2.rh1.fc45"),
                 QStringLiteral("5:153.9.0-2.rh1.fc45")), 0);
    // explicit epochs still order strictly
    QCOMPARE(ArtifactsSubModel::compareVersionStrings(
                 QStringLiteral("5:1.0-1"), QStringLiteral("6:1.0-1")), -1);
    QCOMPARE(ArtifactsSubModel::compareVersionStrings(
                 QStringLiteral("6:1.0-1"), QStringLiteral("5:9.9-1")), 1);
    // epoch-less pair falls through to ver-release comparison
    QCOMPARE(ArtifactsSubModel::compareVersionStrings(
                 QStringLiteral("2.10.0-1.fc45"), QStringLiteral("3.0.0-1.fc45")), -1);
    const QVariantMap a = sub.artifactAt(0);
    QCOMPARE(a.value("artifactId").toString(), rpm.id);
    QCOMPARE(a.value("kindPackageKit").toBool(), true);
    QCOMPARE(a.value("packageData").toString(), QStringLiteral("opaque-backend-token"));
    QCOMPARE(a.value("sourceOrigin").toString(), QString());
    QCOMPARE(a.value("installedVersion").toString(),
             QStringLiteral("5:153.9.0-2.rh1.fc45"));
    QCOMPARE(a.value("availableVersion").toString(),
             QStringLiteral("153.9.0-2.rh1.fc45"));
}

void RefreshTest::sortModesOrderRowsPredictably()
{
    // synthetic fixture: sizes/dates/versions chosen to make every sort order
    // distinct (B oldest+smallest, A middle, C newest+largest — names in a
    // DIFFERENT order than the value columns)
    QVector<AppIdentity> seed;
    const auto mk = [](const QString &id, const QString &name, qint64 date, qint64 size,
                       const char *ver) {
        AppIdentity ai;
        ai.id = id;
        ai.name = name;
        ai.quality = IdentityQuality::Strong;
        ai.appstreamCovered = true;
        Catalog::Artifact a;
        a.kind = Catalog::ArtifactKind::Rpm;
        a.pkgName = id;
        a.id = QStringLiteral("rpm:%1:x86_64:").arg(id);
        a.sizeBytes = size;
        Catalog::Version v;
        v.version = QString::fromLatin1(ver);
        a.versions.append(v);
        ai.artifacts.append(a);
        Catalog::Installation inst;
        inst.kind = Catalog::ArtifactKind::Rpm;
        inst.artifactKey = a.id;
        inst.installedVersion = QString::fromLatin1(ver);
        inst.installedAt = date;
        inst.sizeBytes = size;
        ai.installations.append(inst);
        return ai;
    };
    seed.append(mk(QStringLiteral("aaa"), QStringLiteral("AAA"), 2000, 3000, "1.2"));
    seed.append(mk(QStringLiteral("bbb"), QStringLiteral("bbb"), 1000, 1000, "2.4"));
    seed.append(mk(QStringLiteral("ccc"), QStringLiteral("Ccc"), 3000, 2000, "1.11"));

    CatalogStore *s = store();
    s->swapCatalog(seed);
    QCOMPARE(s->identities().size(), 3);

    CatalogModel source;
    source.setStore(s);
    CatalogFilterModel filter;
    filter.setSource(&source);
    filter.setSection(CatalogModel::Section::Installed);
    filter.setSearchText(QString()); // no filtering — all three rows
    QCOMPARE(filter.rowCount(), 3);

    const auto names = [&filter]() {
        QStringList out;
        for (int i = 0; i < filter.rowCount(); ++i)
            out << filter.index(i, 0).data(CatalogModel::Roles::NameRole).toString();
        return out;
    };

    const auto dump = [&names, &filter](const char *tag) {
        qDebug() << "SORTDUMP" << tag << names() << "asc=" << filter.sortAscending()
                 << "mode=" << filter.sortModeName();
    };
    // Name ascending (default)
    QCOMPARE(filter.sortModeName(), QStringLiteral("Name"));
    QVERIFY(filter.sortAscending());
    QCOMPARE(names(), (QStringList{QStringLiteral("AAA"), QStringLiteral("bbb"), QStringLiteral("Ccc")}));
    dump("name-asc");

    // Name descending
    filter.toggleSortDirection();
    QVERIFY(!filter.sortAscending());
    QCOMPARE(names(), (QStringList{QStringLiteral("Ccc"), QStringLiteral("bbb"), QStringLiteral("AAA")}));
    dump("name-desc");

    // Version: EVR compare — 1.2 < 1.11 < 2.4 (string compare would give 1.11 < 1.2)
    filter.setSortAscending(true);
    filter.setSortModeByName(QStringLiteral("Version"));
    QCOMPARE(filter.sortModeName(), QStringLiteral("Version"));
    dump("version-?asc");
    QCOMPARE(names(), (QStringList{QStringLiteral("AAA"), QStringLiteral("Ccc"), QStringLiteral("bbb")}));
    filter.toggleSortDirection();
    QCOMPARE(names(), (QStringList{QStringLiteral("bbb"), QStringLiteral("Ccc"), QStringLiteral("AAA")}));

    // InstallDate: B(1000) < A(2000) < C(3000)
    filter.setSortAscending(true);
    filter.setSortModeByName(QStringLiteral("InstallDate"));
    QCOMPARE(names(), (QStringList{QStringLiteral("bbb"), QStringLiteral("AAA"), QStringLiteral("Ccc")}));
    filter.toggleSortDirection();
    QCOMPARE(names(), (QStringList{QStringLiteral("Ccc"), QStringLiteral("AAA"), QStringLiteral("bbb")}));

    // Size: B(1000) < C(2000) < A(3000)
    filter.setSortAscending(true);
    filter.setSortModeByName(QStringLiteral("Size"));
    QCOMPARE(names(), (QStringList{QStringLiteral("bbb"), QStringLiteral("Ccc"), QStringLiteral("AAA")}));

    // the store itself is never reordered by proxy sorting
    QCOMPARE(s->identities().at(0).id, QStringLiteral("aaa"));
}

void RefreshTest::noOpSwapEmitsNoModelNotifications()
{
    CatalogModel model;
    model.setStore(store());

    QSignalSpy dataChangedSpy(&model, &CatalogModel::dataChanged);
    QSignalSpy inserted(&model, &CatalogModel::rowsInserted);
    QSignalSpy removed(&model, &CatalogModel::rowsRemoved);
    QSignalSpy reset(&model, &CatalogModel::modelReset);
    QSignalSpy layout(&model, &CatalogModel::layoutChanged);

    const int before = model.rowCount();
    QVERIFY(before > 0);

    store()->swapCatalog(s_fixtureSnapshot); // identical content

    QCOMPARE(dataChangedSpy.size(), 0);
    QCOMPARE(inserted.size(), 0);
    QCOMPARE(removed.size(), 0);
    QCOMPARE(reset.size(), 0);
    QCOMPARE(layout.size(), 0);
    QCOMPARE(model.rowCount(), before);
}

// M2.5 regression: the first populate (empty -> full) must rebuild in ONE
// model reset, never a per-row insert storm (GUI-thread freeze on ~7.7k
// identities), while refreshes on a populated store stay granular.
void RefreshTest::bulkFirstPopulateResetsOnceNoInsertStorm()
{
    CatalogStore fresh;
    CatalogModel model;
    model.setStore(&fresh);

    QSignalSpy inserted(&model, &CatalogModel::rowsInserted);
    QSignalSpy removed(&model, &CatalogModel::rowsRemoved);
    QSignalSpy reset(&model, &CatalogModel::modelReset);

    fresh.swapCatalog(s_fixtureSnapshot); // first populate: bulk path

    QCOMPARE(reset.size(), 1);
    QCOMPARE(inserted.size(), 0);
    QCOMPARE(removed.size(), 0);
    QCOMPARE(model.rowCount(), s_fixtureSnapshot.size());

    // second, identical-content swap on the now-populated store: still no
    // storm, no extra reset
    fresh.swapCatalog(s_fixtureSnapshot);
    QCOMPARE(reset.size(), 1);
    QCOMPARE(inserted.size(), 0);
    QCOMPARE(removed.size(), 0);

    // granular refresh: one removal notification, still no reset
    QVector<AppIdentity> next;
    for (const AppIdentity &ai : std::as_const(s_fixtureSnapshot))
        if (ai.id != QStringLiteral("org.mozilla.firefox.desktop"))
            next.append(ai);
    fresh.swapCatalog(next);
    QCOMPARE(removed.size(), 1);
    QCOMPARE(reset.size(), 1);
    QCOMPARE(model.rowCount(), s_fixtureSnapshot.size() - 1);
}

// M2.5 regression: closing a dialog must never leave the window without a
// focusable item (active focus on the root item / null = "nav feels dead").
void RefreshTest::dialogCloseAlwaysRestoresFocusIntoShell()
{
    QQuickWindow *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    for (int i = 0; i < 4; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.mozilla.firefox.desktop"), 3000);

    ShellHarness::press(win, Qt::Key_Return); // open the detail page
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(),
        QStringLiteral("appDetailPage.actionRow"), 3000);

    ShellHarness::press(win, Qt::Key_Escape); // dismiss via Esc
    // D2-tight (M2.5): focus must return to the EXACT row that opened the
    // dialog — not the rail, not the section default, never the window root
    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("listRow"), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.mozilla.firefox.desktop"), 3000);

    const QString cls = harness.activeFocusItem()
                            ->metaObject()->className();
    QVERIFY2(!cls.contains(QStringLiteral("QQuickRootItem")),
             qPrintable(QStringLiteral("focus fell to %1").arg(cls)));
}

// ------------------------------------------------------------------- QML

// Installed rows (fixture order): Firefox, LibreOffice, VLC, htop, Kdenlive,
// KeePassXC — focus row 1 (LibreOffice), remove it → VLC takes index 1.
void RefreshTest::listFocusedRowRemovedFocusesNearestSurviving()
{
    QQuickWindow *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    // rail → Installed (5th rail item)
    for (int i = 0; i < 4; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("listRow"), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.mozilla.firefox.desktop"), 3000);

    ShellHarness::press(win, Qt::Key_Down);
    // alphabetical listing order: Firefox, htop, Kdenlive, KeePassXC, …
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("htop.desktop"), 3000);

    // background refresh removes the focused identity
    swapWithout(QStringLiteral("htop.desktop"));

    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("listRow"), 3000);
    // nearest surviving row: same index, clamped → Kdenlive
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.kde.kdenlive.desktop"), 3000);
}

// Remove a row ABOVE the focused one: the focused delegate survives; focus
// must stay on the same identity (anchoring is identity-keyed, not index).
void RefreshTest::rowRemovedAboveFocusedKeepsFocus()
{
    QQuickWindow *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    for (int i = 0; i < 4; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.mozilla.firefox.desktop"), 3000);
    ShellHarness::press(win, Qt::Key_Down);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("htop.desktop"), 3000);

    swapWithout(QStringLiteral("org.mozilla.firefox.desktop")); // row above

    // focus untouched: same identity, now at index 0
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("htop.desktop"), 3000);
    QCOMPARE(focusedObjectName(), QStringLiteral("listRow"));
}

void RefreshTest::onlyRowRemovedFallsBackToSectionDefault()
{
    QQuickWindow *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    // reduce the catalog to ONE installed identity
    QVector<AppIdentity> only;
    for (const AppIdentity &ai : std::as_const(s_fixtureSnapshot))
        if (ai.id == QStringLiteral("org.kde.kdenlive.desktop"))
            only.append(ai);
    QVERIFY(!only.isEmpty());
    store()->swapCatalog(only);

    // Installed now shows exactly one row; focus it
    for (int i = 0; i < 4; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("listRow"), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.kde.kdenlive.desktop"), 3000);

    // refresh removes the only identity → section default, no crash
    store()->swapCatalog({});
    QTRY_VERIFY_WITH_TIMEOUT(focusedObjectName() != QStringLiteral("listRow"), 3000);
    QVERIFY(harness.activeFocusItem()); // focus still inside the window
}

// Discover grid: focus card 1 (LibreOffice), remove it → VLC (same index).
void RefreshTest::gridFocusedCardRemovedFocusesNearestSurviving()
{
    QQuickWindow *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    // rail → Discover (3rd rail item) → search → chips → grid
    for (int i = 0; i < 2; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("discover.search"), 3000);
    ShellHarness::press(win, Qt::Key_Down);
    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("discover.chip"), 3000);
    ShellHarness::press(win, Qt::Key_Down);
    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("appCard"), 3000);

    ShellHarness::press(win, Qt::Key_Right);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.mozilla.firefox.desktop"), 3000);

    swapWithout(QStringLiteral("org.libreoffice.LibreOffice.desktop"));

    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("appCard"), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.mozilla.firefox.desktop"), 3000);
}

// The focused identity is removed while its details dialog is open: closing
// the dialog must not crash and must re-anchor to the nearest survivor.
void RefreshTest::identityRemovedUnderDialogReanchorsOnClose()
{
    QQuickWindow *win = harness.loadShell(QSize(1600, 900));
    QVERIFY(win);

    for (int i = 0; i < 4; ++i)
        ShellHarness::press(win, Qt::Key_Down);
    ShellHarness::press(win, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("org.mozilla.firefox.desktop"), 3000);

    ShellHarness::press(win, Qt::Key_Return); // open the detail page
    QTRY_COMPARE_WITH_TIMEOUT(harness.activeFocusName(),
        QStringLiteral("appDetailPage.actionRow"), 3000);

    // background refresh removes the identity under the open dialog
    swapWithout(QStringLiteral("org.mozilla.firefox.desktop"));

    ShellHarness::press(win, Qt::Key_Escape); // close dialog
    QTRY_COMPARE_WITH_TIMEOUT(focusedObjectName(), QStringLiteral("listRow"), 3000);
    // focus re-anchored to the nearest surviving row (index 0 → htp)
    QTRY_COMPARE_WITH_TIMEOUT(focusedAnchorId(),
                              QStringLiteral("htop.desktop"), 3000);
}

QTEST_MAIN(RefreshTest)
#include "tst_refresh.moc"
