// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QStringList>

class KNewStuffConfigModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        ConfigIdRole = Qt::UserRole + 1,
        TitleRole,
        SummaryRole,
        ConfigFileRole,
    };
    Q_ENUM(Role)

    explicit KNewStuffConfigModel(QObject *parent = nullptr);
    explicit KNewStuffConfigModel(const QStringList &configFiles, QObject *parent = nullptr);

    int count() const;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE QVariantMap configAt(int index) const;

Q_SIGNALS:
    void countChanged();

private:
    struct Config {
        QString id;
        QString title;
        QString summary;
        QString file;
    };

    QList<Config> m_configs;
};
