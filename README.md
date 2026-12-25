<a href="https://github.com/nasmcdermott/bigscreen-software-center/releases">
  <img src="data/artwork/bigscreen-discover-logo.png" alt="Bigscreen Discover" width="66%">
</a>
<small>

Not affiliated with the KDE team.</small>

A TV / remote-first software center for Linux running KDE Plasma Bigscreen.
Backends match KDE desktop Discover's coverage: native packages and sources
through PackageKit, Flatpak state/remotes/transactions through libflatpak,
Snap state/transactions through snapd-qt, firmware updates through libfwupd
(fwupd 2.x async API), plus KF6 KNewStuff for community content.

**Status: alpha.** Core browsing, navigation, and transactions work end to
end on a real Fedora system; the edges (review submission, offline-update
paths on every host, Bigscreen-runtime polish) are still being hardened.
See [Limitations](#alpha-limitations).

![Home](softwarecenter-home-1080p.png)

## What it does

- **Real catalog, no fake data.** Native update eligibility comes from
  PackageKit's bounded update query — PackageKit/libsolv, not the UI, is
  authoritative. Installed and available native package state comes from
  PackageKit `resolve()` over exactly the package names AppStream claims —
  Discover's approach. Full installed-package enumeration is deliberately
  never used: one D-Bus signal per package floods the client and the bus
  broker disconnects it, after which every PackageKit call in the process
  fails. Installed Flatpak apps (system + user) and AppStream metadata are
  resolved into one canonical identity list. Candidate data enriches known
  artifacts without defining app identity. Available Snap Store listings are
  fetched by the Snap Store model on the Discover page, not serially during
  catalog load.
- **Transactions through the platform, never around it.** Native package
  install, update, remove and repository operations go through PackageKit;
  Flatpak operations go through `FlatpakTransaction`/libflatpak. No raw
  package-manager shell-outs or app-owned privileged helpers.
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
- **Updates & Sources.** Native update eligibility comes from PackageKit;
  Flatpak update eligibility comes from libflatpak; snap updates come from
  snapd's refreshable set. Snap Store featured content and search appear
  inside the Discover page with the same stable snap:<name> identities; firmware updates
  come from fwupd and apply per device — never as fake app rows. Sources
  shows PackageKit repositories and Flatpak remotes with backend-reported
  enabled state.
- **Community content.** KF6 KNewStuff browses wallpapers, icon themes,
  cursor themes, and color schemes through an allowlisted set of installed
  KNewStuff configs. Result details and each download variant are selectable
  with the remote; KNewStuff owns downloads and installation.
- **Details & reviews.** Icons, summaries, descriptions, licenses,
  homepages, per-source origins, and ODRS ratings/reviews (read-only;
  submission is deferred).

## Controls

| Key / input | Action |
|---|---|
| Arrows / d-pad | Move focus; rails scroll one card at a time |
| Return / Enter | Open the focused app / activate |
| Back (Escape) | Dialog → detail → page → rail → quit |

## Install & updates

No manual downloads needed: enable your package repository once (a safe,
one-time step that only registers a download source for this app and its
updates), and afterwards normal system updates bring new versions
automatically.

```bash
# Fedora / RHEL (RPM)
sudo dnf copr enable nasmcdermott/bigscreen-software-center
sudo dnf install bigscreen-software-center

# Debian / Ubuntu (APT, amd64)
sudo curl -fsSL https://nasmcdermott.github.io/packages/apt/KEY.gpg \
  -o /usr/share/keyrings/nasmcdermott.gpg
echo "deb [signed-by=/usr/share/keyrings/nasmcdermott.gpg] https://nasmcdermott.github.io/packages/apt stable main" \
  | sudo tee /etc/apt/sources.list.d/nasmcdermott.list >/dev/null
sudo apt update
sudo apt install bigscreen-software-center
```

RPMs are built automatically from this repository's tagged releases by
[Fedora Copr](https://copr.fedorainfracloud.org/coprs/nasmcdermott/).
Debian/Ubuntu packages are built from `master` in a Debian 13 container
and published to the
[nasmcdermott packages repository](https://github.com/nasmcdermott/packages)
(the APT repository itself lives at
`https://nasmcdermott.github.io/packages/apt/`).

## Build

Requires: Qt 6 (Core/Gui/Quick/QuickTest/Concurrent/DBus/Network), ECM 6.13+,
Kirigami 6, the `org.kde.bigscreen` QML module from plasma-bigscreen,
KF6 KNewStuff 6.9+, AppStreamQt 1.0, packagekitqt6 1.1, snapd-qt, fwupd 2.x,
and the development headers of flatpak.

Build and host tests have been verified on Fedora 45 (Qt 6.12, KF 6.33,
plasma-bigscreen 6.8.4, PackageKit, Flatpak 1.18, AppStream 1.1). Native
backend behavior on other distributions depends on their PackageKit backend
and has not been host-verified here.

    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build

## Run

    ./build/bin/softwarecenter            # standalone (also on plain desktop)

or launch from the Bigscreen launcher via the `.desktop` entry in `data/`.

## Tests

    ctest --test-dir build --output-on-failure     # gating suite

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
catalog assembly (one build at a time, coalesced, deadline-bounded)
  ├─ PackageKitReader           (bounded update query + AppStream-claim resolve)
  ├─ AppStream pool load        (installed AppStream metadata)
  ├─ packagereader              (Flatpak refs, update candidates and remotes)
  └─ packageresolver            (AppStream/package claims → identities)
        │  single-state swap, diffed into change records
        ▼
CatalogStore (owns identities; emits change records only)
        ▼
CatalogModel / CatalogFilterModel (sole QAIM-notification caller;
        count Q_PROPERTY for QML empty-state bindings)
        ▼
QML shell (8 sections, identity-anchored focus)
        ├─ SnapStoreModel (snapd featured/search; stable snap:<name> identity)
        │    └─ Discover page: Snap Store grid under the shared search
        └─ KF6 KNewStuff Engine + ItemsModel
             └─ allowlisted community content with remote-selectable downloads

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
AppStream-covered or have a Flatpak or Snap artifact. Native packages with
no AppStream coverage (kernels, fonts, libraries) do not form catalog
identities — listing them would require the full installed-package
enumeration that D-Bus brokers disconnect busy hosts from; installed state
comes from resolve markers over AppStream-claimed names only.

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
- Snap and fwupd backends follow the same tested injected-boundary pattern;
  the Snap Store search path was live-checked against the host store, while
  installed-snap transaction behavior still depends on host state. Firmware
  behavior needs hardware with fwupd updates and is not host-verified here.
- KNewStuff content depends on installed `.knsrc` configs and the configured
  community providers. The UI intentionally allowlists wallpapers, icons,
  cursors, and color schemes; other KNewStuff categories are not exposed.
  Live downloads depend on provider availability and have not been verified
  against every provider.

## License

GPL-3.0-or-later. Discover and plasma-bigscreen sources were used as
reference only, never copied.
