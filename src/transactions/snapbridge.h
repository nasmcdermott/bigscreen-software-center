/*
 * SnapBridge — snapd-qt install/refresh/remove, mirroring how Plasma
 * Discover's SnapBackend applies snap changes (a QSnapdClient transaction,
 * never PackageKit). One operation at a time.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>
#include <QVariantList>

/*
 * Injectable operation boundary: production uses the default constructor
 * and QSnapdClient; tests provide callbacks that record requested
 * operations and complete them deterministically without a snapd daemon.
 */
class SnapBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    enum Op {
        Install,
        Refresh,
        Remove,
    };
    Q_ENUM(Op)

    struct TestOperations {
        std::function<void(const QString &)> install;
        std::function<void(const QString &)> refresh;
        std::function<void(const QString &)> remove;
    };

    explicit SnapBridge(QObject *parent = nullptr);
    explicit SnapBridge(TestOperations operations, QObject *parent = nullptr);
    ~SnapBridge() override;

    bool busy() const;

    Q_INVOKABLE void listUpdates();
    Q_INVOKABLE void installSnap(const QString &name);
    Q_INVOKABLE void refreshSnap(const QString &name);
    Q_INVOKABLE void removeSnap(const QString &name);

Q_SIGNALS:
    void busyChanged(bool busy);
    // name is the snap name (the D1 anchor for snap artifacts)
    void opFinished(SnapBridge::Op op, const QString &name, bool success,
        const QString &message);
    void errorOccurred(const QString &message);
    void updatesResolved(const QVariantList &updates);

private:
    class Worker;
    void ensureWorker();
    void setBusy(bool busy);
    void runOp(const QString &name, Op op);

    class Worker *m_worker = nullptr;
    QThread *m_workerThread = nullptr;
    bool m_busy = false;
    TestOperations m_testOperations;
    bool m_usingTestOperations = false;
};
