// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    AppGridView — virtualized multi-column card grid for the Discover page,
    replacing the M0-era Flow+Repeater that instantiated every delegate at
    once (the real catalog holds ~7.7k identities — a Flow grid created a
    card for each on section entry).

    Virtualization contract: the view's height is bounded (viewport rows),
    scrolling happens INSIDE the view as focus moves (highlight row driven),
    and only visible delegates exist. The surrounding ScrollablePage keeps
    the focused card on screen through its activeFocusItem tracking.

    Same page-integration surface as SectionListView so PageBase treats
    both identically (D2 identity anchoring, railLeft integration):

      focusIndex(idx)     position + focus the card at model index idx
      focusInitial()      deterministic top focus
      navigate(dx, dy)    row/column movement, railLeft/upPastList integration
      count / currentItem PageBase.listView reanchor contract
      reanchorRow(row)    D2: focus nearest surviving row

    Delegates must call noteFocused(index) when they gain active focus so
    currentIndex tracks the focused card. keyNavigationEnabled is off:
    traversal stays explicit via the card's moveFocus(dx, dy) path.
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.kirigami as Kirigami

GridView {
    id: grid

    // page-level integration (PageBase instance)
    required property var page

    clip: true
    keyNavigationEnabled: false
    interactive: false // remote keys only: the view scrolls via focus, never flicks
    boundsBehavior: Flickable.StopAtBounds
    cacheBuffer: Kirigami.Units.gridUnit * 12

    // card cell metrics (AppCard implicit size + the old Flow spacing)
    property real cardCellWidth: Kirigami.Units.gridUnit * 22
    property real cardCellHeight: Kirigami.Units.gridUnit * 11
    property real cellSpacing: Kirigami.Units.gridUnit * 0.6
    cellWidth: cardCellWidth + cellSpacing
    cellHeight: cardCellHeight + cellSpacing

    // real column count of the laid-out grid (navigation arithmetic basis)
    readonly property int cellsPerRow:
        Math.max(1, Math.floor((width + cellSpacing) / (cellWidth + cellSpacing)))

    // visible rows kept on screen: the view viewport, below which all
    // scrolling is internal (page stays put — couch-distance stability)
    property int viewportRows: 4
    height: Math.min(contentHeight, cellHeight * viewportRows)

    // Called by the focused delegate so currentIndex tracks active focus.
    function noteFocused(index) {
        if (grid.currentIndex !== index) {
            grid.currentIndex = index;
        }
    }

    function focusIndex(idx) {
        if (idx < 0 || idx >= count)
            return;
        currentIndex = idx;
        positionViewAtIndex(idx, GridView.Contain);
        if (currentItem) {
            cardInDelegate(currentItem).forceActiveFocus();
        } else {
            // delegate not instantiated yet: focus after the position pass
            Qt.callLater(function () {
                if (currentItem) {
                    cardInDelegate(currentItem).forceActiveFocus();
                }
            });
        }
    }

    // the focusable card inside a delegate (delegate root is a plain
    // layout wrapper; the AppCard carries objectName "appCard" and focus)
    function cardInDelegate(delegateItem) {
        if (delegateItem.objectName === "appCard") {
            return delegateItem;
        }
        const kids = delegateItem.children;
        for (let i = 0; i < kids.length; ++i) {
            if (kids[i].objectName === "appCard") {
                return kids[i];
            }
        }
        return delegateItem; // fallback (never expected)
    }

    function focusInitial() {
        focusIndex(0);
    }

    // Row/column movement from the focused card's moveFocus signal.
    // Edge rules (Discover page contract):
    //   Left at column 0      -> rail
    //   Up at the first row   -> page.upPastList() (chips on Discover)
    //   Down at the last card -> clamped in place
    function navigate(dx, dy) {
        if (count === 0) {
            return;
        }
        const idx = currentIndex < 0 ? 0 : currentIndex;
        if (dx === -1 && idx % cellsPerRow === 0) {
            page.railLeft();
            return;
        }
        if (dy === -1 && idx < cellsPerRow) {
            page.upPastList();
            return;
        }
        if (dy === 1 && idx === count - 1) {
            // last card, moving down: let the page chain into its next
            // section (optional hook; absent pages keep the clamp)
            if (page.downPastList) {
                page.downPastList();
            }
            return;
        }
        const target = Math.max(0, Math.min(count - 1, idx + dy * cellsPerRow + dx));
        focusIndex(target);
    }

    // D2 reanchor: focus the nearest surviving card (identity-anchored by
    // the page's focusedAnchorRow bookkeeping in PageBase.applyReanchor).
    function reanchorRow(row) {
        if (count === 0) {
            page.focusInitial();
            return;
        }
        focusIndex(Math.max(0, Math.min(row, count - 1)));
    }
}
