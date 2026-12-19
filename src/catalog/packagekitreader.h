/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "packagereader.h"

#include <QObject>
#include <QPointer>
#include <QVector>

namespace PackageKit
{
class Transaction;
}

namespace Catalog
{

/*
    Asynchronous, read-only installed and available native-package
    enumeration through PackageKit. Transactions stay on the reader's owning
    thread; only the resulting value objects are passed to the catalog worker.
*/
class PackageKitReader : public QObject
{
    Q_OBJECT
public:
    explicit PackageKitReader(QObject *parent = nullptr);

    void readPackages();

    // Parse the standard PackageKit package ID form:
    // name;version;architecture;data. Exposed for deterministic unit tests.
    static bool parsePackageId(const QString &packageId, InstalledPackage *package);

Q_SIGNALS:
    void packagesReady(bool ok, const QVector<Catalog::InstalledPackage> &installedPackages,
                       const QVector<Catalog::InstalledPackage> &availablePackages,
                       const QString &candidateError);

private:
    void startPackageQuery(bool candidates);

    QPointer<PackageKit::Transaction> m_transaction;
    QVector<InstalledPackage> m_installedPackages;
    QVector<InstalledPackage> m_availablePackages;
    QString m_queryError;
};

} // namespace Catalog
