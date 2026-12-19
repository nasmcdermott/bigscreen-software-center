# M2 Acceptance Report — Real catalog, real identity

Scope per `docs/M2_PLAN.md` (approved by the user 2026-12-16): replace fixture
data with the real catalog everywhere, surface real identity metadata, stay
network-free, keep D1/D2/D3 intact. M1.1 source toggles remain parked
(`docs/M1.1_PARKED.md`); transactions are M3 scope.

## What was built

- **Task 1 — AppStream metadata extraction**: `appstreampool` extracts
  summaries, descriptions, project licenses, homepage URLs, categories and
  icon candidates from the local AppStream pool; `packageresolver` carries
  them onto `AppIdentity` (canonical metadata per D1). Identity counts on the
  dev host: pool 4174 entries → 7674 identities, 4170 with icon candidates.
- **Task 2 — icon provider**: `src/appicons.{h,cpp}` —
  `CatalogIconProvider` (`image://catalog/<id>`), resolution chain local
  AppStream icon file → theme icon → empty image (letter tile stays).
  Immutable snapshot swap via `setIconIndex`; registered in `main.cpp` and
  the test harness; 6 unit tests in `tst_appicons`.
- **Task 3 — live assembler wiring**: `main.cpp` creates the shared
  `CatalogStore` + `CatalogAssembler` (context properties `catalogStore` /
  `catalogAssembler`), assembles at startup; all five pages bind through
  `CatalogModel{store: catalogStore}` with fixture fallback when the context
  property is absent (tests). Loading states via `CatalogAssembler.running`.
- **Task 4 — details dialog v2**: bold summary lead, multi-line elided
  description (8 lines), License / Source / Homepage rows; stale "fixture"
  notice removed. All five call sites pass the new fields. Live-verified on
  GNU IceCat (rich metadata) and xl2tpd (weak fallback), plus a
  kernel-cachyos update row ("No description available", Source —, Status:
  Update available). Task 4 was executed without touching OSK/search logic
  (peer agent's turf; verified via `list_agents` + mtimes).
- **Task 5 — icons in cards/lists**: `AppCard` renders the provider image
  over the letter tile with `Image.Ready` fallback; root cause of missing
  icons was `icon.url().toString()` vs `toLocalFile()` (fixed in
  `appstreampool`). Cache-busting via `catalogStore.revision` on the image
  URL: QML image requests that fail before the snapshot lands never retry,
  so every card URL carries the store revision and re-requests after a
  rebuild. Live: icons render across Home/Discover.
- **Task 6 — performance + polish**:
  - `SCPERF` build timing line (build ms / identities / ok): warm builds
    ~11.6–11.9 s for 7674 identities; the UI never blocks (assembler runs on
    `QtConcurrent`, swap is a single coalesced reset on first populate —
    M2.5).
  - **`count` Q_PROPERTY on `CatalogModel`, `CatalogFilterModel` and
    `SourceModel`.** QML adds no automatic `count` to C++ QAIM-derived
    models; every count binding (subtitles, `SectionState` empty checks,
    Home rail collapse) previously read `undefined` — which hid empty
    states and, with the new rail-collapse rule, blanked entire pages.
    Fixed with notified `count` properties on all three models.
  - **SectionHeader width fix**: the header `Item` sat in a `Column`, which
    does not assign widths — the header collapsed to 0 width and painted
    nothing (had been invisible since the M2 swap landed). Now
    `width: parent.width`.
  - Real subtitles: Home "7674 applications for this device", Discover
    "…in the catalog", Updates "452 updates available" (else "Everything up
    to date"), Installed "3578 packages installed", Sources "18 sources
    configured (M1.1 parked)".
  - Empty Home category rails collapse (indices stay stable); Sections keep
    their `SectionState` loading/empty/data handling.
  - `UpdatesPage` badge guard against transient undefined `updateKind`
    during model churn (removed 454× TypeError spam per session).
  - **Virtualized list pages (user-reported "crawl after opening Installed")**:
    Installed/Updates/Sources used a `Column + Repeater`, instantiating every
    delegate up front — Installed created ~3,578 `ListRow`s at once. Replaced
    with a shared `SectionListView` (src/qml/components/SectionListView.qml):
    a `ListView` with explicit traversal primitives (focusIndex / focusInitial
    / navigate / reanchorRow), `keyNavigationEnabled` off (traversal stays
    explicit via ListRow.moveFocus), and `PageBase` reanchor routed through
    the view for virtualized pages (off-screen delegates no longer exist).
    Live: 15 rapid Down presses at ~25 ms cadence processed without lag deep
    in the 3,578-row list; dialog open/Esc/focus-restore and re-entry
    (deterministic row 0) verified on deep rows. Discover's result grid still
    uses a Flow — conversion deferred (file shared with the OSK/search work).
  - Diagnostic surface: `SC_FOCUS_DEBUG=1` now also routes QML console
    output to stderr (`SCLOG`) — this host's logging rules suppress
    categorized Qt logging entirely, which previously made QML warnings
    invisible; SCSTORE store-signal trace; SCFOCUS3 focus transitions.
- **Task 7 — docs**: this report; README updated to M2 (architecture, M2
  diagnostic surface, key-value decoding table); `FOCUS_GRAPH.md` gained an
  M2 section (rail index naming + strengthened navigation assertions, count
  properties, rail collapse, dialog footer).

## Verification (all executed)

- **Unit suites: 11/11 green** (`ctest --test-dir build -E host`), including
  the 6 `tst_appicons` cases, `tst_navigation` with the strengthened rail
  index assertions (`railDelegate.1` after Down — the old objectName-only
  comparison could not detect a silently no-op Down), and `tst_layout`
  (1080p + 4K@2×).
- **Host suites: 2/2 green** (`ctest --test-dir build -L host`).
- **Live session, real data** (plasma-bigscreen-wayland, ydotool-driven,
  `spectacle` captures):
  - Home: header "Home — 7674 applications for this device"; rails render
    with real icons (GNU IceCat, LIVES, PPSSPP); empty Utilities rail
    collapsed.
  - Discover: header count, search field, category chips, icon grid.
  - Updates: "452 updates available" with real EVR rows; details dialog on
    an update row shows weak-identity fallback.
  - Installed: "3578 packages installed"; real rpmdb rows.
  - Sources: "18 sources configured (M1.1 parked)"; real repo list with
    Enabled/Disabled badges (toggles remain parked — M1.1).
  - Rail navigation Down 0→1→2→3→4 (SCFOCUS trace), Return activates
    sections, Left returns to the rail anchored at the active section's
    delegate (D2).
  - Dialog open → footer Close via Return, Esc closes; focus restores into
    the shell.
- **Offscreen renderer**: `sctake-screenshot` (1080p and `SC_SCREENSHOT_SCALE=2`
  4K@2×) — tree dump depth raised 6→14 to make deep content visible in
  diagnostics.

## Known noise (documented, not bugs)

- `Failed to get image from provider` for weak identities without any icon
  candidate — the provider's designed empty-image fallback (letter tile
  shows).
- Upstream `org.kde.bigscreen DialogButtonBox.qml` ListView warning — KDE's
  own QML, not ours.
- First catalog build on a cold start takes ~60–90 s on the dev host (rpm-md
  + zchunk parsing); warm rebuilds ~12 s. The UI shows loading states and
  never blocks (worker-thread assembler).

## Gate

13/13 suites green (11 unit + 2 host). Live verification above was executed
in this session. Remaining M2 follow-ups are parked/deferred by design:
M1.1 toggles (parked), transactions (M3), OSK/keyboard on Discover (peer
agent's active work, explicitly not touched in this milestone).
