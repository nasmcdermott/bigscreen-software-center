/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Standalone entry point. Works both under a Plasma Bigscreen session and
    on a plain Plasma Desktop session; no privileged operations are performed
    anywhere in the application.
*/

#include <QGuiApplication>
#include <QQmlApplicationEngine>

#include "appicons.h"
#include "catalog/assembler.h"
#include "catalog/catalogstore.h"
#include "catalog/snapiconfetcher.h"
#include "catalog/snapstoremodel.h"
#include "knewstuff/knewstuffconfigmodel.h"
#include <QQmlContext>

#include <QDBusConnection>

#include <QStandardPaths>
#include <QTimer>

#include "catalogmodel.h"
#include "sourcemodel.h"
#include "transactions/flatpakbridge.h"
#include "transactions/fwupdbridge.h"
#include "transactions/snapbridge.h"
#include "transactions/pkclient.h"
#include "transactions/transactionstore.h"
#include "reviews/odrsclient.h"
#include "featured/featuredmodel.h"
#include "recommendations/odrsrankmodel.h"
#include "ui/uisettings.h"

#include <QQuickItem>
#include <QDateTime>
#include <QQuickWindow>

namespace
{// opt-in diagnostics: SC_FOCUS_DEBUG=1 logs key events and focus transitions
// (real-session navigation diagnosis; zero cost when unset)
struct FocusDebugFilter : public QObject
{
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (ev->type() == QEvent::KeyPress) {
            auto *ke = static_cast<QKeyEvent *>(ev);
            auto *win = qobject_cast<QQuickWindow *>(obj);
            QQuickItem *focus = win ? win->activeFocusItem() : nullptr;
            fprintf(stderr, "SCFOCUS key=%d focus=%s class=%s\n", ke->key(),
                    focus ? focus->objectName().toUtf8().constData() : "null",
                    focus ? focus->metaObject()->className() : "-");
        }
        return QObject::eventFilter(obj, ev);
    }
};
} // namespace

