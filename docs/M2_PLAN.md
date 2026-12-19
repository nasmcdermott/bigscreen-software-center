# M2_PLAN.md — M2 "Real catalog, real identity"

Scope approved by user 2026-12-16. Gate discipline: task-by-task
authorization; no task starts without an explicit go.

## §1 Goal

Replace fixture data in the running app with the real catalog (assembler
→ shared store → pages) and present real identity metadata: icons,
descriptions, versions, license, origin, categories. Everything stays
network-free.

## §2 Approved scope

1. Assembler wired into the live app (background build, progressive
   population, loading/empty/error states).
2. Real icons with deterministic fallback chain.
3. Details dialog v2 with real metadata.
4. Tests for all of the above; suites stay green.

## §3 Rules of engagement (binding)

- D1/D2/D3 carry over unchanged. Specifically:
  - **No network access from the app or tests.** Forbidden APIs include,
    non-exhaustively: AppStream remote fetch/metadata-update helpers,
    `flatpak_installation_update_appstream_sync*`,
    `flatpak_installation_install/remove/update*`, PackageKit
    Transaction/RefreshCache/Install/Remove/Update, `dnf5` invocations,
    QNetworkAccessManager use for catalog data.
  - Icons/screenshots come from LOCAL state only: installed swcatalog,
    rpm-md appstream caches, Flatpak appstream branches, installed theme
    icons. If a source is unavailable offline, the fallback chain handles
    it — never a fetch.
  - D2 focus rules apply to progressive population: model changes during
    builds must never steal focus; identity-anchored reanchor only.
- M1.1 (source toggles) stays parked; not touched in M2.
- Transactions are M3 and are NOT prepared or stubbed here.

## §4 Tasks

### Task 1 — AppStream metadata extraction (icons + details)
- `src/catalog/appstreampool.{h,cpp}`: retain per-component metadata
  alongside the index entries: icon candidates (theme icon names, local
  cached icon file paths from AppStream icons; xdg-data icon lookups),
  description, projectLicense, homepage URL, categories.
- `src/catalog/packageresolver.h`: extend `ComponentIndexEntry` (or add a
  parallel `ComponentMeta` keyed by id — implementer's choice, plan note
  required) with these fields; resolver forwards them into
  `AppIdentity`/identity metadata.
- Verification: host test asserts known identities carry icon candidates
  + description from this machine's real caches; offscreen tests use
  fixtures.

### Task 2 — AppIcons image provider
- New `src/appicons.{h,cpp}` + `QQuickImageProvider` subclass
  (`image://catalog/<identityId>`), registered in main.cpp and in the
  test harness.
- Resolution order per identity: AppStream cached icon file → Flatpak
  exported icon on disk → theme icon by name → null (QML falls back to
  the letter tile).
- Async provider (`QQuickAsyncImageProvider` if trivially applicable,
  else requestPixmap with a small worker pool) — no UI-thread file IO
  beyond cached lookups; document the choice.
- Tests: provider unit tests with fixture caches (order, fallback, cache
  key handling), plus a host case against the real pool.

### Task 3 — Assembler wiring in the live app
- `src/main.cpp`: create the shared `CatalogStore` + `CatalogAssembler`,
  expose the shared model via a context property; kick one assemble at
  startup.
- `src/qml/pages/PageBase.qml` + the five pages: drop per-page fixture
  `CatalogModel`s; consume the shared context model; SectionHeader
  subtitles change from "Fixture data (M0)" to real counts or states.
- Loading/empty/error states use the existing `SectionState`; a failed
  build shows the error line and keeps last-good data (§7 semantics).
- Focus: no page calls `focusInitial()` while a build is in flight unless
  the section is empty; D2 anchoring covers removed rows (already tested
  in `tst_refresh`).
- Tests: shell-level test loading AppShell against the real assembler
  (offscreen); sections populate; focus never lands on rail mid-build.

### Task 4 — Details dialog v2
- `src/qml/components/AppDetailsDialog.qml`: real description
  (wrapped, scrollable), version(s), license, homepage, origin,
  categories; keep the metadata-note line (§7).
- Layout for couch distance (bigger type, spacing); unchanged focus
  contract (open capture, close restore, reanchor after dialog).
- Tests: content mapping (model roles → fields), focus contract unchanged
  (`tst_navigation` dialog case extended).

### Task 5 — Icons in cards and rows
- `src/qml/components/AppCard.qml`, `ListRow.qml`: icon element renders
  `image://catalog/…`; letter-tile fallback when the provider yields
  nothing; `UpdatesPage`/`InstalledPage` rows get small icons if layout
  permits without breaking the ring metrics.
- Tests: `tst_layout` additions (icon element presence, fallback path).

### Task 6 — Performance + polish
- Startup profile: first frame before assemble completes; UI never
  blocks (assembler is worker-thread; store swaps coalesced — verify with
  a 300k-candidate build timing log).
- Section counts in subtitles; empty-section handling (a category with
  zero apps shows the empty state, not a blank page).
- Screenshot sweep at 4K/1080p; real-session launch check.

### Task 7 — Docs + M2 report
- README architecture section update (fixtures removed), FOCUS_GRAPH
  update (progressive population), `docs/M2_REPORT.md` with §-style
  criterion evidence.

## §5 Gate

Suite grows: existing 12 + new appwiring suite + icon provider cases;
all green required, plus real-session verification. User review per task
and a final M2 verdict.
