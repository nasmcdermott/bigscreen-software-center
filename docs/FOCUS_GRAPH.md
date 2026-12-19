# M0/M1/M2 Focus Graph and Navigation Contracts

This document establishes the **intentional** navigation relationships of the
M0 shell. Every relationship here is implemented explicitly (no reliance on
Tab traversal, no global key interception) and covered by
`tests/tst_navigation.cpp`.

## Global structure

```
┌────────────┬──────────────────────────────────────────┐
│ rail       │ page (one of 5 sections, all loaded)     │
│ (left)     │                                          │
└────────────┴──────────────────────────────────────────┘
```

## Rail (NavigationRail.qml)

| Key | Action |
|---|---|
| Up / Down | move between the 5 section items, **clamped** at both ends (no wrap — the graph stays predictable) |
| Right | move focus to the current section page's **initial focus item** |
| Return | activate the section (switch page) **and** move focus into it |
| Left | ignored (rail is leftmost) |
| Back (Esc / remote back / mouse back via `Bigscreen.BackHandler`) | shell back policy: focus on rail ⇒ quit request |

Rail items are the only focusable objects inside the rail; the active section
is marked with a blue edge bar and the focused item with a large focus border.

## Pages — deterministic initial focus

| Section | Initial focus | Reason |
|---|---|---|
| Home | first card of the first rail | primary browsing content |
| Discover | search field | search is the entry action on Discover |
| Updates | first update row (Check button is reachable via Down) | content first |
| Installed | first installed row | content first |
| Sources | first source row | content first |

Sections persist their loaded state; `focusInitial()` is called by AppShell on
section activation. Per-item focus restoration within a section (e.g. after a
dialog closes) is handled by QQC2 popup focus restore plus ShellDialog's
explicit capture/restore.

## Page-level directional rules

### Home (rail-of-rails)
- Left/Right: previous/next card within the rail (clamped).
- Up/Down: previous/next category rail (clamped at both ends).
- **Left at column 0 ⇒ rail.**
- Return: fixture details dialog.

### Discover
- Vertical chain: search ⇄ chips ⇄ grid (Up/Down).
- Search: Left ⇒ rail; Down ⇒ chips.
- Chips: Left at first chip ⇒ rail; Right/Left move between chips; Return selects category.
- Grid: Left at column 0 ⇒ rail; **Up from the first grid row ⇒ chips**;
  Left/Right/Down move within the flow grid (column count = computed from
  page width, 1–4 columns); clamped otherwise.
- Return: fixture details dialog.

### Updates / Installed / Sources (single-column lists)
- Up/Down: previous/next row (clamped).
- **Left at column 0 ⇒ rail.**
- Return: fixture details dialog (Sources: read-only source details).
- Updates page: "Check for updates" button — Down moves into the list,
  Left moves to rail. Re-checking restarts the simulated loading state.

## Back policy (single, explicit)

1. If a dialog/overlay is open → the Bigscreen `Dialog`'s own `BackHandler`
   closes it; `ShellDialog` restores focus to the item focused before opening.
2. Else if focus is inside a page → focus moves to the rail.
3. Else (focus on rail) → `AppShell.quitRequested()` (window close).

There is deliberately no other back path; this is the contract tested in
`backFromPageGoesToRail` and `dialogFocusCaptureAndRestore`.

## Input mapping note

Controller/remote input reaches the app as key events via
`plasma-bigscreen-inputhandler` (SDL3 gamepads, libcec remotes, uinput
devices). Directional pads and D-pads map to arrow keys; back buttons map to
Escape. The navigation tests drive the same arrow/Escape key events, which is
the base layer of controller compatibility; the uinput event-stream
equivalence suite (T4 in the test plan) and an on-device manual run complete
the gate and are scheduled for M6.

# M1 — identity-anchored focus under background refresh

M1 adds a second focus contract (`PageBase.qml`, tested in
`tests/tst_refresh.cpp`): the catalog is now REAL and refreshes in the
background, so focus must survive catalog mutations (review rule D2).

