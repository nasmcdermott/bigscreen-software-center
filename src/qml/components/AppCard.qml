// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    AppCard — project-owned application card. Wraps the installed
    org.kde.bigscreen visual components behind our own API so a future
    migration to the bigscreen-ui kit touches this file only.

    Focused / selected / pressed / disabled states are all explicit and
    visible at couch distance (large border, scale lift, dimming).
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

FocusScope {
    id: root

    objectName: "appCard"

    property string name: ""
    property string summary: ""
    property string iconText: ""
    property string iconColor: Kirigami.Theme.highlightColor
    property string statusText: ""      // "Installed", "Update available", …
    property string statusColor: Kirigami.Theme.positiveTextColor
    property string sourceOrigin: ""    // visible origin, per Phase 0.1 policy
    property string anchorId: ""       // identityId, set by the page for focus anchoring
    property string identityId: ""     // icon provider key (M2 task 5)
    property int columnCount: 3
    property int gridIndex: 0
    property bool compact: false
    // Home rails: divide the viewport width so multiple cards fit (fixed
    // density, NOT a user setting). Ignored when availableWidth is 0.
    property real availableWidth: 0
    property int cardsPerRow: 4

    signal activated()
    signal moveFocus(int dx, int dy)

    width: card.implicitWidth
    height: card.implicitHeight

    Rectangle {
        id: card

        readonly property bool focused: root.activeFocus

        anchors.fill: parent
        implicitWidth: root.compact
                       ? (root.availableWidth > 0
                          ? (root.availableWidth
                             - Kirigami.Units.gridUnit * 0.6 * (root.cardsPerRow - 1))
                             / root.cardsPerRow
                          : Kirigami.Units.gridUnit * 14)
                       : Kirigami.Units.gridUnit * 22
        implicitHeight: root.compact ? Kirigami.Units.gridUnit * 8 : Kirigami.Units.gridUnit * 11
        radius: Kirigami.Units.cornerRadius * 2
        color: focused ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06)
        border.width: focused ? 4 : 0
        border.color: Kirigami.Theme.highlightColor
        scale: focused ? 1.03 : 1.0

        Behavior on scale {
            NumberAnimation { duration: 80 }
        }

        Row {
            anchors {
                fill: parent
                margins: Kirigami.Units.gridUnit * 0.8
            }
            spacing: Kirigami.Units.gridUnit * 0.8

            Rectangle {
                width: Kirigami.Units.gridUnit * 4
                height: width
                radius: Kirigami.Units.cornerRadius * 2
                color: root.iconColor
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    anchors.centerIn: parent
                    text: root.iconText
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize + 6
                    font.weight: Font.Bold
                    color: Kirigami.Theme.textColor
                    visible: iconImage.status !== Image.Ready
                }

                // M2 task 5: real identity icon (local AppStream/theme
                // state); the letter tile stays visible as fallback
                Image {
                    id: iconImage
                    objectName: "appCard.icon"
                    anchors.fill: parent
                    anchors.margins: parent.width * 0.08
                    source: root.identityId && root.identityId.length > 0
                            ? "image://catalog/" + root.identityId
                              + "?v=" + (typeof catalogStore !== "undefined" ? catalogStore.revision : 0)
                            : ""
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    asynchronous: true
                }
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - Kirigami.Units.gridUnit * 4 - Kirigami.Units.gridUnit * 1.6
                spacing: Kirigami.Units.smallSpacing

                Text {
                    width: parent.width
                    text: root.name
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                    font.weight: Font.DemiBold
                    color: Kirigami.Theme.textColor
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: root.summary
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 4
                    color: Qt.rgba(1, 1, 1, 0.65)
                    elide: Text.ElideRight
                    maximumLineCount: 2
                    wrapMode: Text.Wrap
                }
                Row {
                    spacing: Kirigami.Units.smallSpacing

                    Text {
                        visible: root.sourceOrigin.length > 0
                        text: root.sourceOrigin
                        font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 6
                        color: Qt.rgba(1, 1, 1, 0.5)
                    }
                    Rectangle {
                        visible: root.statusText.length > 0
                        radius: height / 2
                        color: root.statusColor
                        implicitWidth: statusLabel.implicitWidth + Kirigami.Units.gridUnit * 0.8
                        implicitHeight: statusLabel.implicitHeight + Kirigami.Units.smallSpacing
                        Text {
                            id: statusLabel
                            anchors.centerIn: parent
                            text: root.statusText
                            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 6
                            color: Kirigami.Theme.highlightedTextColor
                        }
                    }
                }
            }
        }
    }

    Keys.onPressed: (event) => {
        switch (event.key) {
        case Qt.Key_Left:
            root.moveFocus(-1, 0);
            event.accepted = true;
            break;
        case Qt.Key_Right:
            root.moveFocus(1, 0);
            event.accepted = true;
            break;
        case Qt.Key_Up:
            root.moveFocus(0, -1);
            event.accepted = true;
            break;
        case Qt.Key_Down:
            root.moveFocus(0, 1);
            event.accepted = true;
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            root.activated();
            event.accepted = true;
            break;
        }
    }

    TapHandler {
        onTapped: root.activated()
    }
}
