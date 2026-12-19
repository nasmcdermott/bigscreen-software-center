// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    ListRow — single-column list row used by Updates / Installed / Sources.
    Wraps Bigscreen.ButtonDelegate behind our own API.

    Directional keys are handled here and emitted as moveFocus(dx, dy) so the
    page decides where focus goes (no implicit traversal, no Tab reliance).
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

FocusScope {
    id: root

    objectName: "listRow"

    property string title: ""
    property string description: ""
    property string badgeText: ""
    property string badgeColor: Kirigami.Theme.positiveTextColor
    property string originText: ""
    property string anchorId: "" // identityId, set by the page for focus anchoring
    // leading application icon (Installed/Updates): rendered from the local
    // catalog icon provider when the page supplies an identityId; an initials
    // tile is shown until the provider yields an icon
    property string iconIdentityId: ""
    readonly property bool hasIcon: iconIdentityId.length > 0
    // Updates page: Right toggles the checkbox instead of moveFocus(1, 0)
    property bool selectable: false
    property bool checked: true

    signal activated()
    signal moveFocus(int dx, int dy)
    signal selectionToggled()

    width: parent ? parent.width : 0
    height: delegate.implicitHeight + Kirigami.Units.smallSpacing * 2

    // Keys live on the root FocusScope: it is the element that receives
    // active focus (the wrapped delegate is not independently focusable).
    Keys.onPressed: (event) => {
        switch (event.key) {
        case Qt.Key_Left:
            root.moveFocus(-1, 0);
            event.accepted = true;
            break;
        case Qt.Key_Right:
            if (root.selectable) {
                root.selectionToggled();
            } else {
                root.moveFocus(1, 0);
            }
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

    Bigscreen.ButtonDelegate {
        id: delegate

        // Bigscreen delegates draw no focus indication of their own unless
        // highlighted is bound; keyboard focus lives on the wrapping
        // FocusScope, so bind it explicitly (mirrors AppCard's ring).
        highlighted: root.activeFocus

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            margins: Kirigami.Units.smallSpacing
        }
        leftPadding: root.hasIcon ? iconTile.width + Kirigami.Units.gridUnit * 0.4 : 0
        text: root.title
        description: {
            let d = root.description;
            if (root.originText.length > 0) {
                d += "  ·  " + root.originText;
            }
            return d;
        }
        trailing: Row {
            spacing: Kirigami.Units.smallSpacing

            // selection checkbox (Discover parity): leading-edge visual,
            // toggled with Right on the row
            Rectangle {
                visible: root.selectable
                width: Kirigami.Units.gridUnit * 0.9
                height: width
                radius: 4
                color: root.checked ? Kirigami.Theme.highlightColor : "transparent"
                border.width: 2
                border.color: root.checked ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

                Text {
                    anchors.centerIn: parent
                    visible: root.checked
                    text: "✓"
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 4
                    color: Kirigami.Theme.highlightedTextColor
                }
            }

            Rectangle {
                visible: root.badgeText.length > 0
                anchors.verticalCenter: parent.verticalCenter
                radius: height / 2
                color: root.badgeColor
                implicitWidth: badgeLabel.implicitWidth + Kirigami.Units.gridUnit * 0.8
                implicitHeight: badgeLabel.implicitHeight + Kirigami.Units.smallSpacing
                Text {
                    id: badgeLabel
                    anchors.centerIn: parent
                    text: root.badgeText
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 6
                    color: Kirigami.Theme.highlightedTextColor
                }
            }
        }

        onClicked: root.activated()
    }

    // Leading icon tile, overlaid on the delegate's left edge and painted
    // above it (declared after the delegate). Initials fallback is replaced
    // by the identity's real icon from the catalog provider once loaded.
    Item {
        id: iconTile
        z: 2
        visible: root.hasIcon
        width: root.hasIcon ? Kirigami.Units.gridUnit * 2.4 : 0
        height: width
        x: Kirigami.Units.smallSpacing * 2
        anchors.verticalCenter: parent.verticalCenter

        Rectangle {
            anchors.fill: parent
            radius: 8
            color: Kirigami.Theme.alternateBackgroundColor
        }

        Text {
            anchors.centerIn: parent
            text: root.title.length > 0 ? root.title.substring(0, 2).toUpperCase() : "?"
            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
            font.weight: Font.Bold
            color: Kirigami.Theme.textColor
            visible: iconImage.status !== Image.Ready
        }

        Image {
            id: iconImage
            anchors.fill: parent
            anchors.margins: parent.width * 0.08
            source: root.hasIcon ? "image://catalog/" + root.iconIdentityId
                                 + "?v=" + (typeof catalogStore !== "undefined" ? catalogStore.revision : 0) : ""
            fillMode: Image.PreserveAspectFit
            smooth: true
            asynchronous: true
        }
    }

    // Focus ring drawn by us (couch-visible, same language as AppCard):
    // the stock delegate background alone does not react to keyboard focus.
    Rectangle {
        anchors.fill: delegate
        radius: Kirigami.Units.cornerRadius * 2
        color: root.activeFocus ? Qt.alpha(Kirigami.Theme.highlightColor, 0.12) : "transparent"
        border.width: root.activeFocus ? 4 : 0
        border.color: Kirigami.Theme.highlightColor
        z: 3
    }
}
