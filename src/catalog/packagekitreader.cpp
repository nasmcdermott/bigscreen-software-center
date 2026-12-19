/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    QT_NO_SIGNALS_SLOTS_KEYWORDS must be defined before any Qt include:
    GLib headers can declare fields named "signals".
*/

#ifndef QT_NO_SIGNALS_SLOTS_KEYWORDS
#define QT_NO_SIGNALS_SLOTS_KEYWORDS
#endif

#include "packagekitreader.h"

#include <PackageKit/Daemon>
#include <PackageKit/Transaction>

namespace Catalog
{

PackageKitReader::PackageKitReader(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<QVector<Catalog::InstalledPackage>>();
}

bool PackageKitReader::parsePackageId(const QString &packageId, InstalledPackage *package)
{
    if (!package)
        return false;

    const QStringList fields = packageId.split(QLatin1Char(';'));
    if (fields.size() != 4 || fields.at(0).isEmpty())
        return false;

    package->packageId = packageId;
    package->name = fields.at(0);
    package->version = fields.at(1);
    package->arch = fields.at(2);
    package->packageData = fields.at(3);
    return true;
}

void PackageKitReader::readPackages()
{
    if (m_transaction)
        return;

    m_installedPackages.clear();
    m_availablePackages.clear();
    m_queryError.clear();

    if (!PackageKit::Daemon::isRunning()) {
        Q_EMIT packagesReady(false, {}, {}, QStringLiteral("PackageKitQt does not report the daemon as running"));
        return;
    }

    const PackageKit::Transaction::Roles roles = PackageKit::Daemon::roles();
    const qulonglong getPackagesMask = qulonglong{1} << PackageKit::Transaction::RoleGetPackages;
    if (!(roles & getPackagesMask)) {
        Q_EMIT packagesReady(false, {}, {}, QStringLiteral("PackageKit backend does not support installed-package enumeration"));
        return;
    }

    startPackageQuery(false);
}

void PackageKitReader::startPackageQuery(bool candidates)
{
    m_queryError.clear();
    const PackageKit::Transaction::Filters filters = candidates
        ? PackageKit::Transaction::FilterNotInstalled
        : PackageKit::Transaction::FilterInstalled;
    auto *transaction = PackageKit::Daemon::getPackages(filters);
    if (!transaction) {
        const QString error = candidates
            ? QStringLiteral("Could not start PackageKit available-package query")
            : QStringLiteral("Could not start PackageKit installed-package query");
        m_transaction.clear();
        Q_EMIT packagesReady(candidates, m_installedPackages, {}, error);
        return;
    }
    m_transaction = transaction;

    connect(transaction, &PackageKit::Transaction::package, this,
            [this, candidates](PackageKit::Transaction::Info, const QString &packageId, const QString &) {
                InstalledPackage package;
                if (parsePackageId(packageId, &package)) {
                    (candidates ? m_availablePackages : m_installedPackages).append(std::move(package));
                } else if (m_queryError.isEmpty()) {
                    m_queryError = QStringLiteral("PackageKit returned a malformed package ID");
                }
            });
    connect(transaction, &PackageKit::Transaction::errorCode, this,
            [this](PackageKit::Transaction::Error, const QString &details) {
                if (m_queryError.isEmpty())
                    m_queryError = details;
            });
    connect(transaction, &PackageKit::Transaction::finished, this,
            [this, candidates](PackageKit::Transaction::Exit status, uint) {
                const bool ok = status == PackageKit::Transaction::ExitSuccess && m_queryError.isEmpty();
                QString error = ok ? QString() : (m_queryError.isEmpty()
                    ? QStringLiteral("PackageKit package enumeration failed") : m_queryError);
                m_transaction.clear();

                if (!candidates) {
                    if (!ok) {
                        Q_EMIT packagesReady(false, {}, {}, error);
                        return;
                    }
                    if (!(PackageKit::Daemon::filters()
                          & PackageKit::Transaction::FilterNotInstalled)) {
                        Q_EMIT packagesReady(true, m_installedPackages, {},
                            QStringLiteral("PackageKit backend does not support the NotInstalled filter"));
                        return;
                    }
                    startPackageQuery(true);
                    return;
                }

                if (!ok)
                    m_availablePackages.clear();
                Q_EMIT packagesReady(true, m_installedPackages, m_availablePackages, error);
            });
}

} // namespace Catalog
