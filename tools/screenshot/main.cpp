/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    sctake-screenshot: renders the M0 shell offscreen and saves PNGs.

        sctake-screenshot <output-dir>

    Set SC_SCREENSHOT_SCALE=2 for the 3840x2160 (2x scaling) pass; otherwise
    1920x1080. Captures one image per section.
*/

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>

#include <QDateTime>
#include <QEventLoop>
#include <QThread>
#include <QTimer>
#include <functional>

#include "../src/appicons.h"
#include "../src/catalog/assembler.h"
#include "../src/catalog/catalogstore.h"
#include "../src/catalogmodel.h"
#include "../src/featured/featuredmodel.h"
#include "../src/recommendations/odrsrankmodel.h"
#include "../src/reviews/odrsclient.h"
#include "../src/sourcemodel.h"
#include "../src/transactions/flatpakbridge.h"
#include "../src/transactions/pkclient.h"
#include "../src/transactions/transactionstore.h"
#include "../src/ui/uisettings.h"

int main(int argc, char *argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    // 2x pass: real device-pixel-ratio scaling (3840x2160 physical)
    if (qEnvironmentVariableIntValue("SC_SCREENSHOT_SCALE") == 2)
        qputenv("QT_SCALE_FACTOR", "2");
    QGuiApplication app(argc, argv);

    qmlRegisterType<CatalogModel>("org.kde.softwarecenter.catalog", 1, 0, "CatalogModel");
    qmlRegisterType<CatalogFilterModel>("org.kde.softwarecenter.catalog", 1, 0, "CatalogFilterModel");
    qmlRegisterType<SourceModel>("org.kde.softwarecenter.catalog", 1, 0, "SourceModel");

    // Real-catalog services: declared BEFORE the engine so destruction is
    // reverse of declaration and the store outlives the QML models that
    // bind to it (same rule as the test harness).
    PkClient pkClient;
    FlatpakBridge flatpakBridge;
    OdrsClient odrs;
    FeaturedModel featured(&app);
    OdrsRankModel odrsRank(&app);
    Catalog::CatalogStore catalogStore;
    TransactionStore transactionStore;
    transactionStore.attach(&pkClient);
    transactionStore.attachFlatpak(&flatpakBridge);

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("inBigscreenSession"), false);
    // Main.qml's scaled surface binds to uiSettings unguarded (production
    // and the test harness both provide it)
    UiSettings uiSettings;
    engine.rootContext()->setContextProperty(QStringLiteral("uiSettings"), &uiSettings);

    // Same real-catalog wiring as the app entry point (read-only build:
    // rpmdb, Flatpak, AppStream pool, cached rpm-md) so the screenshots
    // show the device's actual software, not an empty store.
    auto *catalogAssembler = new Catalog::CatalogAssembler(&catalogStore, &app);
    engine.rootContext()->setContextProperty(QStringLiteral("catalogStore"), &catalogStore);
    engine.rootContext()->setContextProperty(QStringLiteral("catalogAssembler"), catalogAssembler);

    engine.rootContext()->setContextProperty(QStringLiteral("pkClient"), &pkClient);
    engine.rootContext()->setContextProperty(QStringLiteral("flatpakBridge"), &flatpakBridge);
    engine.rootContext()->setContextProperty(QStringLiteral("transactionStore"), &transactionStore);

    engine.rootContext()->setContextProperty(QStringLiteral("odrs"), &odrs);
    engine.rootContext()->setContextProperty(QStringLiteral("featuredModel"), &featured);
    QObject::connect(catalogAssembler, &Catalog::CatalogAssembler::runningChanged,
                     &app, [&featured, catalogAssembler]() {
                         if (!catalogAssembler->running())
                             featured.refresh();
                     });

    engine.rootContext()->setContextProperty(QStringLiteral("odrsRankModel"), &odrsRank);
    odrsRank.refresh();

    auto *iconProvider = new CatalogIconProvider(&engine);
    iconProvider->setIconIndex(CatalogIconProvider::indexFromIdentities(
        catalogStore.identities()));
    engine.addImageProvider(QStringLiteral("catalog"), iconProvider);
    QObject::connect(&catalogStore, &Catalog::CatalogStore::catalogReloaded, &app,
                     [iconProvider, &catalogStore]() {
                         iconProvider->setIconIndex(
                             CatalogIconProvider::indexFromIdentities(
                                 catalogStore.identities()));
                     });

    catalogAssembler->assemble();
    engine.load(QUrl(QStringLiteral("qrc:/src/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        fprintf(stderr, "failed to load shell\n");
        {
            QQmlComponent probe(&engine, QUrl(QStringLiteral("qrc:/src/qml/AppShell.qml")));
            fprintf(stderr, "shell probe: %s\n", qPrintable(probe.errorString().left(500)));
        }
        return 1;
    }
    auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (!win) {
        fprintf(stderr, "root object is not a window\n");
        return 1;
    }

    const int scale = qEnvironmentVariableIntValue("SC_SCREENSHOT_SCALE");
    const QSize logicalSize(1920, 1080);
    const QString tag = scale == 2 ? QStringLiteral("4k-2x") : QStringLiteral("1080p");
    win->resize(logicalSize);
    win->show();
    QGuiApplication::processEvents();

    // Wait for the catalog build (worker thread) to finish so Home shows the
    // real device software; bounded so a stuck build still yields shots.
    {
        QEventLoop loop;
        bool reloaded = false;
        QObject::connect(&catalogStore, &Catalog::CatalogStore::catalogReloaded,
                         &loop, [&reloaded]() { reloaded = true; });
        QTimer::singleShot(90000, &loop, &QEventLoop::quit);
        while (!reloaded && catalogAssembler->running())
            loop.processEvents(QEventLoop::AllEvents, 50);
        // let featured/rank consumers of the fresh catalog settle
        QTimer finish;
        finish.setSingleShot(true);
        QObject::connect(&finish, &QTimer::timeout, &loop, &QEventLoop::quit);
        finish.start(1500);
        loop.exec();
    }
    fprintf(stderr, "catalog identities: %d\n", catalogStore.count());

    QQuickItem *shellRoot = win->contentItem()->childItems().value(0);
    if (!shellRoot) {
        fprintf(stderr, "shell root item not found\n");
        return 1;
    }
    QQuickItem *rail = shellRoot->findChild<QQuickItem *>(QStringLiteral("rail"));
    if (!rail) {
        fprintf(stderr, "rail not found\n");
        return 1;
    }

    // Delegates may not be in the QObject parent chain (Repeater internals);
    // walk the visual tree instead.
    QList<QQuickItem *> delegates;
    std::function<void(QQuickItem *)> collect = [&](QQuickItem *item) {
        if (item->objectName().startsWith(QLatin1String("railDelegate"))) {
            delegates << item;
        }
        for (QQuickItem *c : item->childItems()) {
            collect(c);
        }
    };
    collect(rail);

    const QStringList sections = {QStringLiteral("home"), QStringLiteral("categories"),
                                  QStringLiteral("discover"), QStringLiteral("updates"),
                                  QStringLiteral("installed"), QStringLiteral("sources"),
                                  QStringLiteral("settings")};
    if (delegates.size() != sections.size()) {
        fprintf(stderr, "unexpected rail delegate count: %d\n", delegates.size());
        return 1;
    }

    std::function<void(QQuickItem *, int)> dumpTree = [&](QQuickItem *item, int depth) {
        fprintf(stderr, "%*s%s/%s %gx%g vis=%d\n", depth * 2, "",
                qPrintable(item->objectName()), item->metaObject()->className(),
                item->width(), item->height(), item->isVisible());
        if (depth > 14) return;
        for (QQuickItem *c : item->childItems()) dumpTree(c, depth + 1);
    };
    dumpTree(shellRoot, 0);
    // locate appCards anywhere in the visual tree and print ancestor chain
    std::function<void(QQuickItem *)> findCards = [&](QQuickItem *item) {
        if (item->objectName() == QLatin1String("appCard")) {
            QStringList chain;
            QQuickItem *cur = item;
            while (cur) {
                chain.prepend(QString("%1(%2 %3x%4 vis=%5)").arg(cur->objectName(), cur->metaObject()->className())
                                  .arg(cur->width()).arg(cur->height()).arg(cur->isVisible()));
                cur = cur->parentItem();
            }
            fprintf(stderr, "CARD CHAIN: %s\n", qPrintable(chain.join(" > ")));
        }
        for (QQuickItem *c : item->childItems()) findCards(c);
    };
    findCards(shellRoot);

    for (int i = 0; i < sections.size(); ++i) {
        delegates[i]->forceActiveFocus();
        QMetaObject::invokeMethod(rail, "sectionActivated", Q_ARG(int, i));
        QGuiApplication::processEvents();

        // Sources loads its rows asynchronously (task 8); let them arrive
        if (sections.at(i) == QLatin1String("sources")) {
            const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 5000;
            for (;;) {
                QList<QQuickItem *> rows;
                std::function<void(QQuickItem *)> findRows = [&](QQuickItem *item) {
                    if (item->objectName() == QLatin1String("listRow"))
                        rows << item;
                    for (QQuickItem *c : item->childItems())
                        findRows(c);
                };
                findRows(shellRoot);
                if (!rows.isEmpty()
                    || QDateTime::currentMSecsSinceEpoch() > deadline)
                    break;
                QCoreApplication::processEvents();
                QThread::msleep(50);
            }
        }

        const QImage image = win->grabWindow();
        const QString path = QStringLiteral("%1/softwarecenter-%2-%3.png")
                                 .arg(argv[1] ? argv[1] : QStringLiteral("."),
                                      sections.at(i), tag);
        if (!image.save(path)) {
            fprintf(stderr, "failed to save %s\n", qPrintable(path));
            return 1;
        }
        fprintf(stderr, "saved %s\n", qPrintable(path));
    }
    return 0;
}
