# bigscreen-software-center

A TV / remote-first software center for Fedora Linux running KDE Plasma
Bigscreen, built on the same package backends as desktop Discover —
PackageKit and libflatpak — with a curated, 10-foot-UI Home.

**Status: alpha.** Core browsing, navigation, and transactions work end to
end on a real Fedora system; the edges (review submission, offline-update
paths on every host, Bigscreen-runtime polish) are still being hardened.
See [Limitations](#alpha-limitations).

![Home](softwarecenter-home-1080p.png)

## What it does

- **Real catalog, no fake data.** Installed and available native packages
  are enumerated read-only through PackageKit; installed Flatpak apps (system
  + user) and AppStream metadata from local state are resolved into one
  canonical identity list. PackageKit candidates enrich existing or
  AppStream-anchored package artifacts without defining app identity.
- **Transactions through the platform, never around it.** Install, update,
  and remove go through PackageKit (RPM) and `FlatpakTransaction`
  (Flatpak). No dnf shell-outs, no application-owned privileged helpers, no
  repository modification. RPM Fargo-style offline updates follow whatever
  PackageKit is configured for.
- **Discover-shaped Home.** A featured banner synced from the same
  `featured-5.9.json` that desktop Discover's carousel uses, plus Most
  Popular / Editor's Choice / Highest-Rated rails ranked with KDE's public
  ODRS ratings snapshot (24 h caches; offline serves stale data or
  deterministic local picks).
- **TV Certified.** A curated category listing exactly the apps identified
  as remote-friendly for a TV session, filtered against the device's real
  catalog — cards are never fabricated.
- **Built for the remote.** Every screen is operable with arrow keys /
  d-pad, Return, and Back alone. Focus is identity-anchored: background
  catalog refreshes never steal or drop focus. Rails and grids are
  virtualized, so a 7.7k catalog stays smooth.
- **Updates & Sources.** Individually selectable updates (native packages +
  Flatpak), refresh-cache action, and a truthful view of configured native
  sources and Flatpak remotes.
- **Details & reviews.** Icons, summaries, descriptions, licenses,
  homepages, per-source origins, and ODRS ratings/reviews (read-only;
  submission is deferred).

## Controls

| Key / input | Action |
|---|---|
| Arrows / d-pad | Move focus; rails scroll one card at a time |
| Return / Enter | Open the focused app / activate |
| Back (Escape) | Dialog → detail → page → rail → quit |

## Build

Requires: Qt 6 (Core/Gui/Quick/QuickTest/Concurrent), ECM 6.14+, Kirigami 6,
the `org.kde.bigscreen` QML module from plasma-bigscreen, AppStreamQt 1.1,
packagekitqt6 1.1, and the development headers of flatpak.

Verified against Fedora 45 (Qt 6.12, KF 6.33, plasma-bigscreen 6.8.4,
rpm 6, flatpak 1.18, AppStream 1.1).

    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build

## Run

    ./build/bin/softwarecenter            # standalone (also on plain desktop)

or launch from the Bigscreen launcher via the `.desktop` entry in `data/`.

## Tests

    ctest --test-dir build --output-on-failure     # gating suite (17 suites)

The gating suite is host-independent (synthetic catalogs, offscreen QML
windows). `host`-labeled tests (`assembler_host`, `packagereader_host`) run
against the real system and are excluded from the gate. Transaction tests
use an injected `PkClient` boundary — they verify dispatch and state
transitions, not PackageKit daemon behavior.

## Screenshots (offscreen renderer)

The screenshot tool builds the real catalog first, so shots show the
device's actual software:

    ./build/bin/sctake-screenshot /tmp/shots
    SC_SCREENSHOT_SCALE=2 ./build/bin/sctake-screenshot /tmp/shots   # 4K @ 2x

## Diagnostics (opt-in)

- `SC_FOCUS_DEBUG=1` — key/focus diagnostics on stderr (SCFOCUS key log,
  SCFOCUS3 focus transitions, SCSTORE store-signal trace, SCLOG QML console
  output). Qt's categorized logging is suppressed by this host's logging
  rules, so diagnostics are routed through fprintf.
- `SCPERF` — one line per completed catalog build (build ms, identity
  count); warm builds complete in ~12 s for ~7.7k identities.

## Architecture

```
catalog assembly (one build at a time, coalesced)
  ├─ PackageKitReader           (async installed + not-installed package IDs)
  ├─ AppStream pool load        (local metadata, network-free)
  ├─ packagereader              (installed Flatpak refs/remotes)
  └─ packageresolver            (AppStream/package claims → identities)
        │  single-state swap, diffed into change records
        ▼
CatalogStore (owns identities; emits change records only)
        ▼
CatalogModel / CatalogFilterModel (sole QAIM-notification caller;
        count Q_PROPERTY for QML empty-state bindings)
        ▼
QML shell (7 sections, identity-anchored focus)
        ▼
CatalogIconProvider (image://catalog/<id>: AppStream cached icon file
  → theme icon → empty image; letter tile stays in the card)
```

Key contracts (binding, from docs/M1_PLAN.md review):

- **D1** — canonical metadata is resolved independently of installation
  state. PackageKit package candidates enrich known package artifacts, but
  do not create catalog identities; the fourth package-ID field remains
  opaque transaction data, not source provenance.
- **D2** — focus follows identity; on removal the nearest surviving row in
  the section, then the section default; background refreshes never steal
  focus (docs/FOCUS_GRAPH.md).
- **D3 → M3** — M0–M2 were strictly read-only; M3 lifts the restriction
  deliberately, channeling every transaction through PackageKit/libflatpak.
  Forbidden APIs remain enumerated in M1_PLAN.md §5.1.

Visibility policy: Home and Discover list identities that are
AppStream-covered or have a Flatpak artifact; weak rpm-only package
identities (kernels, fonts, libraries) appear under Installed only.

More detail in `docs/`: milestone plans and acceptance reports
(M1–M3), `FOCUS_GRAPH.md` (navigation contracts), `M3_REPORT.md`
(transaction architecture and its tested/untested boundary).

## Alpha limitations

- ODRS review **submission** is deferred; ratings/reviews are read-only.
- Transaction tests verify the injected client boundary, not the PackageKit
  daemon; live behavior depends on each host's PackageKit policy, offline
  update configuration, and remotes.
- Some flows have automated navigation/layout coverage but limited
  live-verification inside a real Plasma Bigscreen session.
- Featured/ODRS data needs network on first run; offline behavior is
  cache-based with deterministic local fallbacks.

## License

GPL-3.0-or-later. Discover and plasma-bigscreen sources were used as
reference only, never copied.