## Anchor tracking

- Every row/card reports focus identity: `page.noteRowFocus(identityId, row)`
  on focus gain (`anchorId` = the row's catalog identity id, never a row
  index alone).
- Non-row focusables (Discover search field, category chips, Updates check
  button) report `noteNonRowFocus()` — the page must not re-anchor around
  them.

## Re-anchor rule (D2)

When a background refresh removes rows (store removal or a section filter
change), the page re-anchors **only if all of these hold**:

1. a row of this page held focus immediately before (`rowHasFocus`),
2. no modal overlay is open (`overlayOpen`) — a dialog rides above the page
   and owns focus until it closes,
3. focus was LOST (window content-item fallback after delegate destruction)
   or is still inside this page — if the user moved to the rail or another
   page, nothing is stolen.

The re-anchor target, in order:

1. nothing to do if a row still holds focus;
2. **nearest surviving item**: the same row index, clamped to the new count;
3. **section default**: `focusInitial()` (e.g. when the section emptied).

The decision and the focus call run DEFERRED (1 ms timer): `rowsRemoved`
notifications arrive while the Repeater still holds the doomed delegate, and
focus changes made during the notification are overridden by the delegate
destruction cleanup.

## Dialog deferral

`ShellDialog` captures the focused item on open and restores it on close.
If a refresh destroyed the captured row while the dialog was open, the
restoration target is gone (QML Item properties are guarded — no dangling
access); the dialog emits `focusOwnerLost()` and the page re-anchors through
the same rule on `overlayClosed`.

## No-op refresh guarantee

`CatalogStore::swapCatalog` is diff-based: a refresh over unchanged system
state emits zero change records and zero QAIM notifications — the scene,
models and focus are untouched. Covered by `tests/tst_edgecases.cpp` and the
host test `rebuildWithSameDataIsNoOp`.


# M2 additions

M2 keeps every M0/M1 contract unchanged. New navigation-relevant behavior:

## Rail object naming

Rail delegates are named `railDelegate.<index>` (Home=0 … Sources=4). The
M1-era tests compared only `"railDelegate"`, which made a silently no-op
Down press indistinguishable from real movement; `tests/tst_navigation.cpp`
now asserts the exact delegate index for rail movement (see
`railDirectionalNavigation`) and the D2 anchor on Left-from-page
(`railDelegate.3` for the Installed section).

## Model `count` properties

`CatalogModel`, `CatalogFilterModel` and `SourceModel` expose a real
`count` Q_PROPERTY. QML does not add an automatic `count` to C++
QAbstractListModel-derived types, so every empty-state binding
(`SectionState` state checks, subtitle counts, Home rail collapsing) is now
bound to a notified property instead of reading `undefined` (which made
empty states unreachable and, with the M2 task 6 rail-collapse rule, hid
whole pages).

## Home rail collapse

A Home category rail with zero cards collapses (`visible: rowModel.count >
0`). The rails keep their fixed indices, so rail/column math
(`rowCount`, `rowsRepeater.itemAt`, focusInitial, reanchor) is unaffected;
`focusInitial` and `navigate` already skip rows with `cardCount() === 0`.

## Details dialog footer

The details dialog footer is an explicit `QQC2.DialogButtonBox` with a
Close button that dismisses on any direction key (couch-distance rule:
no precision pointing at a small ✕). Shell-level Esc/Back still close the
dialog via `ShellDialog`. On close, focus is restored to the dialog's
anchor row through a deferred `Qt.callLater` restore past overlay teardown
(M2.5 regression tests: `dialogCloseAlwaysRestoresFocusIntoShell`).

## Diagnostic key decoding

`SC_FOCUS_DEBUG=1` logs key events with Qt key values: Left=16777234,
Up=16777235, Right=16777236, Down=16777237, Return=16777220,
Escape=16777216. (A misdecoding of these values cost an hour of
phantom-bug hunting during M2 task 6 — recorded here so it is not repeated.)
