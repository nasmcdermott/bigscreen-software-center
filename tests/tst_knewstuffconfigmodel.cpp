// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>

#include "../src/knewstuff/knewstuffconfigmodel.h"

#include <QTemporaryDir>
#include <QFile>
#include <QTextStream>

class KNewStuffConfigModelTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void exposesOnlyAllowlistedConfigs();
    void loadsInstalledSafeConfigs();
};

void KNewStuffConfigModelTest::exposesOnlyAllowlistedConfigs()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    const QStringList names = {
        QStringLiteral("wallpaper.knsrc"),
        QStringLiteral("plasmoids.knsrc"),
        QStringLiteral("wallpaperplugin.knsrc"),
        QStringLiteral("icons.knsrc"),
        QStringLiteral("xcursor.knsrc"),
        QStringLiteral("colorschemes.knsrc"),
        QStringLiteral("icons.knsrc"),
    };
    QStringList paths;
    for (const QString &name : names) {
        const QString path = directory.filePath(name);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[KNewStuff]\nName=ignored\n");
        paths.append(path);
    }
    paths.append(directory.filePath(QStringLiteral("missing.knsrc")));

    KNewStuffConfigModel model(paths);
    QCOMPARE(model.count(), 4);
    QCOMPARE(model.rowCount(), 4);

    QSet<QString> ids;
    for (int row = 0; row < model.rowCount(); ++row) {
        const QModelIndex index = model.index(row, 0);
        ids.insert(model.data(index, KNewStuffConfigModel::ConfigIdRole).toString());
        QVERIFY(QFileInfo::exists(model.data(index, KNewStuffConfigModel::ConfigFileRole).toString()));
        QVERIFY(!model.data(index, KNewStuffConfigModel::TitleRole).toString().isEmpty());
    }
    QCOMPARE(ids, QSet<QString>({QStringLiteral("wallpaper"), QStringLiteral("icons"),
                                 QStringLiteral("xcursor"), QStringLiteral("colorschemes")}));
    QVERIFY(model.configAt(-1).isEmpty());
    QVERIFY(model.configAt(4).isEmpty());
}

void KNewStuffConfigModelTest::loadsInstalledSafeConfigs()
{
    KNewStuffConfigModel model;
    for (int i = 0; i < model.count(); ++i) {
        const QString id = model.data(model.index(i, 0), KNewStuffConfigModel::ConfigIdRole).toString();
        QVERIFY(id == QStringLiteral("wallpaper") || id == QStringLiteral("icons")
                || id == QStringLiteral("xcursor") || id == QStringLiteral("colorschemes"));
    }
}

QTEST_MAIN(KNewStuffConfigModelTest)
#include "tst_knewstuffconfigmodel.moc"
