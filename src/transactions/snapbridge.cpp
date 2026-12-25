/*
 * SnapBridge — snapd-qt install/refresh/remove on a worker thread.
 * See docs/M3_PLAN.md and SnapBridge class docs.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "snapbridge.h"

#include <QEventLoop>
#include <QThread>

#include <Snapd/Client>
#include <Snapd/Request>
#include <Snapd/Snap>

// Lives on the worker thread; drives the blocking snapd operations.
class SnapBridge::Worker : public QObject
{
    Q_OBJECT
public:
    explicit Worker() = default;

    void runOp(const QString &name, int opInt)
    {
        const auto op = static_cast<SnapBridge::Op>(opInt);
        QSnapdClient client;
        auto *connectRequest = client.connect();
        connectSync(connectRequest);
        if (connectRequest->error() != QSnapdRequest::NoError) {
            Q_EMIT done(opInt, name, false, connectRequest->errorString());
            return;
        }

        QSnapdRequest *request = nullptr;
        switch (op) {
        case SnapBridge::Op::Install:
            request = client.install(name, QString());
            break;
        case SnapBridge::Op::Refresh:
            request = client.refresh(name);
            break;
        case SnapBridge::Op::Remove:
            request = client.remove(name);
            break;
        }
        if (!request) {
            Q_EMIT done(opInt, name, false,
                        QStringLiteral("Could not start snapd transaction"));
            return;
        }
        connectSync(request);
        if (request->error() != QSnapdRequest::NoError)
            Q_EMIT done(opInt, name, false, request->errorString());
        else
            Q_EMIT done(opInt, name, true, QString());
    }

    void runListUpdates()
    {
        QVariantList out;
        QSnapdClient client;
        auto *connectRequest = client.connect();
        connectRequest->runSync();
        if (connectRequest->error() != QSnapdRequest::NoError) {
            Q_EMIT updatesDone(out, connectRequest->errorString());
            return;
        }
        auto *snapsRequest = client.getSnaps();
        snapsRequest->runSync();
        if (snapsRequest->error() != QSnapdRequest::NoError) {
            Q_EMIT updatesDone(out, snapsRequest->errorString());
            return;
        }
        // snapd-qt has no bulk refreshable query: compare each installed
        // snap's revision against the store (same approach as the catalog
        // reader).
        for (int i = 0; i < snapsRequest->snapCount(); ++i) {
            QSnapdSnap *snap = snapsRequest->snap(i);
            auto *findRequest = client.find(QSnapdClient::MatchName, snap->name());
            findRequest->runSync();
            if (findRequest->error() != QSnapdRequest::NoError
                || findRequest->snapCount() == 0) {
                continue; // store unreachable for this snap: skip its marker
            }
            QSnapdSnap *storeSnap = findRequest->snap(0);
            if (storeSnap->revision() == snap->revision())
                continue;
            QVariantMap m;
            m.insert(QStringLiteral("name"), snap->name());
            m.insert(QStringLiteral("installedVersion"), snap->version());
            m.insert(QStringLiteral("installedRevision"), snap->revision());
            m.insert(QStringLiteral("version"), storeSnap->version());
            m.insert(QStringLiteral("revision"), storeSnap->revision());
            out.append(m);
        }
        Q_EMIT updatesDone(out, QString());
    }

Q_SIGNALS:
    void done(int op, const QString &name, bool success, const QString &message);
    void updatesDone(const QVariantList &updates, const QString &error);

private:
    // Run one snapd request to completion on the worker thread's event loop.
    void connectSync(QSnapdRequest *request)
    {
        if (!request)
            return;
        // runSync() drives snapd-qt's own GLib main context and carries a
        // built-in timeout; the old QEventLoop-over-runAsync hack never
        // completed on a plain QThread (no GLib context there), which wedged
        // the whole Updates check chain after the flatpak leg.
        request->runSync();
    }
};

SnapBridge::SnapBridge(QObject *parent)
    : QObject(parent)
{
}

SnapBridge::SnapBridge(TestOperations operations, QObject *parent)
    : QObject(parent)
    , m_testOperations(std::move(operations))
    , m_usingTestOperations(true)
{
}

SnapBridge::~SnapBridge()
{
    if (m_workerThread) {
        m_workerThread->quit();
        m_workerThread->wait();
    }
}

bool SnapBridge::busy() const
{
    return m_busy;
}

void SnapBridge::setBusy(bool busy)
{
    if (busy != m_busy) {
        m_busy = busy;
        Q_EMIT busyChanged(busy);
    }
}

void SnapBridge::ensureWorker()
{
    if (m_workerThread) {
        return;
    }
    m_workerThread = new QThread(this);
    m_worker = new Worker();
    m_worker->moveToThread(m_workerThread);
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &Worker::done, this,
            [this](int op, const QString &name, bool success, const QString &message) {
        setBusy(false);
        Q_EMIT opFinished(static_cast<Op>(op), name, success, message);
    });
    connect(m_worker, &Worker::updatesDone, this,
            [this](const QVariantList &updates, const QString &error) {
        qWarning("SCSNAP updatesDone count=%d err=%s", updates.size(),
            error.isEmpty() ? "-" : error.toUtf8().constData());
        setBusy(false);
        if (!error.isEmpty())
            Q_EMIT errorOccurred(error);
        Q_EMIT updatesResolved(updates);
    });
    m_workerThread->start();
}

void SnapBridge::runOp(const QString &name, Op op)
{
    if (m_usingTestOperations) {
        if (m_busy) {
            Q_EMIT opFinished(op, name, false,
                              QStringLiteral("another snap operation is running"));
            return;
        }
        setBusy(true);
        auto finish = [this, op, name](bool ok) {
            setBusy(false);
            Q_EMIT opFinished(op, name, ok, ok ? QString() : QStringLiteral("snap operation failed"));
        };
        switch (op) {
        case Op::Install:
            if (m_testOperations.install) {
                m_testOperations.install(name);
                finish(true);
            }
            break;
        case Op::Refresh:
            if (m_testOperations.refresh) {
                m_testOperations.refresh(name);
                finish(true);
            }
            break;
        case Op::Remove:
            if (m_testOperations.remove) {
                m_testOperations.remove(name);
                finish(true);
            }
            break;
        }
        return;
    }

    if (m_busy) {
        Q_EMIT opFinished(op, name, false, QStringLiteral("another snap operation is running"));
        return;
    }
    ensureWorker();
    setBusy(true);
    QMetaObject::invokeMethod(m_worker, [w = m_worker, name, op]() {
        w->runOp(name, static_cast<int>(op));
    }, Qt::QueuedConnection);
}

void SnapBridge::installSnap(const QString &name)
{
    runOp(name, Op::Install);
}

void SnapBridge::refreshSnap(const QString &name)
{
    runOp(name, Op::Refresh);
}

void SnapBridge::removeSnap(const QString &name)
{
    runOp(name, Op::Remove);
}

void SnapBridge::listUpdates()
{
    if (m_usingTestOperations) {
        // tests emit updatesResolved directly at the right point in the
        // store's check chain; no store enumeration here
        return;
    }
    if (m_busy) {
        Q_EMIT errorOccurred(QStringLiteral("another snap operation is running"));
        Q_EMIT updatesResolved({});
        return;
    }
    ensureWorker();
    setBusy(true);
    QMetaObject::invokeMethod(m_worker, [w = m_worker]() {
        w->runListUpdates();
    }, Qt::QueuedConnection);
}

#include "snapbridge.moc"
