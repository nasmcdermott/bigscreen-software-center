/*
 * FwupdBridge — libfwupd firmware updates on a worker thread. See
 * docs/M3_PLAN.md and the FwupdBridge class docs.
 *
 * fwupd 2.x is async-only (GAsyncReadyCallback + GMainLoop). The worker
 * thread runs a private GMainLoop around each operation, so the blocking
 * happens off the GUI thread and results come back as queued signals.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

// Must precede any Qt include: GLib headers declare fields named "signals"
// (same treatment as flatpakbridge.cpp).
#define QT_NO_SIGNALS_SLOTS_KEYWORDS

#include "fwupdbridge.h"

#include <QThread>
#include <memory>

#include <fwupd.h>

namespace
{
struct PtrArrayGuard {
    void operator()(GPtrArray *p) const
    {
        if (p)
            g_ptr_array_unref(p);
    }
};
using ClientGuard = std::unique_ptr<FwupdClient, void (*)(FwupdClient *)>;

// One GMainLoop spun per operation on the worker thread; the async callback
// records the result and quits the loop.
struct SyncContext {
    GMainLoop *loop = nullptr;
    GPtrArray *result = nullptr; // owned
    GError *err = nullptr;
    bool done = false;

    ~SyncContext()
    {
        if (loop)
            g_main_loop_unref(loop);
        if (err)
            g_error_free(err);
        if (result)
            g_ptr_array_unref(result);
    }
    QString message() const
    {
        return err ? QString::fromUtf8(err->message) : QString();
    }
};

void quitLoop(GObject *, GAsyncResult *, gpointer user)
{
    auto *ctx = static_cast<SyncContext *>(user);
    if (ctx->loop && g_main_loop_is_running(ctx->loop))
        g_main_loop_quit(ctx->loop);
}
} // namespace

// Lives on the worker thread; drives the fwupd operations.
class FwupdBridge::Worker : public QObject
{
    Q_OBJECT
public:
    explicit Worker() = default;

    void runListUpdates()
    {
        QVariantList out;
        SyncContext ctx;
        ClientGuard client(fwupd_client_new(), [](FwupdClient *c) { g_object_unref(c); });

        fwupd_client_connect_async(client.get(), nullptr,
            [](GObject *src, GAsyncResult *res, gpointer user) {
                auto *c = FWUPD_CLIENT(src);
                auto *p = static_cast<SyncContext *>(user);
                fwupd_client_connect_finish(c, res, &p->err);
                quitLoop(src, res, user);
            }, &ctx);
        g_main_loop_run(ctx.loop = g_main_loop_new(nullptr, TRUE));
        if (ctx.err) {
            const QString message = ctx.message();
            g_main_loop_unref(ctx.loop);
            ctx.loop = nullptr;
            Q_EMIT updatesDone(out, message);
            return;
        }
        g_main_loop_unref(ctx.loop);
        ctx.loop = nullptr;

        // enumerate devices; each device with upgrades gets one query
        SyncContext devCtx;
        fwupd_client_get_devices_async(client.get(), nullptr,
            [](GObject *src, GAsyncResult *res, gpointer user) {
                auto *c = FWUPD_CLIENT(src);
                auto *p = static_cast<SyncContext *>(user);
                p->result = fwupd_client_get_devices_finish(c, res, &p->err);
                quitLoop(src, res, user);
            }, &devCtx);
        g_main_loop_run(devCtx.loop = g_main_loop_new(nullptr, TRUE));
        g_main_loop_unref(devCtx.loop);
        devCtx.loop = nullptr;
        if (devCtx.err || !devCtx.result) {
            const QString message = devCtx.message();
            Q_EMIT updatesDone(out, message);
            return;
        }

        GPtrArray *devices = devCtx.result;
        devCtx.result = nullptr; // transferred to devices below
        std::unique_ptr<GPtrArray, PtrArrayGuard> deviceGuard(devices);
        for (uint i = 0; i < devices->len; ++i) {
            auto *device = static_cast<FwupdDevice *>(g_ptr_array_index(devices, i));
            const QString deviceId = QString::fromUtf8(fwupd_device_get_id(device));
            if (deviceId.isEmpty())
                continue;

            SyncContext upCtx;
            fwupd_client_get_upgrades_async(client.get(), deviceId.toUtf8().constData(),
                nullptr,
                [](GObject *src, GAsyncResult *res, gpointer user) {
                    auto *c = FWUPD_CLIENT(src);
                    auto *p = static_cast<SyncContext *>(user);
                    p->result = fwupd_client_get_upgrades_finish(FWUPD_CLIENT(src), res, &p->err);
                    quitLoop(src, res, user);
                }, &upCtx);
            g_main_loop_run(upCtx.loop = g_main_loop_new(nullptr, TRUE));
            g_main_loop_unref(upCtx.loop);
            upCtx.loop = nullptr;
            if (upCtx.err || !upCtx.result || upCtx.result ? upCtx.result->len : 0 == 0)
                continue; // device has no updates: not a row

            // one row per update device; the default release carries the
            // new version
            for (uint j = 0; upCtx.result && j < upCtx.result->len; ++j) {
                auto *upd = static_cast<FwupdDevice *>(g_ptr_array_index(upCtx.result, j));
                const QString updId = QString::fromUtf8(fwupd_device_get_id(upd));
                FwupdRelease *release = fwupd_device_get_release_default(upd);
                QVariantMap m;
                m.insert(QStringLiteral("deviceId"), updId.isEmpty() ? deviceId : updId);
                m.insert(QStringLiteral("deviceName"),
                         QString::fromUtf8(fwupd_device_get_name(upd)));
                m.insert(QStringLiteral("summary"),
                         QString::fromUtf8(fwupd_device_get_summary(upd)));
                m.insert(QStringLiteral("currentVersion"),
                         QString::fromUtf8(fwupd_device_get_version(upd)));
                m.insert(QStringLiteral("updateVersion"),
                         release && fwupd_release_get_version(release)
                             ? QString::fromUtf8(fwupd_release_get_version(release))
                             : QString());
                m.insert(QStringLiteral("sizeBytes"), qint64(0));
                out.append(m);
            }
        }
        Q_EMIT updatesDone(out, QString());
    }

    void runInstall(const QString &deviceId)
    {
        SyncContext ctx;
        ClientGuard client(fwupd_client_new(), [](FwupdClient *c) { g_object_unref(c); });
        fwupd_client_connect_async(client.get(), nullptr,
            [](GObject *src, GAsyncResult *res, gpointer user) {
                auto *c = FWUPD_CLIENT(src);
                auto *p = static_cast<SyncContext *>(user);
                fwupd_client_connect_finish(c, res, &p->err);
                quitLoop(src, res, user);
            }, &ctx);
        g_main_loop_run(ctx.loop = g_main_loop_new(nullptr, TRUE));
        g_main_loop_unref(ctx.loop);
        ctx.loop = nullptr;
        if (ctx.err) {
            Q_EMIT installDone(deviceId, false, ctx.message());
            return;
        }
        const QByteArray idUtf8 = deviceId.toUtf8();
        // fwupd resolves the update payload for the device itself; passing
        // no filename installs the device's default update release.
        fwupd_client_install_async(client.get(), idUtf8.constData(), nullptr,
            FWUPD_INSTALL_FLAG_NONE, nullptr,
            [](GObject *src, GAsyncResult *res, gpointer user) {
                auto *c = FWUPD_CLIENT(src);
                auto *p = static_cast<SyncContext *>(user);
                GError *installErr = nullptr;
                fwupd_client_install_finish(c, res, &installErr);
                if (installErr && !p->err)
                    p->err = installErr; // transfer
                else if (installErr)
                    g_error_free(installErr);
                quitLoop(src, res, user);
            }, &ctx);
        g_main_loop_run(ctx.loop = g_main_loop_new(nullptr, TRUE));
        g_main_loop_unref(ctx.loop);
        ctx.loop = nullptr;
        if (ctx.err) {
            Q_EMIT installDone(deviceId, false, ctx.message());
            return;
        }
        Q_EMIT installDone(deviceId, true, QString());
    }

Q_SIGNALS:
    void installDone(const QString &deviceId, bool success, const QString &message);
    void updatesDone(const QVariantList &updates, const QString &error);
};

FwupdBridge::FwupdBridge(QObject *parent)
    : QObject(parent)
{
}

FwupdBridge::FwupdBridge(TestOperations operations, QObject *parent)
    : QObject(parent)
    , m_testOperations(std::move(operations))
    , m_usingTestOperations(true)
{
}

FwupdBridge::~FwupdBridge()
{
    if (m_workerThread) {
        m_workerThread->quit();
        m_workerThread->wait();
    }
}

bool FwupdBridge::busy() const
{
    return m_busy;
}

void FwupdBridge::setBusy(bool busy)
{
    if (busy != m_busy) {
        m_busy = busy;
        Q_EMIT busyChanged(busy);
    }
}

void FwupdBridge::ensureWorker()
{
    if (m_workerThread)
        return;
    m_workerThread = new QThread(this);
    m_worker = new Worker();
    m_worker->moveToThread(m_workerThread);
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &Worker::installDone, this,
            [this](const QString &deviceId, bool success, const QString &message) {
        setBusy(false);
        Q_EMIT opFinished(deviceId, success, message);
    });
    connect(m_worker, &Worker::updatesDone, this,
            [this](const QVariantList &updates, const QString &error) {
        qWarning("SCFWUP updatesDone count=%d err=%s", updates.size(),
            error.isEmpty() ? "-" : error.toUtf8().constData());
        setBusy(false);
        if (!error.isEmpty())
            Q_EMIT errorOccurred(error);
        Q_EMIT updatesResolved(updates);
    });
    m_workerThread->start();
}

void FwupdBridge::listUpdates()
{
    if (m_usingTestOperations) {
        // tests emit updatesResolved directly at the right point in the
        // store's check chain; no fwupd enumeration here
        return;
    }
    if (m_busy) {
        Q_EMIT errorOccurred(QStringLiteral("another firmware operation is running"));
        Q_EMIT updatesResolved({});
        return;
    }
    ensureWorker();
    setBusy(true);
    QMetaObject::invokeMethod(m_worker, [w = m_worker]() {
        w->runListUpdates();
    }, Qt::QueuedConnection);
}

void FwupdBridge::installUpdate(const QString &deviceId)
{
    if (m_usingTestOperations) {
        if (m_busy) {
            Q_EMIT opFinished(deviceId, false,
                              QStringLiteral("another firmware operation is running"));
            return;
        }
        setBusy(true);
        if (m_testOperations.install) {
            m_testOperations.install(deviceId);
            setBusy(false);
            Q_EMIT opFinished(deviceId, true, QString());
        }
        return;
    }
    if (m_busy) {
        Q_EMIT opFinished(deviceId, false, QStringLiteral("another firmware operation is running"));
        return;
    }
    ensureWorker();
    setBusy(true);
    QMetaObject::invokeMethod(m_worker, [w = m_worker, deviceId]() {
        w->runInstall(deviceId);
    }, Qt::QueuedConnection);
}

#include "fwupdbridge.moc"
