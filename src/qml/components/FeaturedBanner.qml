// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    FeaturedBanner — Discover-style top recommendation banner for Home.
    Shows one pick at a time (large icon, name, summary, description
    snippet); Left/Right cycles the picks, Return opens the detail page.
    The picks themselves are computed by the page from real catalog rows.

    Focus contract:
      Left at pick 0 -> moveFocus(-1, 0) (page routes to the rail)
      Left elsewhere -> previous featured pick; Right -> next pick
      Up              -> moveFocus(0, -1) (page routes to the rail)
      Down            -> moveFocus(0, 1)  (page routes to the first card row)
      Return          -> activate
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

FocusScope {
    id: root

    objectName: "featuredBanner"

    // array of identity-field maps (CatalogModel.identityFields shape)
    property var picks: []
    property int current: 0
    readonly property var pick: picks.length > 0 ? picks[Math.min(current, picks.length - 1)] : null

    signal activated(var data)
    signal moveFocus(int dx, int dy)

    visible: picks.length > 0
    width: parent ? parent.width : 0
    height: visible ? banner.height : 0

    function focusCurrent() {
        if (visible) {
            root.forceActiveFocus();
        }
    }

    onPicksChanged: current = 0

    Keys.onPressed: (event) => {
        switch (event.key) {
        case Qt.Key_Left:
            if (root.current > 0) {
                root.current = root.current - 1; // previous featured pick
            } else {
                root.moveFocus(-1, 0); // banner's left edge -> rail
            }
            event.accepted = true;
            break;
        case Qt.Key_Right:
            if (root.picks.length > 0) {
                root.current = (root.current + 1) % root.picks.length;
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
            if (root.pick) {
                root.activated(root.pick);
            }
            event.accepted = true;
            break;
        }
    }

    TapHandler {
        onTapped: if (root.pick) root.activated(root.pick)
    }

    Rectangle {
        id: banner

        readonly property bool focused: root.activeFocus

        width: root.width
        height: Kirigami.Units.gridUnit * 11
        radius: Kirigami.Units.cornerRadius * 3
        color: focused ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06)
        border.width: focused ? 4 : 0
        border.color: Kirigami.Theme.highlightColor
        scale: focused ? 1.01 : 1.0

        Behavior on scale {
            NumberAnimation { duration: 80 }
        }

        Row {
            anchors {
                fill: parent
                margins: Kirigami.Units.gridUnit * 1.2
            }
            spacing: Kirigami.Units.gridUnit * 1.4

            // large icon; letter tile fallback like AppCard
            Rectangle {
                width: Kirigami.Units.gridUnit * 8
                height: width
                radius: Kirigami.Units.cornerRadius * 3
                color: root.pick ? root.pick.iconColor : Kirigami.Theme.highlightColor
                anchors.verticalCenter: parent.verticalCenter

                Text {
                    anchors.centerIn: parent
                    text: root.pick ? root.pick.iconText : ""
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize + 14
                    font.weight: Font.Bold
                    color: Kirigami.Theme.textColor
                    visible: bannerIcon.status !== Image.Ready
                }

                Image {
                    id: bannerIcon
                    objectName: "featuredBanner.icon"
                    anchors.fill: parent
                    anchors.margins: parent.width * 0.08
                    source: root.pick && root.pick.identityId
                            ? "image://catalog/" + root.pick.identityId
                              + "?v=" + (typeof catalogStore !== "undefined" ? catalogStore.revision : 0)
                            : ""
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    asynchronous: true
                }
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - Kirigami.Units.gridUnit * 8 - Kirigami.Units.gridUnit * 2.8
                spacing: Kirigami.Units.smallSpacing

                Row {
                    spacing: Kirigami.Units.smallSpacing

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        radius: height / 2
                        color: Kirigami.Theme.highlightColor
                        implicitWidth: featuredLabel.implicitWidth + Kirigami.Units.gridUnit * 0.8
                        implicitHeight: featuredLabel.implicitHeight + Kirigami.Units.smallSpacing

                        Text {
                            id: featuredLabel
                            anchors.centerIn: parent
                            text: "Featured"
                            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 6
                            font.weight: Font.DemiBold
                            color: Kirigami.Theme.highlightedTextColor
                        }
                    }

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        // pick position, e.g. "1 / 4"
                        text: root.picks.length > 1
                              ? (root.current + 1) + " / " + root.picks.length
                              : ""
                        font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 6
                        color: Qt.rgba(1, 1, 1, 0.5)
                    }
                }

                Text {
                    width: parent.width
                    text: root.pick ? root.pick.name : ""
                    font.pixelSize: Bigscreen.Units.headingFontPixelSize + 6
                    font.weight: Font.Bold
                    color: Kirigami.Theme.textColor
                    elide: Text.ElideRight
                }

                Text {
                    width: parent.width
                    text: root.pick ? root.pick.summary : ""
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize + 2
                    color: Kirigami.Theme.textColor
                    elide: Text.ElideRight
                }

                Text {
                    width: parent.width
                    text: root.pick && root.pick.description ? root.pick.description : ""
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
                    color: Qt.rgba(1, 1, 1, 0.65)
                    elide: Text.ElideRight
                    maximumLineCount: 2
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
