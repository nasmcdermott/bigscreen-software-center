/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Shared harness for QML-driven tests: registers the model types and loads
    AppShell.qml into an offscreen window of a given size.
*/

#pragma once

#include <QQuickWindow>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTest>
#include <QSettings>
#include <QTemporaryDir>

#include "../src/appicons.h"
#include "../src/catalog/catalogstore.h"
#include "../src/catalog/snapstoremodel.h"
#include "../src/knewstuff/knewstuffconfigmodel.h"
#include "../src/catalogmodel.h"
#include "../src/sourcemodel.h"
#include "../src/transactions/pkclient.h"
#include "../src/transactions/transactionstore.h"
#include "../src/ui/uisettings.h"

class ShellHarness
{
public:
    ShellHarness()
        : engine(new QQmlEngine)
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory.path());
        QCoreApplication::setOrganizationName(QStringLiteral("softwarecenter-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("navigation"));
        qmlRegisterType<CatalogModel>("org.kde.softwarecenter.catalog", 1, 0, "CatalogModel");
        qmlRegisterType<CatalogFilterModel>("org.kde.softwarecenter.catalog", 1, 0, "CatalogFilterModel");
        qmlRegisterType<SourceModel>("org.kde.softwarecenter.catalog", 1, 0, "SourceModel");
        qmlRegisterType<KNewStuffConfigModel>("org.kde.softwarecenter.knewstuff", 1, 0,
                                              "KNewStuffConfigModel");
        snapStoreModel = std::make_unique<SnapStoreModel>(
            [](const QString &query, QVector<Catalog::InstalledSnapRef> *snaps,
               QString *, int) {
                Catalog::InstalledSnapRef snap;
                snap.name = query.isEmpty() ? QStringLiteral("test-snap") : query.toLower();
                snap.title = QStringLiteral("Test Snap");
                snaps->append(snap);
                return true;
            });
        engine->rootContext()->setContextProperty(QStringLiteral("snapStoreModel"),
                                                  snapStoreModel.get());
        engine->rootContext()->setContextProperty(QStringLiteral("inBigscreenSession"), false);
        uiSettings = std::make_unique<UiSettings>();
        engine->rootContext()->setContextProperty(QStringLiteral("uiSettings"), uiSettings.get());
        engine->addImageProvider(QStringLiteral("catalog"), new CatalogIconProvider(engine.get()));
    }

    QQuickWindow *loadShell(const QSize &size)
    {
        QQmlComponent component(engine.get(), QUrl(QStringLiteral("qrc:/src/qml/Main.qml")));
        if (!component.isReady()) {
            qWarning("shell load error: %s", qPrintable(component.errorString()));
            return nullptr;
        }

        QObject *obj = component.create();
        if (!obj) {
            qWarning("shell create error: %s", qPrintable(component.errorString()));
            return nullptr;
        }
        window.reset(qobject_cast<QQuickWindow *>(obj));
        if (!window) {
            qWarning("root object is not a QQuickWindow");
            return nullptr;
        }
        window->resize(size);
        window->show();
        QTest::qWaitForWindowExposed(window.get(), 3000);

        // let bindings settle and AppShell.start() run
        const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 5000;
        while (!activeFocusItem() && QDateTime::currentMSecsSinceEpoch() < deadline) {
            QTest::qWait(50);
        }
        return window.get();
    }

    QQuickItem *activeFocusItem() const
    {
        return window ? window->activeFocusItem() : nullptr;
    }

    QString activeFocusName() const
    {
        QQuickItem *item = activeFocusItem();
        return item ? item->objectName() : QString();
    }

    static void press(QQuickWindow *win, Qt::Key key)
    {
        QTest::keyClick(win, key, Qt::NoModifier, 30);
    }

    static void typeText(QQuickWindow *win, const QString &text)
    {
        for (const QChar c : text) {
            QTest::keyClick(win, c.toUpper().toLatin1(), Qt::NoModifier, 20);
        }
    }

    // fixture objects declared BEFORE engine/window so they outlive them
    // (destruction is reverse-declaration): a CatalogModel destroyed by the
    // engine teardown must find its store alive to disconnect cleanly
    QTemporaryDir settingsDirectory;
    std::unique_ptr<PkClient> txClient;
    std::unique_ptr<UiSettings> uiSettings;
    std::unique_ptr<TransactionStore> txStore;
    std::unique_ptr<Catalog::CatalogStore> catalogStore;
    std::unique_ptr<SnapStoreModel> snapStoreModel;

    std::unique_ptr<QQmlEngine> engine;
    QScopedPointer<QQuickWindow> window;

    // Optional M3.2 transaction fixture: exposes the same context properties
    // main.cpp does (pkClient, transactionStore) so tests can exercise the
    // Updates page's selection UI and action buttons without a daemon. The
    // store is fed through PkClient's public signals only (no daemon calls).
    void installTransactionFixture(const QStringList &packageIds)
    {
        txClient = std::make_unique<PkClient>();
        txStore = std::make_unique<TransactionStore>();
        txStore->attach(txClient.get());
        QVariantList ids;
        for (const QString &id : packageIds) {
            ids.append(id);
        }
        Q_EMIT txClient->updatesResolved(ids);
        engine->rootContext()->setContextProperty(QStringLiteral("pkClient"), txClient.get());
        engine->rootContext()->setContextProperty(QStringLiteral("transactionStore"), txStore.get());
    }

    // Optional large-catalog fixture: exposes the real context property
    // (catalogStore) backed by a synthetic store with `count` app identities
    // so a test can exercise virtualization (only viewport delegates may
    // exist). Own ShellHarness instance per test — this REPLACES the shared
    // fixture store for that instance's engine.
    void installLargeCatalogFixture(int count)
    {
        QVector<Catalog::AppIdentity> batch;
        batch.reserve(count);
        for (int i = 0; i < count; ++i) {
            Catalog::AppIdentity ai;
            ai.id = QStringLiteral("com.bigtest.app%1.desktop").arg(i, 4, 10, QLatin1Char('0'));
            ai.quality = Catalog::IdentityQuality::Strong;
            ai.name = QStringLiteral("Test App %1").arg(i, 4, 10, QLatin1Char('0'));
            ai.summary = QStringLiteral("synthetic catalog entry %1").arg(i);
            ai.appstreamCovered = true;
            ai.categories.append(QStringLiteral("Utility"));
            batch.append(ai);
        }
        installCatalogFixture(batch);
    }

    // IceCat-shaped catalog for action-button tests: caller supplies exact
    // identities (see tst_navigation discoverRemoveActionRegression)
    void installCatalogFixture(const QVector<Catalog::AppIdentity> &identities)
    {
        snapStoreModel->setCatalogStore(nullptr);
        catalogStore = std::make_unique<Catalog::CatalogStore>();
        catalogStore->swapCatalog(identities);
        engine->rootContext()->setContextProperty(QStringLiteral("catalogStore"),
                                                  catalogStore.get());
    }

private:
};
