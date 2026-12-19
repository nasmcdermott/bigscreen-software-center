# M3 Acceptance Report — Transactions + Discover parity

Scope: `docs/M3_PLAN.md` — real RPM and Flatpak transactions, update and
application-detail flows, ODRS reviews, and Discover-grid virtualization.
M3 explicitly lifts the earlier no-transaction restriction; package operations
use PackageKitQt and libflatpak rather than application-owned privileged
install helpers.

## What was built

- **PackageKit transactions (`PkClient`)**: cache refresh and update discovery;
  update, install, and remove by PackageKit package ID; serialized transaction
  state, progress, status, errors, and offline-update/reboot state. Removal
  resolves RPM names to canonical installed PackageKit IDs before dispatch.
  The update flow supports PackageKit's configured online/offline update path.
- **Flatpak transactions (`FlatpakBridge`)**: installed/remotes and update
  discovery via libflatpak, with install, update, and uninstall through
  `FlatpakTransaction`. Work runs on a worker thread and serializes operations;
  Flatpak changes do not go through PackageKit.
- **QML transaction state and update flow**: `TransactionStore` maps resolved
  package IDs and Flatpak refs to UI state, exposes progress/errors and update
  selection, and coordinates update checks and serialized Flatpak updates.
  Updates can be selected individually or applied as a set; successful
  transactions signal the catalog to refresh.
- **Install/remove/update actions and details**: application details show
  identity and metadata, reviews, and actions derived from installed/update
  state. RPM actions are dispatched through PackageKit; Flatpak actions through
  libflatpak. The shared detail route is reachable from catalog sections.
- **ODRS reviews**: review and rating retrieval is implemented in the reviews
  client and surfaced in app details; review submission remains deferred.
- **Discover grid virtualization**: the Discover results grid uses a virtualized
  grid rather than eagerly creating every card.
- **Home and Settings refinements**: Home follows the desktop-Discover
  shape — a featured-recommendation banner on top (cycled with Left/Right,
  Return opens the detail page) above a Featured rail and real category
  rails. Featured picks are synced from the same source desktop Discover's
  carousel uses (`https://autoconfig.kde.org/discover/featured-5.9.json`,
  fetched by `FeaturedModel` with a 24 h TTL cache in the app cache dir;
  offline serves the stale cache, no cache → local deterministic
  rich-metadata picks only). No popularity/rating data exists locally, so
  no "most popular" or "top rated" labels are shown. A remote-operable
  Settings page exposes a persisted interface scale (0.8–1.5) and reset.
  The scaled surface keeps layout and controls together.

## Verification

The final build and test commands were executed after the Home rail viewport
regression assertion was added:

```text
cmake --build build -j2
ctest --test-dir build -R '^(navigation|layout|uisettings)$' --output-on-failure
ctest --test-dir build --output-on-failure
```

Results:

- Build completed successfully.
- Focused navigation, layout, and UI-settings tests: **3/3 passed**.
- Full CTest suite: **16/16 passed** (including transactions, navigation,
  layout, refresh, ODRS, and UI-settings suites).
- Transaction tests use an injected `PkClient::TestOperations` boundary. They
  verify operation dispatch, canonical remove resolution/completion, and
  resolution failure without contacting the host PackageKit daemon.
- Manual live transaction checks recorded during implementation: IceCat
  removal completed; PPSSPP removal completed, and the PackageKit journal
  recorded removal of `ppsspp-sdl`, `ppsspp-libs`, `ppsspp-data`, `SDL2_ttf`,
  and `miniupnpc`. These were live host operations, not automated tests.

## Limitations

- Transaction tests are **not** a mock PackageKit D-Bus service and do not
  exercise PackageKit daemon behavior. They test the injected client boundary;
  successful test completion must not be read as D-Bus integration coverage.
- The new Home and Settings UI has automated navigation/layout and persistence
  coverage, but **was not live-verified in the Plasma Bigscreen runtime**.
- The build and tests do not establish that every host's PackageKit policy,
  offline-update configuration, remotes, or system-agent prompts will behave
  identically; those paths depend on the host services and configuration.
- ODRS review retrieval is covered by its automated suite; review submission
  is not implemented.
