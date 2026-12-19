// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    SectionHeader — page title row shared by all sections.
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

Item {
    id: root

    property string title: ""
    property string subtitle: ""

    // Items inside a Column get no implicit width — without this the
    // header collapses to 0 width and paints nothing (M2 task 6 bug).
    width: parent ? parent.width : 0
    height: Kirigami.Units.gridUnit * 4

    Text {
        anchors.left: parent.left
        anchors.baseline: parent.verticalCenter
        text: root.title
        font.pixelSize: Bigscreen.Units.headingFontPixelSize + 8
        font.weight: Font.DemiBold
        color: Kirigami.Theme.textColor
    }
    Text {
        anchors.right: parent.right
        anchors.baseline: parent.verticalCenter
        visible: root.subtitle.length > 0
        text: root.subtitle
        font.pixelSize: Bigscreen.Units.defaultFontPixelSize
        color: Qt.rgba(1, 1, 1, 0.5)
    }
}
