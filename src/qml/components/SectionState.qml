// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    SectionState — explicit loading / empty / error presenter.
    All pages must be able to show each state without backend connections.
*/

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

Column {
    id: root

    property string state: "loading" // loading | empty | error
    property string message: ""

    spacing: Kirigami.Units.gridUnit

    visible: state !== "data"

    QQC2.BusyIndicator {
        anchors.horizontalCenter: parent.horizontalCenter
        running: root.state === "loading"
        visible: root.state === "loading"
    }

    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.parent.width * 0.7, 900)
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        font.pixelSize: Bigscreen.Units.defaultFontPixelSize + 4
        color: Kirigami.Theme.disabledTextColor
        text: {
            switch (root.state) {
            case "loading": return "Loading…";
            case "empty": return root.message.length > 0 ? root.message : "Nothing here yet";
            case "error": return root.message.length > 0 ? root.message : "Something went wrong";
            }
            return "";
        }
        visible: root.state !== "loading"
    }
}
