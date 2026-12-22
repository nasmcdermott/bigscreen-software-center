/*
 * FwupdBridge — libfwupd firmware update discovery + install, mirroring
 * how Plasma Discover's FwupdBackend applies firmware updates. Firmware
 * rows surface as a distinct Updates-page section — never as fake app
 * identities.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QObject>
#include <QVariantList>

/*
 * Injectable operation boundary: production uses the default constructor
 * and libfwupd; tests provide callbacks that complete deterministically
 * without a fwupd daemon.
 */
class FwupdBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    struct TestOperations {
        std::function<void(const QString &)> install; // device id
    };

    explicit FwupdBridge(QObject *parent = nullptr);
    explicit FwupdBridge(TestOperations operations, QObject *parent = nullptr);
    ~FwupdBridge() override;

    bool busy() const;

    // Resolve update devices through fwupd's get-updates. Each map carries:
    // deviceId, deviceName, summary, currentVersion, updateVersion, sizeBytes.
    Q_INVOKABLE void listUpdates();
    Q_INVOKABLE void installUpdate(const QString &deviceId);

Q_SIGNALS:
    void busyChanged(bool busy);
    void opFinished(const QString &deviceId, bool success, const QString &message);
    void errorOccurred(const QString &message);
    void updatesResolved(const QVariantList &updates);

private:
    class Worker;
    void ensureWorker();
    void setBusy(bool busy);

    class Worker *m_worker = nullptr;
    QThread *m_workerThread = nullptr;
    bool m_busy = false;
    TestOperations m_testOperations;
    bool m_usingTestOperations = false;
};
