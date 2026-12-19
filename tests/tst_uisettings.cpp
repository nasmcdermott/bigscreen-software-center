// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/uisettings.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

class UiSettingsTest : public QObject
{
    Q_OBJECT

private slots:
    void persistenceAndClamping();
};

void UiSettingsTest::persistenceAndClamping()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    QCoreApplication::setOrganizationName(QStringLiteral("test"));
    QCoreApplication::setApplicationName(QStringLiteral("softwarecenter"));

    {
        UiSettings settings;
        QCOMPARE(settings.scale(), 1.0);
        settings.setScale(1.25);
        settings.setScale(4.0);
        QCOMPARE(settings.scale(), 1.5);
    }
    {
        UiSettings settings;
        QCOMPARE(settings.scale(), 1.5);
        settings.reset();
        QCOMPARE(settings.scale(), 1.0);
    }
}

QTEST_GUILESS_MAIN(UiSettingsTest)
#include "tst_uisettings.moc"