int main(int argc, char *argv[])
{
    if (qEnvironmentVariableIsSet("SC_FOCUS_DEBUG")) {
        // this host's logging rules suppress categorized output entirely;
        // route QML console output to stderr so diagnostics are possible
        qInstallMessageHandler(
            [](QtMsgType, const QMessageLogContext &, const QString &m) {
                fprintf(stderr, "SCLOG %s\n", m.toUtf8().constData());
            });
    } else {
        qputenv("QT_LOGGING_RULES", QByteArray());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("softwarecenter"));
    app.setApplicationDisplayName(QStringLiteral("Bigscreen Discover"));
    app.setOrganizationName(QStringLiteral("org.kde.plasma-bigscreen"));
    app.setDesktopFileName(QStringLiteral("org.kde.plasma.bigscreen.softwarecenter"));

    // D-Bus disconnect watchdog: the broker can disconnect the peer under
    // signal flood, and Qt never re-establishes a dropped connection — log
    // both buses' health on change so the disconnect moment is attributable.
    {
        QTimer *busPoll = new QTimer(&app);
        busPoll->setInterval(5000);
        QObject::connect(busPoll, &QTimer::timeout, &app, []() {
            static bool lastSes = true;
            static bool lastSys = true;
            const bool ses = QDBusConnection::sessionBus().isConnected();
            const bool sys = QDBusConnection::systemBus().isConnected();
            if (ses != lastSes || sys != lastSys) {
                qWarning("SCDBUS session=%d system=%d (was %d/%d)",
                         ses, sys, lastSes, lastSys);
                lastSes = ses;
                lastSys = sys;
            }
        });
        busPoll->start();
    }

    qmlRegisterType<CatalogModel>("org.kde.softwarecenter.catalog", 1, 0, "CatalogModel");
    qmlRegisterType<Catalog::CatalogStore>("org.kde.softwarecenter.catalog", 1, 0, "CatalogStore");
    qmlRegisterType<CatalogFilterModel>("org.kde.softwarecenter.catalog", 1, 0, "CatalogFilterModel");
    qmlRegisterType<SourceModel>("org.kde.softwarecenter.catalog", 1, 0, "SourceModel");
    qmlRegisterType<KNewStuffConfigModel>("org.kde.softwarecenter.knewstuff", 1, 0,
                                          "KNewStuffConfigModel");

    QQmlApplicationEngine engine;

    // Under a Bigscreen session the compositor removes decorations and the
    // shell provides window management; on a plain desktop we keep a normal
    // decorated window so both contexts behave sanely.
    const bool inBigscreen =
        qEnvironmentVariable("PLASMA_DEFAULT_SHELL") == QLatin1String("org.kde.plasma.bigscreen")
        || qEnvironmentVariable("DESKTOP_SESSION") == QLatin1String("plasma-bigscreen-wayland");
    engine.rootContext()->setContextProperty(QStringLiteral("inBigscreenSession"), inBigscreen);
    auto *uiSettings = new UiSettings(&app);
    engine.rootContext()->setContextProperty(QStringLiteral("uiSettings"), uiSettings);

    // M2 task 3: one shared real catalog, built on a worker thread at
    // startup; pages bind their models to this store.
    auto *catalogStore = new Catalog::CatalogStore(&app);
    if (qEnvironmentVariableIsSet("SC_FOCUS_DEBUG")) {
        auto logSig = [catalogStore](const char *what) {
            return [catalogStore, what](const QString &id) {
                fprintf(stderr, "SCSTORE t=%lld %s id=%s\n",
                        (long long)QDateTime::currentMSecsSinceEpoch() % 1000000,
                        what, id.isEmpty() ? "-" : qPrintable(id));
            };
        };
        QObject::connect(catalogStore, &Catalog::CatalogStore::identityAdded,
                         &app, logSig("added"));
        QObject::connect(catalogStore, &Catalog::CatalogStore::identityRemoved,
                         &app, logSig("removed"));
        QObject::connect(catalogStore, &Catalog::CatalogStore::identityChanged,
                         &app, logSig("changed"));
        QObject::connect(catalogStore, &Catalog::CatalogStore::catalogReloaded,
                         &app, [catalogStore]() {
                             int upd = 0;
                             for (const auto &ai : catalogStore->identities())
                                 if (ai.hasUpdate()) {
                                     ++upd;
                                     QString cands;
                                     for (const auto &a : ai.artifacts) {
                                         QString insts;
                                         for (const auto &i2 : ai.installations)
                                             if (i2.artifactKey == a.id)
                                                 insts += QStringLiteral(" %1").arg(i2.installedVersion);
                                         fprintf(stderr, "SCUPD %s art=%s inst:%s\n",
                                                 qPrintable(ai.name), qPrintable(a.id),
                                                 qPrintable(insts));
                                         for (const auto &v : a.versions)
                                             fprintf(stderr, "SCUPD   cand %s (%s)\n",
                                                     qPrintable(v.version), qPrintable(v.sourceId));
                                     }
                                 }
                             fprintf(stderr, "SCSTORE t=%lld reloaded identities=%d hasUpdate=%d\n",
                                     (long long)QDateTime::currentMSecsSinceEpoch()
                                         % 1000000,
                                     catalogStore->count(), upd);
                         });
    }
    auto *assembler = new Catalog::CatalogAssembler(catalogStore, &app);
    engine.rootContext()->setContextProperty(QStringLiteral("catalogStore"), catalogStore);
    engine.rootContext()->setContextProperty(QStringLiteral("catalogAssembler"), assembler);

    // M3.1: PackageKit transactions, Discover's desktop update flow
    // (docs/M3_PLAN.md). TransactionStore is what QML talks to.
    auto *pkClient = new PkClient(&app);
    auto *flatpakBridge = new FlatpakBridge(&app);
    auto *snapBridge = new SnapBridge(&app);
    auto *fwupdBridge = new FwupdBridge(&app);
    auto *transactionStore = new TransactionStore(&app);
    transactionStore->attach(pkClient);
    // M3.3: flatpak half of update discovery + apply (FlatpakTransaction,
    // never PackageKit — Discover's FlatpakBackend rule)
    transactionStore->attachFlatpak(flatpakBridge);
    // Discover backend parity: snapd and fwupd have their own backends; the
    // store chains their update checks after PackageKit and Flatpak.
    transactionStore->attachSnap(snapBridge);
    transactionStore->attachFwupd(fwupdBridge);
    // After a successful bulk transaction installed package state changed —
    // rebuild the catalog so the Updates page reflects reality (assemble() is async on
    // the worker thread; the assembler coalesces concurrent requests).
    QObject::connect(transactionStore, &TransactionStore::updatesApplied,
                     assembler, &Catalog::CatalogAssembler::assemble);
    // Same after a completed check: rebuild after PackageKit's refresh/update
    // query so the Updates section matches the backend's current state.
    QObject::connect(transactionStore, &TransactionStore::checkFinished,
                     assembler, [assembler](bool ok) {
                         if (ok)
                             assembler->assemble();
                     });
    engine.rootContext()->setContextProperty(QStringLiteral("pkClient"), pkClient);
    engine.rootContext()->setContextProperty(QStringLiteral("flatpakBridge"), flatpakBridge);
    engine.rootContext()->setContextProperty(QStringLiteral("snapBridge"), snapBridge);
    engine.rootContext()->setContextProperty(QStringLiteral("fwupdBridge"), fwupdBridge);
    auto *snapStoreModel = new SnapStoreModel(&app);
    snapStoreModel->setCatalogStore(catalogStore);
    engine.rootContext()->setContextProperty(QStringLiteral("snapStoreModel"), snapStoreModel);
    engine.rootContext()->setContextProperty(QStringLiteral("transactionStore"), transactionStore);

    // M3.5: ratings + reviews (read-only ODRS; write deferred)
    auto *odrs = new OdrsClient(&app);
    engine.rootContext()->setContextProperty(QStringLiteral("odrs"), odrs);

    // Home featured banner/carousel, synced with desktop Discover: the same
    // autoconfig.kde.org featured JSON Discover's own carousel fetches.
    // Refetched on every catalog build (cache TTL 24 h, stale offline).
    auto *featured = new FeaturedModel(&app);
    engine.rootContext()->setContextProperty(QStringLiteral("featuredModel"), featured);
    QObject::connect(assembler, &Catalog::CatalogAssembler::runningChanged,
                     &app, [featured, assembler]() {
                         if (!assembler->running())
                             featured->refresh();
                     });

    // Discover Home's Most Popular / Highest-Rated rails use the ODRS global
    // ratings snapshot, not per-app ratings calls.
    auto *odrsRank = new OdrsRankModel(&app);
    engine.rootContext()->setContextProperty(QStringLiteral("odrsRankModel"), odrsRank);
    odrsRank->refresh();

    // M2 task 2: identity icons from local AppStream/theme state; the
    // provider snapshot is rebuilt on every catalog swap
    auto *iconProvider = new CatalogIconProvider(&engine);
    engine.addImageProvider(QStringLiteral("catalog"), iconProvider);
    auto rebuildIconIndex = [iconProvider, catalogStore]() {
        iconProvider->setIconIndex(
            CatalogIconProvider::indexFromIdentities(catalogStore->identities()));
    };
    QObject::connect(catalogStore, &Catalog::CatalogStore::catalogReloaded, &app,
                     rebuildIconIndex);

    // Snap icons: download snapd icon URLs into the disk cache and record
    // them as identity icon files. Each landed icon refreshes the provider
    // snapshot once, then a single coalesced revision bump makes existing
    // cards re-request (the index must be in place before the bump rebinds
    // image URLs).
    auto *snapIcons = new Catalog::SnapIconFetcher(&app);
    snapIcons->setStore(catalogStore);
    snapIcons->setCacheDir(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/snap-icons"));
    auto *iconRefreshTimer = new QTimer(&app);
    iconRefreshTimer->setSingleShot(true);
    QObject::connect(snapIcons, &Catalog::SnapIconFetcher::identityIconChanged,
                     iconRefreshTimer, qOverload<>(&QTimer::start));
    QObject::connect(iconRefreshTimer, &QTimer::timeout, &app,
                     [rebuildIconIndex, catalogStore]() {
                         rebuildIconIndex();
                         catalogStore->bumpRevision();
                     });

    assembler->assemble();

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        []() { QCoreApplication::exit(1); }, Qt::QueuedConnection);

    // QML warnings to stderr unconditionally: this host's logging rules
    // suppress categorized output, hiding binding errors otherwise.
    // focus-transition trace (SC_FOCUS_DEBUG): timestamped, cause-agnostic
    // so spontaneous focus moves (no key event) become visible
    QObject::connect(&engine, &QQmlEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &w : warnings)
                             fprintf(stderr, "SCQML %s\n",
                                     qPrintable(w.toString()));
                     });

    engine.load(QUrl(QStringLiteral("qrc:/src/qml/Main.qml")));
    // focus-transition trace: cause-agnostic, timestamped (M2.5 grip pass)
    for (QObject *o : engine.rootObjects()) {
        if (auto *w = qobject_cast<QQuickWindow *>(o)) {
            QObject::connect(w, &QQuickWindow::activeFocusItemChanged, &app,
                             [w]() {
                                 QQuickItem *f = w->activeFocusItem();
                                 fprintf(stderr, "SCFOCUS3 t=%lld focus=%s\n",
                                         (long long)QDateTime::currentMSecsSinceEpoch()
                                             % 1000000,
                                         f ? f->objectName().toUtf8().constData()
                                           : "null");
                             });
        }
    }

    if (qEnvironmentVariableIsSet("SC_FOCUS_DEBUG")) {
        for (QObject *obj : engine.rootObjects())
            obj->installEventFilter(new FocusDebugFilter());
    }
    return app.exec();
}
