// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import "../components"

PageBase {
    id: page
    objectName: "settingsPage"

    function focusInitial() {
        (scaleDown.available ? scaleDown : scaleUp).forceActiveFocus();
    }

    function navigate(button, dx, dy) {
        if (button === scaleDown) {
            if (dx < 0) page.railLeft();
            else if (dx > 0) scaleUp.forceActiveFocus();
            else if (dy > 0) resetButton.forceActiveFocus();
        } else if (button === scaleUp) {
            if (dx < 0) scaleDown.forceActiveFocus();
            else if (dy > 0) resetButton.forceActiveFocus();
            else if (dy < 0) page.railLeft();
        } else if (button === resetButton) {
            if (dx < 0) page.railLeft();
            else if (dy < 0) scaleUp.forceActiveFocus();
        }
    }

    Column {
        anchors {
            fill: parent
            margins: Kirigami.Units.gridUnit * 2
        }
        spacing: Kirigami.Units.gridUnit

        SectionHeader {
            title: "Settings"
            subtitle: "Adjust the software center for your screen and remote"
        }

        Text {
            text: "Interface scale"
            font.pixelSize: Bigscreen.Units.headingFontPixelSize
            color: Kirigami.Theme.textColor
        }
        Row {
            spacing: Kirigami.Units.gridUnit
            SettingsAction {
                id: scaleDown
                objectName: "settings.scaleDown"
                label: "−"
                description: "Smaller interface"
                available: uiSettings.scale > 0.8
                value: ""
                onActivated: uiSettings.scale = Math.max(0.8, Math.round((uiSettings.scale - 0.1) * 10) / 10)
                onMove: (dx, dy) => page.navigate(scaleDown, dx, dy)
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: Math.round(uiSettings.scale * 100) + "%"
                font.pixelSize: Bigscreen.Units.headingFontPixelSize
                color: Kirigami.Theme.textColor
            }
            SettingsAction {
                id: scaleUp
                objectName: "settings.scaleUp"
                label: "+"
                description: "Larger interface"
                available: uiSettings.scale < 1.5
                value: ""
                onActivated: uiSettings.scale = Math.min(1.5, Math.round((uiSettings.scale + 0.1) * 10) / 10)
                onMove: (dx, dy) => page.navigate(scaleUp, dx, dy)
            }
        }

        SettingsAction {
            id: resetButton
            objectName: "settings.reset"
            label: "Reset"
            description: "Restore default settings"
            value: ""
            onActivated: uiSettings.reset()
            onMove: (dx, dy) => page.navigate(resetButton, dx, dy)
        }
    }

    component SettingsAction: FocusScope {
        id: action
        property string label: ""
        property string description: ""
        property var value: ""
        property bool available: true
        signal activated()
        signal move(int dx, int dy)
        implicitWidth: Kirigami.Units.gridUnit * 7
        implicitHeight: Kirigami.Units.gridUnit * 5
        width: implicitWidth
        height: implicitHeight
        opacity: available ? 1 : 0.45

        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Up || event.key === Qt.Key_Down
                    || event.key === Qt.Key_Left || event.key === Qt.Key_Right) {
                const dx = event.key === Qt.Key_Left ? -1 : (event.key === Qt.Key_Right ? 1 : 0);
                const dy = event.key === Qt.Key_Up ? -1 : (event.key === Qt.Key_Down ? 1 : 0);
                action.move(dx, dy);
                event.accepted = true;
            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && action.available) {
                action.activated();
                event.accepted = true;
            }
        }
        TapHandler { onTapped: if (action.available) action.activated() }

        Rectangle {
            anchors.fill: parent
            radius: Kirigami.Units.cornerRadius * 2
            color: action.activeFocus ? Qt.rgba(1, 1, 1, 0.18) : Qt.rgba(1, 1, 1, 0.06)
            border.width: action.activeFocus ? 4 : 0
            border.color: Kirigami.Theme.highlightColor
            Column {
                anchors.centerIn: parent
                spacing: Kirigami.Units.smallSpacing
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: action.label
                    font.pixelSize: Bigscreen.Units.headingFontPixelSize + 4
                    font.weight: Font.DemiBold
                    color: Kirigami.Theme.textColor
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: action.description
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 4
                    color: Kirigami.Theme.textColor
                }
            }
        }
    }
}
