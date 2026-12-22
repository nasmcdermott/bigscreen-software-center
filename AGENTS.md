# AGENTS.md — rules for coding agents working on this repository

Bigscreen Discover is a TV / remote-first software center for KDE Plasma
Bigscreen. Read `README.md` for the current feature status and `docs/` for the
milestone plans and reports. The rules below are binding for every change; if
a task seems to require breaking one of them, stop and ask instead of
substituting a different architecture.

## Branding and identity

- The application and every user-visible entry that names it must say
  **"Bigscreen Discover"** — never "Bigscreen Discoverer" or any other variant.
- Canonical identity (D1) is independent of install state: one application is
  one identity regardless of which backends provide it. Identity-anchored
  focus (D2) must survive refreshes; background refreshes never steal focus.

## Unified Discover experience (sources are equal)

- PackageKit (native packages), Flatpak, Snap, and any future packaging
  backend are **equal sources in one shared catalog**. There is no
  source-segregated browsing: no standalone per-source rail section, no
  per-source page, no source that becomes "the" recommendation.
- Every source's results appear in the same Discover browse/search/filter
  grid and open in the same details/install flow, with stable identities.
  A source gets no special placement, priority, or standout treatment in
  Home's featured picks or any other listing.
- Recommendations must stay provider-neutral: curated feeds (KDE featured
  JSON, ODRS ranks) are used as-is; local fallbacks pick only catalog
  entries, never transient search-created rows from one backend.

## Packaging methods, distros, and backend discipline

- The app must remain compatible with **all packaging methods and distros
  Plasma / Plasma Bigscreen supports**: native packages (rpm, deb, ...)
  through PackageKit, Flatpak through libflatpak, Snap through snapd-qt,
  firmware through libfwupd, community content through KF6 KNewStuff. Do
  not assume Fedora, rpm, or any single distro in code or tests.
- Never shell out to a package manager (rpm, dnf, apt, flatpak CLI, snap
  CLI, ...) and never add app-owned privileged helpers or polkit agents.
  Everything goes through the same platform APIs desktop Discover uses.
- Backend data is authoritative for its own state (PackageKit marks update
  candidates; snapd knows installed snaps; libflatpak knows installations).
  The UI never derives backend facts by guessing from version strings.

## Gamepad / remote interaction only

- Every interactive element must be operable with a TV remote / gamepad:
  **arrow keys + Return (activate) + Back/Escape only**. No interaction may
  require a mouse, hover, or pointer.
- Keep a strict focus graph. Every page documents its focus contract in a
  header comment (see `src/qml/pages/DiscoverPage.qml`); update it when you
  change navigation. Left at a page's first column returns to the rail; Up
  past the first row goes to the element above; focus is never dropped or
  left on an unreachable item.
- Respect strict on-screen boundaries: content must stay inside the safe
  area at 1920x1080 and 3840x2160 (2x scaling), text must not overflow its
  container, and focus-driven scrolling must never scroll the outer page
  horizontally. Long lists are virtualized; only viewport delegates exist.

## Design language

- Follow the design language of KDE's **bigscreen-ui** component library
  (https://invent.kde.org/libraries/bigscreen-ui — Qt Quick components for
  TV/console-style platforms). Use `org.kde.bigscreen` / bigscreen-ui
  components, Kirigami theming and units rather than bespoke styling, and
  `BackHandler`-style Back semantics where applicable.
- New screens should look and navigate like the existing pages: section
  headers, card grids/rows, the navigation rail, and the shared detail page.

## Verification expectations

- Build and run the tests before reporting done:
  `cmake --build build -j$(nproc) && ctest --test-dir build --output-on-failure`
  and keep `git diff --check` clean.
- Navigation and focus behavior changes need a test in
  `tests/tst_navigation.cpp` (synthetic key events through the real focus
  system). Catalog/store behavior changes need coverage in the matching
  `tests/tst_*.cpp`.
- Do not add temporary diagnostics, logging, or screenshot artifacts to the
  deliverable; remove disposable test artifacts when finished.
