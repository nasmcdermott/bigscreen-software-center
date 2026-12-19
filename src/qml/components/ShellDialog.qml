// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    ShellDialog — project-owned dialog wrapper around the installed
    Bigscreen Dialog. Captures the currently focused item on open and
    restores focus to it on close (deterministic focus restoration).
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen

Bigscreen.Dialog {
    id: root

    // Emitted after every close (after focus restoration ran); pages use it
    // to re-anchor focus when the refresh removed the row under the dialog.
    signal overlayClosed()
    // Emitted when the dialog opens (pages track overlay state with it).
    signal overlayOpened()
    // Emitted on close when the captured focus owner no longer exists
    // (destroyed by a background refresh) — nothing could be restored.
    signal focusOwnerLost()

    property Item __focusOwner: null

    // Gamepad-friendly dismissal: the Bigscreen dialog footer's Close
    // button is reachable, but the shell also accepts Esc/Back here.
    Keys.onEscapePressed: root.close()
    Keys.onBackPressed: root.close()
    // Direction keys on the footer button itself are handled by dialogs
    // that provide an explicit footer (the Bigscreen standard footer's
    // button consumes arrows before they reach this scope).

    onAboutToShow: {
        // Popup is not an Item: Window.window must be reached through the
        // contentItem (attached properties only work on Items)
        const win = root.contentItem ? root.contentItem.Window.window : null;
        __focusOwner = win ? win.activeFocusItem : null;
        root.overlayOpened();
    }
    onClosed: {
        // restore AFTER the dialog's close machinery finishes: the modal
        // overlay teardown clears/steals focus synchronously and would
        // otherwise drop active focus on the window root item afterwards.
        // Two callLater hops so the overlay teardown fully unwinds first.
        const owner = __focusOwner;
        __focusOwner = null;
        Qt.callLater(() => {
            if (owner && !root.visible) {
                owner.forceActiveFocus();
            }
            root.overlayClosed();
        });
    }
}
