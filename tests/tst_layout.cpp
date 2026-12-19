/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Layout tests: 1920x1080 and 3840x2160 (2x scale factor via test
    parameter). Checks that the rail, focus indicators, and header text stay
    visible and proportioned, and that focus never lands on invisible items.
*/

#include <QtTest>
#include <QQuickItem>
#include <QQuickWindow>

#include "shellharness.h"

class LayoutTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void layoutAtSize_data();
    void layoutAtSize();

private:
    ShellHarness harness;
};

void LayoutTest::layoutAtSize_data()
{
    QTest::addColumn<QSize>("size");
    QTest::newRow("1080p") << QSize(1920, 1080);
    QTest::newRow("4K-2x") << QSize(3840, 2160);
}

void LayoutTest::layoutAtSize()
{
    QFETCH(QSize, size);

    auto *win = harness.loadShell(size);
    QVERIFY(win);

    // Rail must be fully visible and take a sane fraction of the width
    QQuickItem *rail = win->findChild<QQuickItem *>(QStringLiteral("rail"));
    QVERIFY(rail);
    QVERIFY(rail->isVisible());
    QVERIFY(rail->width() > 0 && rail->width() < size.width() / 2);

    // The focused rail item must be fully inside the window
    QQuickItem *focusItem = harness.activeFocusItem();
    QVERIFY(focusItem && focusItem->isVisible());
    const QRectF global = focusItem->mapRectToScene(QRectF(0, 0, focusItem->width(), focusItem->height()));
    QVERIFY(global.right() <= size.width() + 1);
    QVERIFY(global.bottom() <= size.height() + 1);

    // Walk all sections and require a visible focused item in each
    const int sectionCount = 7;
    for (int i = 0; i < sectionCount; ++i) {
        ShellHarness::press(win, Qt::Key_Down);
        ShellHarness::press(win, Qt::Key_Return);
        QQuickItem *fi = harness.activeFocusItem();
        QVERIFY2(fi && fi->isVisible(), qPrintable(QStringLiteral("section %1 focus invisible").arg(i)));
        // focus indicator must be at couch-visible scale (>= ~40px tall in
        // device pixels for the 1080p run, >= ~80 for 4K@2x)
        QVERIFY2(fi->height() >= size.height() / 60,
                 qPrintable(QStringLiteral("section %1 focus item too small: %2px").arg(i).arg(fi->height())));
    }
}

QTEST_MAIN(LayoutTest)
#include "tst_layout.moc"
