// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "knewstuffconfigmodel.h"

#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace
{
struct SafeConfig {
    const char *id;
    const char *title;
    const char *summary;
};

// Keep this allowlist intentionally narrow. KNewStuff configs can declare
// executable package structures and adoption commands; never load arbitrary
// system configs into an installation UI.
constexpr SafeConfig safeConfigs[] = {
    {"wallpaper", "Wallpapers", "Background images for your screen"},
    {"icons", "Icon Themes", "Icons and icon themes"},
    {"xcursor", "Cursor Themes", "Mouse pointer themes"},
    {"colorschemes", "Color Schemes", "Desktop color palettes"},
};

QStringList installedSafeConfigFiles()
{
    QStringList files;
    const QStringList directories = QStandardPaths::locateAll(
        QStandardPaths::GenericDataLocation,
        QStringLiteral("knsrcfiles"),
        QStandardPaths::LocateDirectory);
    for (const QString &directory : directories) {
        for (const SafeConfig &config : safeConfigs) {
            const QString file = directory + QLatin1Char('/')
                + QString::fromLatin1(config.id) + QStringLiteral(".knsrc");
            if (QFileInfo::exists(file))
                files.append(file);
        }
    }
    return files;
}
}

KNewStuffConfigModel::KNewStuffConfigModel(QObject *parent)
    : KNewStuffConfigModel(installedSafeConfigFiles(), parent)
{
}

KNewStuffConfigModel::KNewStuffConfigModel(const QStringList &configFiles, QObject *parent)
    : QAbstractListModel(parent)
{
    QSet<QString> seen;
    for (const QString &path : configFiles) {
        const QFileInfo info(path);
        if (!info.isFile() || info.suffix() != QLatin1String("knsrc"))
            continue;
        const QString id = info.completeBaseName();
        const auto config = std::find_if(std::begin(safeConfigs), std::end(safeConfigs),
                                         [&id](const SafeConfig &candidate) {
                                             return id == QLatin1String(candidate.id);
                                         });
        if (config == std::end(safeConfigs) || seen.contains(id))
            continue;

        seen.insert(id);
        m_configs.append({id,
                          QString::fromLatin1(config->title),
                          QString::fromLatin1(config->summary),
                          info.absoluteFilePath()});
    }
}

int KNewStuffConfigModel::count() const
{
    return m_configs.size();
}

int KNewStuffConfigModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_configs.size();
}

QVariant KNewStuffConfigModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_configs.size())
        return {};

    const Config &config = m_configs.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case TitleRole:
        return config.title;
    case ConfigIdRole:
        return config.id;
    case SummaryRole:
        return config.summary;
    case ConfigFileRole:
        return config.file;
    default:
        return {};
    }
}

QHash<int, QByteArray> KNewStuffConfigModel::roleNames() const
{
    return {{ConfigIdRole, "configId"},
            {TitleRole, "title"},
            {SummaryRole, "summary"},
            {ConfigFileRole, "configFile"}};
}

QVariantMap KNewStuffConfigModel::configAt(int index) const
{
    if (index < 0 || index >= m_configs.size())
        return {};
    const Config &config = m_configs.at(index);
    return {{QStringLiteral("configId"), config.id},
            {QStringLiteral("title"), config.title},
            {QStringLiteral("summary"), config.summary},
            {QStringLiteral("configFile"), config.file}};
}
