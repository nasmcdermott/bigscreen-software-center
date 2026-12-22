// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    PageBase — contract implemented by every section page:

      property string sectionId   set by AppShell
      signal railLeft()           page asks for rail focus (Left at column 0)
      function focusInitial()     deterministic initial focus for the section
      property string loadState   "loading" | "data" | "empty" | "error"
*/

pragma ComponentBehavior: Bound

import QtQuick

FocusScope {
    id: root
    objectName: "page." + sectionId

    property string sectionId: ""
    property string loadState: "data"
    signal railLeft()

    // M2 task 3: true while the shared catalog assembler is building. Pages
    // drive their loading/empty states from this instead of fixture flags.
    property bool catalogLoading: typeof catalogAssembler !== "undefined" ? catalogAssembler.running : false

    function focusInitial() {
        // overridden in subclasses
    }

    // Focus target when the list's Up key goes past the topmost row.
    // Default: back to the rail. Pages with a SortBar override it to focus
    // the sort chips first (gamepad-only rule: everything reachable).
    function upPastList() {
        railLeft();
    }

    // Focus target when a SortBar chip's Down key is pressed.
    function enterListFromSort() {
        focusInitial();
    }

    // ---- identity-anchored focus (M1 plan §6.5, rule D2) ----
    // Rows report focus via noteRowFocus(); non-row focusables (search
    // field, chips, buttons) clear it via noteNonRowFocus(). When a model
    // change removes the focused row (background refresh), reanchorFocus()
    // restores focus to the NEAREST SURVIVING row (same index, clamped) or
    // the section default — but only when the page actually holds focus.
    // Background refreshes never steal focus.
    property string focusedAnchorId: ""
    property int focusedAnchorRow: -1
    property bool rowHasFocus: false
    property bool overlayOpen: false // a modal dialog above this page
    // M2 task 6: virtualized list (SectionListView) when the page's rows
    // live in a ListView; null for Repeater-based pages (Home, Discover)
    property var listView: null

    // Re-anchor decisions run DEFERRED: rowsRemoved notifications arrive
    // while the Repeater still holds the doomed delegate (it still has
    // focus), and focus changes made during the notification are overridden
    // by the delegate destruction cleanup anyway.
    Timer {
        id: anchorTimer
        interval: 1
        onTriggered: root.applyReanchor()
    }

    function noteRowFocus(identityId, row) {
        focusedAnchorId = identityId;
        focusedAnchorRow = row;
        rowHasFocus = true;
    }

    function noteNonRowFocus() {
        rowHasFocus = false;
    }

    function containsPageFocus() {
        let item = root.Window.window ? root.Window.window.activeFocusItem : null;
        while (item) {
            if (item === root) {
                return true;
            }
            item = item.parent;
        }
        return false;
    }

    // true when focus was lost by this page (delegate destruction fallback:
    // window content item / null) or still sits inside it — i.e. NOT when
    // the user deliberately moved to the rail or another page (D2)
    function focusLostOrInsidePage() {
        const win = root.Window.window;
        const fi = win ? win.activeFocusItem : null;
        if (containsPageFocus()) {
            return true;
        }
        return fi === null || (win && fi === win.contentItem);
    }

    // force=true: a deliberate programmatic return (M3.4 detail-page close);
    // skips the focus-location heuristic — focus is wherever the closing
    // layer left it (shell root), not "lost"
    property bool _forceReanchor: false

    function reanchorFocus(force) {
        _forceReanchor = force === true;
        if (!force && (!rowHasFocus || overlayOpen || !focusLostOrInsidePage())) {
            return;
        }
        anchorTimer.restart(); // deferred: applyReanchor() after removal settles
    }

    function applyReanchor() {
        const force = _forceReanchor;
        _forceReanchor = false;
        if (!force && (!rowHasFocus || overlayOpen)) {
            return;
        }
        const r = rows();
        for (let i = 0; i < r.length; ++i) {
            if (r[i].activeFocus) {
                return; // a row still holds focus — nothing was lost
            }
        }
        // Where did focus go? If it was lost (content-item fallback after
        // delegate destruction) or still sits inside this page, re-anchor.
        // If the user moved to the rail or another page, do nothing —
        // never steal focus (D2).
        if (!force && !focusLostOrInsidePage()) {
            rowHasFocus = false;
            return;
        }
        if (listView) {
            // virtualized page: off-screen delegates do not exist, so the
            // "a row still holds focus" loop over rows() cannot run; the
            // currentItem check covers the still-focused case instead.
            if (listView.currentItem && listView.currentItem.activeFocus) {
                return;
            }
            const lrow = Math.min(focusedAnchorRow, listView.count - 1);
            focusedAnchorId = "";
            focusedAnchorRow = -1;
            rowHasFocus = false;
            if (lrow >= 0) {
                listView.reanchorRow(lrow);
            } else {
                focusInitial();
            }
            return;
        }
        // the focused row was removed: prefer its stable backend identity,
        // then fall back to the nearest surviving position (D2).
        let row = Math.min(focusedAnchorRow, r.length - 1);
        if (focusedAnchorId.length > 0) {
            const identityRow = r.findIndex((item) => item && item.anchorId === focusedAnchorId);
            if (identityRow >= 0)
                row = identityRow;
        }
        focusedAnchorId = "";
        focusedAnchorRow = -1;
        rowHasFocus = false;
        if (row >= 0 && r[row]) {
            r[row].forceActiveFocus();
        } else {
            focusInitial(); // section default (e.g. emptied page)
        }
    }

    // After a dialog closed whose captured focus owner was destroyed by a
    // refresh, the page re-anchors even though rowHasFocus was reset.
    function reanchorAfterDialog() {
        rowHasFocus = true;
        anchorTimer.restart();
    }

    // pages with row containers override this (list of row/card items)
    function rows() {
        return [];
    }
}
