/*
 * FlatpakBridge — libflatpak install/update/uninstall, mirroring how
 * Plasma Discover's FlatpakBackend applies flatpak changes (a
 * FlatpakTransaction, not PackageKit). See docs/M3_PLAN.md.
 *
 * The blocking flatpak_transaction_run() happens on a worker thread; results
 * come back as queued signals. One operation at a time (busy flag).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

// Must precede any Qt include: glib's gdbusintrospection.h has a struct
// field literally named "signals", which Qt's "#define signals public"
// otherwise rewrites (same treatment as packagereader.cpp).
#define QT_NO_SIGNALS_SLOTS_KEYWORDS

#include "flatpakbridge.h"

#include <flatpak.h>

#include <QThread>
#include <memory>

namespace
{
struct Guard {
    GError *err = nullptr;
    ~Guard()
    {
        if (err) {
            g_error_free(err);
        }
    }
    GError **operator&()
    {
        return &err;
    }
    QString message() const
    {
        return err ? QString::fromUtf8(err->message) : QString();
    }
};

template<typename T, void (*F)(void *)>
struct GDeleter {
    void operator()(T *p) const
    {
        if (p) {
            F(p);
        }
    }
};

using InstGuard = GDeleter<FlatpakInstallation, g_object_unref>;
using TxGuard = GDeleter<FlatpakTransaction, g_object_unref>;
struct PtrArrayGuard {
    void operator()(GPtrArray *p) const
    {
        if (p)
            g_ptr_array_unref(p);
    }
};
using RemoteRefGuard = PtrArrayGuard;

// flatpak_transaction_add_install takes the REMOTE as its first argument:
// installing by ref alone never worked (the ref went into the remote slot
// and the call failed with "not a valid remote"). Resolve the remote by
// asking each configured system remote for its refs — the one that serves
// the exact ref is where the install comes from (Discover resolves the
// same way through its flatpak backend).
QString resolveRemoteForRef(FlatpakInstallation *inst, const QString &ref, Guard &err)
{
    GPtrArray *rawRemotes = flatpak_installation_list_remotes(inst, nullptr, &err);
    if (!rawRemotes)
        return {};
    std::unique_ptr<GPtrArray, RemoteRefGuard> remotes(rawRemotes);
    for (uint i = 0; i < remotes->len; ++i) {
        auto *remote = static_cast<FlatpakRemote *>(g_ptr_array_index(remotes.get(), i));
        if (flatpak_remote_get_disabled(remote) != FALSE)
            continue;
        const QString remoteName = QString::fromUtf8(flatpak_remote_get_name(remote));
        Guard remoteErr;
        GPtrArray *rawRefs = flatpak_installation_list_remote_refs_sync(
            inst, remoteName.toUtf8().constData(), nullptr, &remoteErr);
        if (!rawRefs)
            continue; // unreachable remote: try the next one
        std::unique_ptr<GPtrArray, RemoteRefGuard> refs(rawRefs);
        for (uint j = 0; j < refs->len; ++j) {
            auto *remoteRef = static_cast<FlatpakRef *>(g_ptr_array_index(refs.get(), j));
            gchar *formatted = flatpak_ref_format_ref(remoteRef);
            const QString candidate = QString::fromUtf8(formatted);
            g_free(formatted);
            if (candidate == ref)
                return remoteName;
        }
    }
    return {};
}
}

// Lives on the worker thread; does the blocking transaction work.
class FlatpakBridge::Worker : public QObject
{
    Q_OBJECT
public:
    explicit Worker() = default;

    void runOp(const QString &ref, int opInt)
    {
        const auto op = static_cast<FlatpakBridge::Op>(opInt);
        Guard err;
        FlatpakInstallation *rawInst = flatpak_installation_new_system(nullptr, &err);
        if (!rawInst) {
            Q_EMIT done(opInt, ref, false, err.message());
            return;
        }
        std::unique_ptr<FlatpakInstallation, InstGuard> inst(rawInst);

        FlatpakTransaction *rawTx = flatpak_transaction_new_for_installation(inst.get(), nullptr, &err);
        if (!rawTx) {
            Q_EMIT done(opInt, ref, false, err.message());
            return;
        }
        std::unique_ptr<FlatpakTransaction, TxGuard> tx(rawTx);

        const QByteArray refUtf8 = ref.toUtf8();
        gboolean ok = FALSE;
        switch (op) {
        case FlatpakBridge::Op::Install: {
            const QString remote = resolveRemoteForRef(inst.get(), ref, err);
            if (remote.isEmpty()) {
                Q_EMIT done(opInt, ref, false,
                            QStringLiteral("no configured remote provides %1")
                                .arg(ref));
                return;
            }
            const QByteArray remoteUtf8 = remote.toUtf8();
            ok = flatpak_transaction_add_install(tx.get(), remoteUtf8.constData(),
                    refUtf8.constData(), nullptr, &err);
            break;
        }
        case FlatpakBridge::Op::Update:
            ok = flatpak_transaction_add_update(tx.get(), refUtf8.constData(),
                    nullptr, nullptr, &err);
            break;
        case FlatpakBridge::Op::Uninstall:
            ok = flatpak_transaction_add_uninstall(tx.get(), refUtf8.constData(), &err);
            break;
        }
        if (!ok) {
            Q_EMIT done(opInt, ref, false, err.message());
            return;
        }
        if (!flatpak_transaction_run(tx.get(), nullptr, &err)) {
            Q_EMIT done(opInt, ref, false, err.message());
            return;
        }
        Q_EMIT done(opInt, ref, true, QString());
    }

    void runListUpdates()
    {
        QVariantList out;
        Guard err;
        FlatpakInstallation *rawInst = flatpak_installation_new_system(nullptr, &err);
        if (!rawInst) {
            Q_EMIT updatesDone(out, err.message());
            return;
        }
        std::unique_ptr<FlatpakInstallation, InstGuard> inst(rawInst);

        GPtrArray *refs =
            flatpak_installation_list_installed_refs_for_update(inst.get(), nullptr, &err);
        if (!refs) {
            Q_EMIT updatesDone(out, err.message());
            return;
        }
        for (uint i = 0; i < refs->len; ++i) {
            auto *r = static_cast<FlatpakInstalledRef *>(g_ptr_array_index(refs, i));
            if (flatpak_ref_get_kind(FLATPAK_REF(r)) != FLATPAK_REF_KIND_APP) {
                g_object_unref(r);
                continue;
            }
            const char *ver = flatpak_installed_ref_get_appdata_version(r);
            QVariantMap m;
            m.insert(QStringLiteral("ref"),
                QStringLiteral("app/%1/%2/%3")
                    .arg(QString::fromUtf8(flatpak_ref_get_name(FLATPAK_REF(r))),
                        QString::fromUtf8(flatpak_ref_get_arch(FLATPAK_REF(r))),
                        QString::fromUtf8(flatpak_ref_get_branch(FLATPAK_REF(r)))));
            m.insert(QStringLiteral("name"),
                QString::fromUtf8(flatpak_ref_get_name(FLATPAK_REF(r))));
            m.insert(QStringLiteral("arch"),
                QString::fromUtf8(flatpak_ref_get_arch(FLATPAK_REF(r))));
            m.insert(QStringLiteral("branch"),
                QString::fromUtf8(flatpak_ref_get_branch(FLATPAK_REF(r))));
            m.insert(QStringLiteral("installedVersion"),
                ver ? QString::fromUtf8(ver) : QString());
            out.append(m);
            g_object_unref(r);
        }
        g_ptr_array_unref(refs);
        Q_EMIT updatesDone(out, QString());
    }

Q_SIGNALS:
    void done(int op, const QString &ref, bool success, const QString &message);
    void updatesDone(const QVariantList &updates, const QString &error);
};

FlatpakBridge::FlatpakBridge(QObject *parent)
    : QObject(parent)
{
}

FlatpakBridge::~FlatpakBridge()
{
    if (m_workerThread) {
        m_workerThread->quit();
        m_workerThread->wait();
    }
}

bool FlatpakBridge::busy() const
{
    return m_busy;
}

void FlatpakBridge::setBusy(bool busy)
{
    if (busy != m_busy) {
        m_busy = busy;
        Q_EMIT busyChanged(busy);
    }
}

void FlatpakBridge::ensureWorker()
{
    if (m_workerThread) {
        return;
    }
    m_workerThread = new QThread(this);
    m_worker = new Worker();
    m_worker->moveToThread(m_workerThread);
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &Worker::done, this, [this](int op, const QString &ref, bool success, const QString &message) {
        setBusy(false);
        Q_EMIT opFinished(static_cast<Op>(op), ref, success, message);
    });
    connect(m_worker, &Worker::updatesDone, this, [this](const QVariantList &updates, const QString &error) {
        qWarning("SCFLAT updatesDone count=%d err=%s", updates.size(),
            error.isEmpty() ? "-" : error.toUtf8().constData());
        setBusy(false);
        if (!error.isEmpty()) {
            Q_EMIT errorOccurred(error);
        }
        Q_EMIT updatesResolved(updates);
    });
    m_workerThread->start();
}

void FlatpakBridge::runOp(const QString &ref, Op op)
{
    if (m_busy) {
        Q_EMIT opFinished(op, ref, false, QStringLiteral("another flatpak operation is running"));
        return;
    }
    ensureWorker();
    setBusy(true);
    QMetaObject::invokeMethod(m_worker, [w = m_worker, ref, op]() {
        w->runOp(ref, static_cast<int>(op));
    }, Qt::QueuedConnection);
}

void FlatpakBridge::installRef(const QString &ref)
{
    runOp(ref, Op::Install);
}

void FlatpakBridge::listUpdates()
{
    qWarning("SCFLAT listUpdates enter busy=%d", m_busy ? 1 : 0);
    if (m_busy) {
        Q_EMIT errorOccurred(QStringLiteral("another flatpak operation is running"));
        Q_EMIT updatesResolved({});
        return;
    }
    ensureWorker();
    setBusy(true);
    QMetaObject::invokeMethod(m_worker, [w = m_worker]() {
        w->runListUpdates();
    }, Qt::QueuedConnection);
}

void FlatpakBridge::updateRef(const QString &ref)
{
    runOp(ref, Op::Update);
}

void FlatpakBridge::uninstallRef(const QString &ref)
{
    runOp(ref, Op::Uninstall);
}

QVariantList FlatpakBridge::listInstalled()
{
    QVariantList out;
    Guard err;
    FlatpakInstallation *rawInst = flatpak_installation_new_system(nullptr, &err);
    if (!rawInst) {
        Q_EMIT errorOccurred(err.message());
        return out;
    }
    std::unique_ptr<FlatpakInstallation, InstGuard> inst(rawInst);

    GPtrArray *refs = flatpak_installation_list_installed_refs(inst.get(), nullptr, &err);
    if (!refs) {
        Q_EMIT errorOccurred(err.message());
        return out;
    }
    for (uint i = 0; i < refs->len; ++i) {
        auto *r = static_cast<FlatpakRef *>(g_ptr_array_index(refs, i));
        QVariantMap m;
        m.insert(QStringLiteral("ref"), QString::fromUtf8(flatpak_ref_get_name(r)));
        m.insert(QStringLiteral("kind"),
            flatpak_ref_get_kind(r) == FLATPAK_REF_KIND_APP ? QStringLiteral("app")
                                                            : QStringLiteral("runtime"));
        m.insert(QStringLiteral("arch"), QString::fromUtf8(flatpak_ref_get_arch(r)));
        m.insert(QStringLiteral("branch"), QString::fromUtf8(flatpak_ref_get_branch(r)));
        out.append(m);
        g_object_unref(r);
    }
    g_ptr_array_unref(refs);
    return out;
}

QVariantList FlatpakBridge::listRemotes()
{
    QVariantList out;
    Guard err;
    FlatpakInstallation *rawInst = flatpak_installation_new_system(nullptr, &err);
    if (!rawInst) {
        Q_EMIT errorOccurred(err.message());
        return out;
    }
    std::unique_ptr<FlatpakInstallation, InstGuard> inst(rawInst);

    GPtrArray *remotes = flatpak_installation_list_remotes(inst.get(), nullptr, &err);
    if (!remotes) {
        Q_EMIT errorOccurred(err.message());
        return out;
    }
    for (uint i = 0; i < remotes->len; ++i) {
        auto *remote = static_cast<FlatpakRemote *>(g_ptr_array_index(remotes, i));
        QVariantMap m;
        m.insert(QStringLiteral("name"), QString::fromUtf8(flatpak_remote_get_name(remote)));
        m.insert(QStringLiteral("url"), QString::fromUtf8(flatpak_remote_get_url(remote)));
        m.insert(QStringLiteral("disabled"), flatpak_remote_get_disabled(remote));
        out.append(m);
        g_object_unref(remote);
    }
    g_ptr_array_unref(remotes);
    return out;
}

#include "flatpakbridge.moc"
