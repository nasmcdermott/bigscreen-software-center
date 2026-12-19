// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    SectionListView — virtualized single-column list for the section pages
    (Installed / Updates / Sources), replacing the M0-era Column+Repeater
    that instantiated every delegate at once (the Installed page created
    ~3.6k ListRows up front — the "crawl after opening Installed").

    The view owns scrolling and delegate lifecycle; the page keeps its
    PageBase focus contract (D2 identity anchoring, railLeft integration)
    through the primitives exposed here:

      focusIndex(idx)     position + focus the row at model index idx
      focusInitial()      deterministic top-of-page focus
      navigate(dx, dy)    single-column movement, railLeft integration
      count               model row count

    Delegates must keep objectName "listRow" (the navigation/refresh tests
    assert it) and must call list.noteFocused(index) when they gain active
    focus so the view keeps currentIndex in sync with the focused row.

    keyNavigationEnabled is off: traversal stays explicit via the ListRow
    moveFocus(dx, dy) path so the page decides every transition.
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.kirigami as Kirigami

ListView {
    id: list

    // page-level integration (PageBase instance)
    required property var page

    clip: true
    keyNavigationEnabled: false
    boundsBehavior: Flickable.StopAtBounds
    flickDeceleration: Kirigami.Units.largeSpacing * 20
    maximumFlickVelocity: Kirigami.Units.largeSpacing * 120
    cacheBuffer: Kirigami.Units.gridUnit * 12
    spacing: Kirigami.Units.smallSpacing

    // Called by the focused delegate so currentIndex tracks active focus.
    function noteFocused(index) {
        if (list.currentIndex !== index) {
            list.currentIndex = index;
        }
    }

    function focusIndex(idx) {
        if (idx < 0 || idx >= count)
            return;
        currentIndex = idx;
        positionViewAtIndex(idx, ListView.Contain);
        console.warn("SANCHOR focusIndex idx=", idx, "count=", count,
            "currentItem=", currentItem !== null ? currentItem.objectName : "null");
        if (currentItem) {
            // synchronous when the delegate already exists (focusInitial and
            // the navigation tests rely on immediate focus)
            currentItem.forceActiveFocus();
        } else {
            // delegate not instantiated yet: focus after the position pass
            Qt.callLater(function () {
                if (currentItem) {
                    currentItem.forceActiveFocus();
                }
            });
        }
    }

    function focusInitial() {
        focusIndex(0);
    }

    function navigate(dx, dy) {
        if (count === 0) {
            return;
        }
        const idx = currentIndex < 0 ? 0 : currentIndex;
        // Up at the topmost row: the SortBar when the page has one,
        // otherwise back to the rail (grip pass M2.5)
        if (dy === -1 && idx === 0 && dx === 0) {
            page.upPastList();
            return;
        }
        if (dx === -1) {
            page.railLeft();
            return;
        }
        const target = Math.max(0, Math.min(count - 1, idx + dy + dx));
        focusIndex(target);
    }

    // D2 reanchor: focus the nearest surviving row (identity-anchored by
    // the page's focusedAnchorRow bookkeeping in PageBase.applyReanchor).
    function reanchorRow(row) {
        if (count === 0) {
            page.focusInitial();
            return;
        }
        focusIndex(Math.max(0, Math.min(row, count - 1)));
    }
}
