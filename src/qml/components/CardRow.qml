// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    CardRow — a HORIZONTAL rail of AppCards, virtualized through a ListView
    so a large category instantiates only the visible window.

    The ListView owns ALL scrolling: highlightRangeMode ApplyRange keeps the
    current item inside the viewport and animates the minimal movement —
    the same mechanism for Left and Right. This component never writes
    contentX itself (manual scroll math chased its own animation and let
    stale requests drag the view).

    API (unchanged contract):
      focusCard(index)   move focus; the rail scrolls by itself
      cardCount()        number of cards in the rail
      focusedCard()      index of the focused card, or -1

    Usage: set `model` and `delegate` (a Component whose root wraps the
    card; required model/index properties live on that root).
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

FocusScope {
    id: root

    property alias model: railList.model
    property Component delegate
    property real cardSpacing: Kirigami.Units.gridUnit * 0.6
    readonly property real scrollX: railList.contentX

    width: parent ? parent.width : 0
    // a horizontal ListView's contentHeight is -1 until its delegates are
    // created, and with a non-positive viewport it never creates them —
    // bootstrap with the compact card height, then settle on the content
    height: railList.contentHeight > 0
            ? railList.contentHeight : Kirigami.Units.gridUnit * 8

    function cardCount() {
        return railList.count;
    }
    function focusedCard() {
        // currentIndex is NOT "has focus": the ListView keeps a currentIndex
        // even when no delegate holds focus (reanchor must distinguish)
        const item = railList.itemAtIndex(railList.currentIndex);
        return item && item.activeFocus ? railList.currentIndex : -1;
    }
    function focusCard(index) {
        if (index < 0 || index >= railList.count) {
            return;
        }
        railList.currentIndex = index; // the view scrolls itself (ApplyRange)
        railList.forceLayout();
        const item = railList.itemAtIndex(index);
        if (item) {
            focusCardItem(item);
        } else {
            focusWhenCreated(index, 40);
        }
    }
    // An offscreen target (deep reanchor) materializes as the view scrolls
    // to it; retry focus-only — scrolling is never touched from here.
    function focusWhenCreated(index, attempts) {
        const item = railList.itemAtIndex(index);
        if (item) {
            focusCardItem(item);
            return;
        }
        if (attempts > 0) {
            Qt.callLater(() => focusWhenCreated(index, attempts - 1));
        }
    }
    function focusCardItem(wrapper) {
        if (!wrapper) {
            return;
        }
        // the delegate wrapper is a plain Item; the card (a FocusScope
        // with the objectName) is its visual child
        let target = wrapper;
        const kids = wrapper.children;
        for (let i = 0; i < kids.length; ++i) {
            if (kids[i].objectName === "appCard") {
                target = kids[i];
                break;
            }
        }
        target.forceActiveFocus();
    }

    ListView {
        id: railList

        width: root.width
        height: root.height
        orientation: ListView.Horizontal
        interactive: false        // keyboard/scroll driven, no touch flicks
        keyNavigationEnabled: false // traversal stays explicit via the page
        spacing: root.cardSpacing
        clip: true
        delegate: root.delegate
        // Keep adjacent cards alive while remote input advances faster than
        // the smooth viewport transition.
        cacheBuffer: Math.max(Kirigami.Units.gridUnit * 30, width * 4)

        // Symmetric native scrolling: keep the current item inside the
        // viewport, animating minimal movement in both directions. The
        // invisible highlight carries the move animation.
        highlightRangeMode: ListView.ApplyRange
        preferredHighlightBegin: 0
        preferredHighlightEnd: railList.width
        highlightMoveDuration: 300
        highlight: Item {}
    }
}
