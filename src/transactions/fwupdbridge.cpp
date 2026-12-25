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

} // namespace

// Lives on the worker thread; drives the fwupd operations.
class FwupdBridge::Worker : public QObject
{
    Q_OBJECT
public:
    explicit Worker() = default;

    // One client per worker, created here and never finalized:
    // fwupd_client_finalize tears down a GLib main context that can still
    // be locked from an idle callback (live SIGABRT in g_mutex_clear).
    // fwupdmgr keeps its client for the process lifetime for the same
    // reason; this thread ends with the process.
    FwupdClient *ensureClient()
    {
        if (!m_client) {
            m_client = fwupd_client_new();
        }
        return m_client;
    }

    void runListUpdates()
    {
        QVariantList out;
        FwupdClient *client = ensureClient();

        // SYNC libfwupd calls: GLib's *_sync wrappers push their own
        // thread-default main context, which plain QThreads (Qt GLib
        // dispatcher) do not iterate — the previous async+g_main_loop_run
        // pattern scheduled the completion callback on a context nobody
        // ran, wedging the whole Updates check chain after the snap leg.
        if (!fwupd_client_connect(client, nullptr, nullptr)) {
            Q_EMIT updatesDone(out, QStringLiteral("fwupd connection failed"));
            return;
        }

        // enumerate devices; each device with upgrades gets one query
        GPtrArray *devices = fwupd_client_get_devices(client, nullptr, nullptr);
        if (!devices) {
            Q_EMIT updatesDone(out, QStringLiteral("fwupd device enumeration failed"));
            return;
        }
        std::unique_ptr<GPtrArray, PtrArrayGuard> deviceGuard(devices);
        for (uint i = 0; i < devices->len; ++i) {
            auto *device = static_cast<FwupdDevice *>(g_ptr_array_index(devices, i));
            const QString deviceId = QString::fromUtf8(fwupd_device_get_id(device));
            if (deviceId.isEmpty())
                continue;

            GError *upErr = nullptr;
            GPtrArray *upgrades = fwupd_client_get_upgrades(
                client, deviceId.toUtf8().constData(), nullptr, &upErr);
            if (upErr)
                g_error_free(upErr);
            if (!upgrades || upgrades->len == 0)
                continue; // device has no updates: not a row
            std::unique_ptr<GPtrArray, PtrArrayGuard> upgradeGuard(upgrades);

            // one row per update device; the default release carries the
            // new version
            for (uint j = 0; j < upgrades->len; ++j) {
                auto *upd = static_cast<FwupdDevice *>(g_ptr_array_index(upgrades, j));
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
        FwupdClient *client = ensureClient();
        // sync API — see runListUpdates for the rationale
        if (!fwupd_client_connect(client, nullptr, nullptr)) {
            Q_EMIT installDone(deviceId, false, QStringLiteral("fwupd connection failed"));
            return;
        }
        const QByteArray idUtf8 = deviceId.toUtf8();
        // fwupd resolves the update payload for the device itself; passing
        // no filename installs the device's default update release.
        GError *installErr = nullptr;
        const gboolean ok = fwupd_client_install(client, idUtf8.constData(),
            nullptr, FWUPD_INSTALL_FLAG_NONE, nullptr, &installErr);
        if (!ok) {
            const QString message = installErr
                ? QString::fromUtf8(installErr->message)
                : QStringLiteral("fwupd install failed");
            if (installErr)
                g_error_free(installErr);
            Q_EMIT installDone(deviceId, false, message);
            return;
        }
        Q_EMIT installDone(deviceId, true, QString());
    }

Q_SIGNALS:
    void installDone(const QString &deviceId, bool success, const QString &message);
    void updatesDone(const QVariantList &updates, const QString &error);

private:
    FwupdClient *m_client = nullptr;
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
