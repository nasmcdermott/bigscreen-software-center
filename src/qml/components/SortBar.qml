// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    SortBar — gamepad sort control for the section list pages (M3).

    Four mode chips (A-Z, Version, Date, Size) plus a direction toggle,
    operable exclusively with arrows + Return (user rule). The chips drive
    CatalogFilterModel.sortModeName / sortAscending; the underlying store
    order never changes — only the proxy's row order.
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import org.kde.softwarecenter.catalog 1.0

Row {
    id: root

    // CatalogFilterModel whose row order this bar controls. For the Sources
    // page, sourceFilter (SourceModel) is used instead — both expose the
    // same sort API surface (sortModeName / sortAscending /
    // setSortModeByName / toggleSortDirection).
    property CatalogFilterModel filter: null
    property QtObject sourceFilter: null
    readonly property QtObject target: sourceFilter ? sourceFilter : filter
    // owning page: railLeft() to exit up, enterListFromSort() to go down
    property var page: null
    property string objectNamePrefix: "sort"

    // default: the catalog row set (A-Z/Version/Date/Size); Sources overrides
    // with its own modes (A-Z/Refreshed — sources have no version or size)
    property var modes: [
        { label: "A-Z", name: "Name" },
        { label: "Version", name: "Version" },
        { label: "Date", name: "InstallDate" },
        { label: "Size", name: "Size" }
    ]

    function focusFirst() {
        if (repeater.count > 0)
            repeater.itemAt(0).forceActiveFocus();
    }

    // pages override where the down key goes (Installed/Sources: the list;
    // Updates: the action button row)
    function focusNextDown() {
        if (root.page && root.page.enterListFromSort)
            root.page.enterListFromSort();
        else if (root.page)
            root.page.focusInitial();
    }

    spacing: Kirigami.Units.smallSpacing

    Repeater {
        id: repeater
        model: root.modes

        delegate: Bigscreen.Button {
            id: chip

            required property var modelData
            required property int index

            readonly property bool isActive: root.target
                && root.target.sortModeName === modelData.name

            objectName: root.objectNamePrefix + "." + modelData.name
            text: modelData.label + (root.target ? (root.target.sortAscending ? " ↑" : " ↓") : " ?")

            onClicked: {
                if (!root.target)
                    return;
                if (root.target.sortModeName === modelData.name)
                    root.target.toggleSortDirection(); // second Return flips
                else
                    root.target.setSortModeByName(modelData.name);
            }

            Keys.onUpPressed: (event) => {
                if (root.page)
                    root.page.railLeft();
                event.accepted = true;
            }
            Keys.onDownPressed: (event) => {
                root.focusNextDown();
                event.accepted = true;
            }
            Keys.onLeftPressed: (event) => {
                if (index > 0) {
                    repeater.itemAt(index - 1).forceActiveFocus();
                } else if (root.page) {
                    root.page.railLeft();
                }
                event.accepted = true;
            }
            Keys.onRightPressed: (event) => {
                if (index + 1 < repeater.count) {
                    repeater.itemAt(index + 1).forceActiveFocus();
                } else if (dirToggle.visible) {
                    dirToggle.forceActiveFocus();
                }
                event.accepted = true;
            }
        }
    }

    Bigscreen.Button {
        id: dirToggle

        objectName: root.objectNamePrefix + ".direction"
        text: root.target && root.target.sortAscending ? "Asc" : "Desc"

        onClicked: {
            if (root.target)
                root.target.toggleSortDirection();
        }

        Keys.onUpPressed: (event) => {
            if (root.page)
                root.page.railLeft();
            event.accepted = true;
        }
        Keys.onDownPressed: (event) => {
            root.focusNextDown();
            event.accepted = true;
        }
        Keys.onLeftPressed: (event) => {
            if (repeater.count > 0)
                repeater.itemAt(repeater.count - 1).forceActiveFocus();
            event.accepted = true;
        }
        Keys.onRightPressed: (event) => {
            if (root.page)
                root.page.railLeft();
            event.accepted = true;
        }
    }
}
