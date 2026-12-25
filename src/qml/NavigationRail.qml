// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    NavigationRail — left navigation across the software-center sections.

    Focus behavior (intentional):
      Up/Down   move between rail items (clamped, no wrap: the graph stays
                predictable and testable)
      Right     move focus to the current section page (initial focus item)
      Return    activate the section and move into its page
      Left      ignored (rail is the leftmost element)
      Back      handled by AppShell (focus on rail => quit request)
*/


import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

FocusScope {
    id: root
    objectName: "rail"

    width: Kirigami.Units.gridUnit * 13.75

    property var model: []
    property int currentIndex: 0
    readonly property real itemHeight: Kirigami.Units.gridUnit * 4
    readonly property real itemSpacing: Kirigami.Units.smallSpacing * 2
    readonly property real verticalPadding: Kirigami.Units.gridUnit * 1.5

    function ensureVisible(index) {
        const itemTop = verticalPadding + index * (itemHeight + itemSpacing);
        const itemBottom = itemTop + itemHeight;
        if (itemTop < railViewport.contentY) {
            railViewport.contentY = itemTop;
        } else if (itemBottom > railViewport.contentY + railViewport.height) {
            railViewport.contentY = itemBottom - railViewport.height;
        }
    }

    signal sectionActivated(int index)
    signal requestPageFocus()
    signal quitRequested()

    function focusCurrent() {
        const item = columnRepeater.itemAt(currentIndex);
        if (item) {
            ensureVisible(currentIndex);
            item.forceActiveFocus();
        }
    }

    function isRailItem(item) {
        return item && item.objectName.indexOf("railDelegate") === 0;
    }
    function isAncestorOf(item) {
        let cur = item;
        while (cur) {
            if (cur === root) {
                return true;
            }
            cur = cur.parent;
        }
        return false;
    }

    Rectangle {
        id: background
        anchors.fill: parent
        color: Qt.rgba(0, 0, 0, 0.35)
        Rectangle {
            anchors.right: parent.right
            width: 1
            height: parent.height
            color: Qt.rgba(1, 1, 1, 0.12)
        }
    }

    Flickable {
        id: railViewport
        anchors.fill: parent
        objectName: "rail.viewport"
        clip: true
        interactive: false
        boundsBehavior: Flickable.StopAtBounds
        contentWidth: width
        contentHeight: root.verticalPadding * 2
                       + root.model.length * root.itemHeight
                       + Math.max(0, root.model.length - 1) * root.itemSpacing

        Column {
            id: columnRepeaterHost

            property int pressed: -1

            anchors {
                top: parent.top
                left: parent.left
                right: parent.right
                topMargin: root.verticalPadding
            }
            spacing: root.itemSpacing

            Repeater {
            id: columnRepeater

            model: root.model

            delegate: FocusScope {
                id: railDelegate

                required property int index
                required property var modelData

                objectName: "railDelegate." + index
                width: root.width
                height: root.itemHeight

                onActiveFocusChanged: {
                    if (activeFocus)
                        root.ensureVisible(index);
                }

                Keys.onDownPressed: (event) => {
                    if (index + 1 < root.model.length) {
                        root.ensureVisible(index + 1);
                        columnRepeater.itemAt(index + 1).forceActiveFocus();
                    }
                    event.accepted = true;
                }
                Keys.onUpPressed: (event) => {
                    if (index - 1 >= 0) {
                        root.ensureVisible(index - 1);
                        columnRepeater.itemAt(index - 1).forceActiveFocus();
                    }
                    event.accepted = true;
                }
                Keys.onReturnPressed: (event) => {
                    root.currentIndex = index;
                    root.sectionActivated(index);
                    event.accepted = true;
                }
                Keys.onRightPressed: (event) => {
                    root.currentIndex = index;
                    root.requestPageFocus();
                    event.accepted = true;
                }

                Rectangle {
                    id: itemBg

                    readonly property bool isFocused: railDelegate.activeFocus

                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    radius: Kirigami.Units.cornerRadius * 2
                    // Large focus indicator, clearly visible from couch distance
                    color: isFocused ? Qt.rgba(1, 1, 1, 0.22) : Qt.rgba(1, 1, 1, 0.0)
                    border.width: isFocused ? 3 : 0
                    border.color: Kirigami.Theme.highlightColor

                    Rectangle {
                        visible: root.currentIndex === railDelegate.index
                                 && !itemBg.isFocused
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.margins: Kirigami.Units.smallSpacing
                        width: 4
                        radius: 2
                        color: Kirigami.Theme.highlightColor
                    }

                    Text {
                        anchors {
                            left: parent.left
                            right: parent.right
                            verticalCenter: parent.verticalCenter
                            leftMargin: Kirigami.Units.gridUnit
                            rightMargin: Kirigami.Units.gridUnit
                        }
                        text: railDelegate.modelData.title
                        font.pixelSize: Bigscreen.Units.headingFontPixelSize
                        color: itemBg.isFocused ? Kirigami.Theme.textColor : Kirigami.Theme.disabledTextColor
                        elide: Text.ElideRight
                    }
                }

                TapHandler {
                    onTapped: {
                        root.ensureVisible(railDelegate.index);
                        root.currentIndex = railDelegate.index;
                        root.sectionActivated(railDelegate.index);
                    }
                }
            }
        }
    }
}
}
