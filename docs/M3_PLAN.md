# M3 Plan — Transactions + Discover parity

Scope (user directive, 2026-12-17): the app is a big-screen alternative to
Plasma Discover with the same features, gamepad/keyboard only. This lifts the
M0–M2 "no transactions / no network" rules as explicitly approved:

- install/update/remove apps are in scope (M3)
- network is approved for reviews (ODRS) and screenshots
- updates must follow Plasma Discover's desktop flow exactly
  (user: "no pseudo required" — passwordless updates)

## How Discover updates packages (source-verified)

`libdiscover/backends/PackageKitBackend/PackageKitUpdater.cpp`:

1. **Refresh**: `PackageKit::Daemon::refreshCache()` (polkit
   `system-sources-refresh`: `allow_active=yes` — passwordless) and
   `Daemon::getUpdates()` for the update list.
2. **Start**: a `TransactionFlagSimulate` transaction first to resolve the
   real dep closure / sizes (Discover's `PackageKitUpdater::start()`).
3. **Apply (`proceed()`)**: two paths:
   - `useOfflineUpdates()` (reads `/etc/PackageKit/PackageKit.conf`
     `UseOfflineUpdates`): `downloadPackages()` then
     `PackageKit::Daemon::global()->offline()->trigger(ActionReboot)` —
     updates are applied at next boot by `packagekit-offline-update.service`
     (polkit `trigger-offline-update`: `allow_active=yes` — passwordless).
     UI shows a "reboot to apply" state (`offline()->updateTriggered()`).
   - otherwise: `updatePackages(pkgs, TransactionFlagOnlyTrusted)` — signed
     repos never trip the auth; polkit `system-update`: `allow_active=yes` —
     **no password** for the active session.
4. Flatpak updates go through libflatpak `FlatpakTransaction` (Discover's
   FlatpakBackend), not PackageKit.

On this Fedora 45 host: `UseOfflineUpdates` is unset (commented defaults) and
`dnf5-offline-transaction.service` is disabled — so the live path is
`updatePackages(ONLY_TRUSTED)`, with the offline path implemented behind the
same API for hosts that configure it.

Polkit reality on the dev host (verified from
`/usr/share/polkit-1/actions/org.freedesktop.packagekit.policy`):

| Operation | Action | Active session |
|---|---|---|
| refresh cache | `system-sources-refresh` | passwordless |
| update packages | `system-update` | **passwordless** |
| trigger offline update | `trigger-offline-update` | passwordless |
| install packages | `package-install` | `auth_admin_keep` (password, like Discover) |
| remove packages | `package-remove` | `auth_admin_keep` (password, like Discover) |

## Availability (verified)

- `packagekitqt6` 1.1.4 + devel headers installed by the user
  (CMake target `PK::packagekitqt6`; `PackageKit::Daemon`, `Transaction`,
  `Offline` with the post-1.1.4 `trigger(Action)` API).
- `flatpak` 1.18.6 dev (pkg-config `flatpak`).
- `appstream-qt` 1.1.3 dev (metadata, screenshot URLs).
- ODRS reviews: no system library — small REST client in our code
  (Discover's ODRS integration is also a plain HTTP JSON client).

## Tasks

1. **M3.1 — Transactions core (C++)**
   - `src/transactions/pkclient.{h,cpp}` (new): PackageKitQt client.
     refreshCache / getUpdates / updatePackageIds (offline-aware, mirrors
     Discover's proceed() paths) / installPackageIds / removePackageIds /
     offline state; one transaction at a time; progress + error signals.
   - `src/transactions/flatpakbridge.{h,cpp}` (new): libflatpak
     install/update/uninstall via FlatpakTransaction; remote listing.
   - `src/transactions/transactionstore.{h,cpp}` (new): QML-exposed
     operation state (busy/progress/status/needsReboot), identity mapping.
   - `CMakeLists.txt`: find_package + link `PK::packagekitqt6`, `PkgConfig::FLATPAK`.
   - `src/main.cpp`: instantiate + context properties.
2. **M3.2 — Updates flow UI**: Updates page drives real refresh +
   getUpdates; per-row Update and Update All; progress rows; reboot banner
   when offline updates are triggered.
3. **M3.3 — Install/remove UI**: detail page actions by identity state
   (Install/Open/Update/Remove), polkit password prompt comes from the
   system agent (keyboard-navigable).
4. **M3.4 — Full app detail page**: `src/qml/pages/AppDetailPage.qml` (new)
   replaces the popup dialog: icon, summary, description, screenshots strip
   (network), metadata rows, action buttons, reviews section. Routing +
   Back contract in `AppShell.qml`; entry points from all five sections.
5. **M3.5 — Reviews**: `src/reviews/odrsclient.{h,cpp}` (new): ratings +
   review list per app, cached, offline-degrades. "Write review" deferred.
6. **M3.6 — Discover grid virtualization**: Flow → GridView (same file as
   the peer agent's OSK/search work — coordinate before touching).
7. **M3.7 — Docs + tests + report**: `docs/M3_REPORT.md`; transaction tests
   against a mock PackageKit service; detail-page navigation tests.

## Binding rules carried over

- D1/D2/D3 unchanged. No dnf repository modification, no raw rpm/dnf shell
  outs, no privileged helpers of our own — everything goes through
  PackageKit/libflatpak like Discover does.
- Gamepad/keyboard exclusively: every new UI element must be operable with
  arrows + Return + Back only.
