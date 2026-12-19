/*
 * FlatpakBridge — libflatpak install/update/uninstall via FlatpakTransaction
 * on a worker thread. See docs/M3_PLAN.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>
#include <QVariantList>

/*
 * Mirrors Discover's FlatpakBackend: flatpak changes never go through
 * PackageKit — they run as a FlatpakTransaction against the system
 * installation. One operation at a time.
 */
class FlatpakBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    enum Op {
        Install,
        Update,
        Uninstall,
    };
    Q_ENUM(Op)

    explicit FlatpakBridge(QObject *parent = nullptr);
    ~FlatpakBridge() override;

    bool busy() const;

    Q_INVOKABLE QVariantList listInstalled();
    Q_INVOKABLE QVariantList listRemotes();
    /* Read-only update discovery on the worker thread: libflatpak's
     * list_installed_refs_for_update (installed app refs whose remote
     * commit differs). Each map: ref, name, arch, branch, installedVersion.
     */
    Q_INVOKABLE void listUpdates();
    Q_INVOKABLE void installRef(const QString &ref);
    Q_INVOKABLE void updateRef(const QString &ref);
    Q_INVOKABLE void uninstallRef(const QString &ref);

Q_SIGNALS:
    void busyChanged(bool busy);
    // ref is the full flatpak ref (app/com.example.App/x86_64/stable)
    void opFinished(FlatpakBridge::Op op, const QString &ref, bool success,
        const QString &message);
    void errorOccurred(const QString &message);
    void updatesResolved(const QVariantList &updates);

private:
    class Worker;
    void ensureWorker();
    void setBusy(bool busy);
    void runOp(const QString &ref, Op op);

    class Worker *m_worker = nullptr;
    QThread *m_workerThread = nullptr;
    bool m_busy = false;
};
