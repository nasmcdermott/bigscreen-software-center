# M1 Architecture & Implementation Plan — Real Catalog Data (rev 2)

Status: PROPOSED — awaiting review. Document only; no code is written under
it until explicitly authorized, task by task.

Rev 2 incorporates the M1 plan review verdict as binding: D1 and D2 are
corrected to the accepted decisions (not re-opened), D3 is recorded as
authorized with its restrictions, the entity model is corrected to separate
Artifact / Installation / Version / AppIdentity, model-notification ownership
is defined, and every API claim is labeled verified or unverified with its
evidence.

---

## 1. Scope

**In scope (M1):** read-only catalog (available applications, installed
state, updates) presented through the unchanged five-section M0 shell;
identity resolution; AppStream↔package mapping; identity-centric model
restructure; incremental update + focus contract; missing/stale/contradictory
metadata handling.

**Out of scope (unchanged, binding):** no install/update/remove transactions
(M2+; detail-dialog action buttons stay disabled); no privileged operations,
no Polkit; no repo/remote/package-manager configuration changes; no metadata
refresh or download initiation; no AI runtime; no GPL source copying
(reference-only reading of Discover/plasma-bigscreen; all new code original,
GPL-3.0-or-later). Sources page stays read-only.

---

## 2. Binding decisions (from review — not re-presented)

### D1 — Canonical metadata (corrected)
- One deterministic canonical presentation per AppIdentity.
- Canonical identity metadata (name, summary, icon, categories) is resolved
  **independently of installation state**. Installing or removing an artifact
  never changes the identity's presentation.
- RPM and Flatpak metadata remain attached to their respective artifacts.
- The details view exposes meaningful artifact-specific differences
  (version, source, kind, scope).
- Documented fallbacks apply when canonical metadata is unavailable.
- **No** fixed global Fedora/RPM Fusion/Flathub priority. **No**
  installed-artifact-first rule.

Canonical-metadata resolution rule (the deterministic policy D1 requires):
when multiple artifacts carry AppStream-backed metadata for one identity, the
canonical fields are taken from the artifact whose component has the
**highest metadata quality in this fixed, documented order**: (1) a component
with localized summary + icon + categories over (2) one missing any of
those; ties broken by lexicographically smallest artifact id — a pure
function of metadata content, not of installation state or source origin.
When no artifact has AppStream metadata, the weak-identity fallbacks from §7
apply. Artifacts keep their own metadata verbatim for the details view.

### D2 — Focus anchoring (corrected)
1. Preserve focus on the same AppIdentity if it remains visible and
   focusable.
2. Otherwise select the **nearest surviving focusable item in the same
   section** (nearest in the page's own ordering; without relying on stale
   model indexes — pages track the focused **identity id** and a
   stable-keyed navigation helper, never raw indices held across mutations).
3. If no suitable item survives, use the section's default focus target.
4. **Background refreshes must never steal focus.** Rules 1–3 run only when
   the identity the user is focused on actually changed; metadata-only
   updates (`dataChanged`) never move focus at all.

`identityChanged` signals alone do not implement this. The contract is
§6.2's change-record stream plus per-page `focusIdentity` handling described
in §6.5.

### D3 — Read-only system queries (authorized, with restrictions)

Authorized: inspecting existing system state —
- read installed RPM package names and versions;
- read locally available repository metadata (already-cached rpm-md files);
- enumerate installed Flatpak installations, remotes, refs, branches,
  versions;
- read source/repository configuration and status **for display**.

Not authorized: installing/updating/removing/uninstalling/deploying
anything; refreshing repository metadata or initiating downloads; modifying
remotes, repositories, package-manager configuration, or any system state;
privileged operations or Polkit authorization.

**Read-only ≠ every metadata operation is read-only.** The implementation is
bound to the explicit API boundary in §5.1 (per-verb allow/deny lists). Any
API that refreshes, synchronizes, fetches, or mutates as a side effect is
forbidden even though its owner library is otherwise read-only.

---

## 3. Entity model (corrected — rev 1's VersionState is removed)

```cpp
// src/catalog/catalogtypes.h  — final relationships, fixed before any
// store code is written (review §6, task 1 adjustment).

enum class ArtifactKind { Rpm, Flatpak };
enum class Scope { System, User };            // Flatpak installation scope

// A package/ref candidate. One identity may hold many.
struct Artifact {
    QString id;                // canonical within this model, composed below
    ArtifactKind kind;
    // RPM part
    QString pkgName;           // RPM package name
    QString arch;              // RPM architecture (x86_64, noarch, ...)
    QString repoId;            // repository providing the *candidate*
    // Flatpak part
    QString ref;               // full FlatpakRefText (app/a.b.C/x/y)
    QString branch;            // Flatpak branch (stable, beta) — typed field,
                               // never reused for RPM repository suites
    // A distinct field set per kind (RPM: pkgName/arch/repoId; Flatpak:
    // ref/branch/remote) — no conflated "branch" across kinds.
    QString remote;            // Flatpak remote id
    QVector<Version> versions; // available candidates, see below
};

// A particular installed instance of an artifact. One artifact may have
// several installations (e.g. Flatpak system + user scope).
struct Installation {
    ArtifactKind kind;
    QString artifactKey;       // matches Artifact::id
    Scope scope;               // Flatpak: system/user; RPM: system
    QString installedVersion;
};

// Available-version information of a specific artifact from a specific
// source. Separated from Installation; both are lists.
struct Version {
    QString version;
    QString sourceId;          // repo/remote that provides it
    UpdateKind updateKind;     // None, Stable, Security (security from
                               // AppStream release urgency / repo tagging;
                               // conservative default: Stable)
};

struct AppIdentity {
    QString id;                // strong: AppStream component id
                               // weak:   "pkg:<name>" — never fuzzy-merged
    IdentityQuality quality;   // Strong | Weak | Ambiguous
    QString name, summary;     // canonical per D1
    QString iconText, iconColor;
    QStringList categories;
    bool appstreamCovered;
    QVector<Artifact> artifacts;
    QVector<Installation> installations;
};
```

Key properties:
- `installedVersion` no longer exists as an artifact field; installs live in
  `Installation` instances (review §3A). One identity with RPM v148.0 and
  Flatpak v148.0.2, or a Flatpak app installed system-wide *and* per-user,
  is represented without collapsing.
- RPM artifact identity is the tuple `(pkgName, arch, repoId)` — `rpm:`
  + name alone is not unique (review §3B). `Artifact::id` composition:
  `rpm:<pkgName>:<arch>:<repoId>` and `flatpak:<remote>:<ref>`.
- Identity-level derived facts (for filters and the `status` role) are
  computed functions over these lists — `anyInstallation()`,
  `hasUpdate()`, `inSource(id)` — never stored per artifact.

## 4. Data sources and their responsibilities (review §3C)

AppStream metadata and package inventory are **different responsibilities**:

| Question | Source | Verified available locally? |
|---|---|---|
| Canonical app metadata, ids, provided desktop files, releases for covered components | AppStream pool (`/usr/share/swcatalog/xml/*.xml.gz` from appstream-data, fedora-appstream-metadata, rpmfusion-*-appstream-data — verified present) | yes |
| Installed RPM names+versions | rpmdb (`/var/lib/rpm/rpmdb.sqlite`, verified present) via librpm | yes |
| Available RPM candidates + versions | **locally cached rpm-md metadata** — `/var/cache/libdnf5/<repo>/repodata/primary.xml.gz` (verified: 48 repo cache dirs with primary.xml.gz + repomd.xml present). Parsed read-only; **never** triggers refresh. | yes, but freshness varies per repo (see §7) |
| Installed Flatpak refs/branches/versions/scopes | libflatpak installation queries | yes |

- **"Not found in AppStream" ≠ "not available"** (binding): AppStream covers
  only components packaged in the swcatalog XMLs. An RPM with no component is
  still a weak identity with availability from rpm-md cache.
- An identity's *available* version set = union of rpm-md candidate versions
  and AppStream release versions (for covered components), each attributed to
  its source. Update detection = a candidate strictly newer than the
  highest installed version of that artifact, version-compared per-kind
  (rpmvercmp for RPM; Flatpak version compare).
- rpm-md cache staleness: each repo's `repomd.xml` carries a timestamp;
  SourceModel exposes "metadata from <date>" per source. A repo with no
  cached metadata contributes no candidates (availability unknown, not
  negative — details view says "repository metadata not cached").

## 5. Backend services — API boundary and evidence

### 5.1 Explicit API boundary (D3 enforcement)

| Library | Allowed (read-only) | Forbidden (mutating/refresh/privileged) |
|---|---|---|
| librpm | `rpmReadConfigFiles` (read), read-only transaction set `rpmtsOpenDB`/`rpmdbNextIterator`, header queries | anything that writes rpmdb; `rpmtsRun` with install/erase elements; importkeys |
| libflatpak | `flatpak_installation_new_system/new_user`, `list_installed_refs`, `list_installed_refs_by_kind`, `get_installed_ref`, `list_remotes`, `flatpak_remote_get_*` (local config), ref/version accessors | `update_appstream_sync*` (metadata download), `fetch_remote_metadata*`, `update*`, `install*`, `uninstall*`, `launch`, `remote_add/modify/delete`, anything requiring Polkit |
| AppStreamQt | pool load from installed swcatalog files, component queries | none known that mutate; pool load side effects pinned in §8 |
| rpm-md cache | read `repomd.xml`, `primary.xml.gz` from `/var/cache/libdnf5`/`/var/cache/dnf` | invoke dnf/dnf5/libdnf5 to download or refresh anything |

### 5.2 Evidence status of API claims (review §5)

| Claim | Status | Evidence |
|---|---|---|
| `AppStream::Pool::loadAsync()` + `loadFinished(bool)` + `lastError()` exist in installed AppStreamQt 1.1.3 | **verified by API surface** | discover (same libAppStreamQt.so.3) calls `m_pool->loadAsync()` and connects `Pool::loadFinished` (AppStreamConcurrentPool.cpp:18,23); upstream docs confirm `as_pool_load_async` |
| Pool load reads local swcatalog files | **verified by upstream docs** ("load from all possible data sources, preferring caches") — first-run cache building under the user's cache dir is a known pool behavior; **to be pinned empirically in task 4** (verify no network access: run under `strace -e connect` gate before acceptance) | freedesktop AppStream docs |
| `componentsByProvided(Provided::Kind, item)` and `componentsByBundleId(Bundle::KindPackage, name, …)` map package names → components | **verified by API surface**; matching semantics (1-1/1-many/many-1) are task-4 test subjects, not assumptions | discover PackageKitBackend.cpp:586,624 uses both against the same library |
| AppStream provides available RPM versions | **corrected**: only for covered components' releases; full inventory comes from rpm-md cache (§4) | review §3C |
| `flatpak_installation_list_installed_refs` / `list_remotes` are local-only, no metadata refresh | **verified by upstream API docs** — pure local enumeration; refresh APIs are separate (`update_appstream_sync`) and forbidden | flatpak docs (docs.flatpak.org libflatpak-api-reference) |
| rpmdb reads safe from app thread | **partially verified**: rpmdb.sqlite present and world-readable; librpm opens read-only with shared locks. Threading strategy: dedicated worker thread only; DB-open failure or busy → error state, last-good catalog preserved. **Host test in task 3 proves read during no-dnf-activity**; concurrent-writer behavior is documented as "retry once, then last-good" rather than assumed safe | local file present; librpm locking docs |
| rpm-md cache parseable read-only | **verified present locally** (48 repodata dirs); parse strategy: gzip + minimal primary.xml field extraction (name, arch, version, release, repo) on the worker thread | local inspection |

**Readiness prerequisites (not yet installed — installing -devel packages is
a system modification requiring its own authorization at implementation
time):** `appstream-qt-devel`, `appstream-devel`, `flatpak-devel`,
`rpm-devel` (all confirmed available from Fedora 45 repos). Until installed,
"verified by API surface" claims rest on the shared library usage cited
above and must be re-checked against the actual headers during task 1's
build setup.

## 6. Store, model, and update contract (review §4)

### 6.1 Ownership separation
- `CatalogStore` (plain QObject, **not** a QAbstractItemModel) owns the
  identity map and emits **change records**: `identityAdded(id)`,
  `identityRemoved(id)`, `identityChanged(id)` (metadata/fields),
  `identityArtifactsChanged(id)`, `identityInstallationsChanged(id)`,
  `catalogReloaded()` (full replacement only).
- `CatalogModel` (QAbstractListModel) is the **only** caller of
  `beginInsertRows/endInsertRows/dataChanged/beginRemoveRows`. It translates
  store change records into legal QAIM notifications. Store never touches
  QAIM APIs (rev 1 blurred this — corrected).

### 6.2 Stable identity and stable object ownership across updates
- Identity, artifact, and installation objects are keyed by stable ids; a
  refresh mutates field values of existing entries rather than
  destroying/recreating them. Only genuinely added/removed identities
  produce add/remove records.
- The **ArtifactsSubModel** (one per identity row) is created lazily on
  first access, owned by `CatalogModel`, cached in the row, and **updated
  in place** (dataChanged within it) when artifacts/installations change.
  It is never recreated on parent-row changes; its lifetime spans row
  updates and it is deleted only when its identity row is removed (dialog
  holds a QPointer).
- Structural-change deferral: while a details dialog is open, changes are
  applied immediately **except** removals of the dialog's own identity (or
  its artifacts), which are queued until dialog close. Metadata/version
  dataChanged flows through — the dialog shows live updates.

### 6.3 Role compatibility contract (review §4, "existing roles")
- Unchanged semantics: `name`, `summary`, `iconText`, `iconColor`,
  `sourceOrigin`, `status` *within one identity* stays "canonical
  presentation state of the identity", now derived per §6.4.
- **Semantic change, documented and applied to consumers:** `status` was
  per-artifact-row in M0; in M1 it is identity-level (`UpdateAvailable` >
  `IsInstalled` > `Available` > `Unknown`). QML consumers (AppCard,
  ListRow, detail dialog) are updated; `tst_catalog` gains cases pinning
  the derived-status matrix. The submodel exposes the per-artifact statuses
  the details view needs.
- New roles added, none removed: `identityId`, `identityQuality`,
  `appstreamCovered`, `artifacts` (submodel), `installations` (submodel),
  `updateKinds`, `canonicalSourceLabel`.

### 6.4 Section-specific presentation (review §4)
One identity appears in several sections; a single global `status` role
cannot serve all. **`CatalogFilterModel` (one instance per section, as
today) gains a `presentationStatus` role** computed from identity state +
its own `section` context (`Installed` ⇒ installed-and-update-aware; etc.).
Delegates bind `model.presentationStatus` instead of re-deriving from
`status`; `status` stays identity-canonical.

### 6.5 Focus under refresh (D2 implementation)
- Pages keep `focusIdentity` (id, not index). On structural store records
  affecting the visible section: still present ⇒ no action; removed ⇒ pick
  nearest surviving identity in the section's current ordering via the
  filter model (identity-keyed, not index-keyed); nothing suitable ⇒
  section default focus target.
- Metadata-only changes never move focus (rule 4).
- Search stays debounced (250 ms); filter changes keep the search field
  focused (already true).

### 6.6 Source removal persistence (review §4)
An identity remains listed whenever it **has any installation** (regardless
of source availability) **or** any available artifact from a still-visible
source. Losing a repo/remote: available-artifact entries for that source
drop out; installed artifacts never drop; if a source filter would leave an
identity with only installed artifacts, the identity stays visible with its
installed state. `tst_catalog` case: disable Flathub fixture ⇒ Firefox
stays (RPM installed + Fedora artifact available).

### 6.7 Refresh policy (defined)
- **Triggers:** initial shell startup (first catalog build); the Updates
  page "Check for updates" action (fixture in M0, real in M1); post-M2
  transactions (future). **No** timer-based or window-focus-based refresh.
- **Concurrency:** at most one build in flight; new requests coalesce into
  the running one (a dirty flag triggers a follow-up build only if the
  first finished).
- **Failure:** any backend failure preserves the last good catalog in full;
  `SectionState.error` surfaces the failure with retry; nothing partial is
  applied (assembler builds a complete candidate store state, then a
  single-state swap diffed into change records).
- **Ordering:** builds run on one worker thread; store mutations happen on
  the GUI thread via queued change records (QAIM notification legality).

## 7. Missing / stale / contradictory metadata (per D1)

| Case | Handling |
|---|---|
| No AppStream component (weak identity) | name = pkg name / ref; summary = "No description available"; generic icon; "system package" chip; `appstreamCovered=false` |
| Installed newer than every candidate | no update offered; details notes "newer than repository metadata" |
| rpm-md cache missing for a repo | that repo contributes no candidates; availability unknown (≠ unavailable); Sources page shows "metadata not cached" |
| Contradictory artifact metadata | artifacts keep their own values; canonical fields resolved by the D1 content-quality rule; details view shows per-artifact differences |
| Pool load failure | last-good catalog preserved; error state + retry; on first-ever load failure ⇒ empty-with-error state |
| Ambiguous mapping | §8 matrix — no silent merge |

## 8. Package↔component resolution (review §3D)

Resolver output contract — every outcome is explicit:

| Situation | Outcome |
|---|---|
| 1 package ↔ 1 component | strong identity (component id) |
| 1 package ↔ multiple components | identity stays **weak** (`pkg:`), `quality=Ambiguous`, ambiguity recorded (component ids listed); **no merge**; details lists candidate components |
| multiple packages ↔ 1 component (e.g. `vlc` + `vlc-core` both providing the app) | one strong identity; packages become separate artifacts under it (desktop-file provider is the primary artifact; others are artifacts of the identity) |
| component with no package mapping | metadata-only identity, `available=true` with AppStream release version, no installable artifact; details shows "no package mapping found"; **not** counted as weak package identity |
| package with no component | weak identity `pkg:<name>` with rpm-md availability |

"Strong" means the relationship is established (component provides this
desktop file or binary **and** the component is not already matched to a
different package with higher claim priority — e.g. an exact
desktop-file-id match beats a binary-name match). Ambiguity never resolves
by order-of-return.

## 9. Task breakdown (corrected order)

| # | Task | Gate |
|---|---|---|
| 1 | Final entity types (§3) + store skeleton + change-record contract; **entity relationships fixed here, no retrofit later**; install -devel prerequisites (separate authorization) | types compile; store unit tests green; shell untouched |
| 2 | CatalogModel v2 + ArtifactsSubModel/InstallationsSubModel + presentationStatus; role-contract migration of QML consumers | existing 3 suites green + new derived-status matrix tests |
| 3 | PackageStateSource: librpm installed-set reads (worker thread) + libflatpak enumeration; **host integration tests, separate ctest label `host`**, tolerant/skippable, not gating the unit suite | unit mocks green everywhere; host label passes locally |
| 4 | AppStream pool wrapper + resolver + assembler; **proven against real metadata** incl. ambiguous and missing cases (not just Firefox/KDE); strace gate on pool load | resolver matrix §8 tests green on real local metadata |
| 5 | rpm-md cache reader (available candidates) + filter v2 (identity predicates, source filter, debounced search) | "Flathub-only keeps identity merged"; weak/strong/ambiguous availability tests |
| 6 | Incremental refresh + focus anchoring (§6.5) + stable-object ownership | focus-under-mutation tests; dialog-deferral tests |
| 7 | Metadata edge cases + error/last-good paths | §7 table cases as tests |
| 8 | Sources page real state; screenshots both scales; real-session launch | full ctest + visual pass |
| 9 | FOCUS_GRAPH/README/docs refresh + final report | — |

## 10. M1 acceptance gate (from review, verbatim requirements)

1. One identity can contain multiple RPM and Flatpak artifacts.
2. One artifact can contain multiple installation instances.
3. Installed and available versions remain independently represented.
4. Ambiguous package mappings never silently merge identities.
5. Disabling a source does not hide an otherwise installed application.
6. Identity-level filtering works without fragmenting listings.
7. Refreshes preserve focus according to the accepted fallback rules.
8. Pool/backend failures preserve the last known good catalog.
9. The existing five-section shell still works without regressions.
10. No transaction, repository mutation, privileged operation, or metadata
    refresh has been introduced.

## 11. Open items for the reviewer

None reopen decided matters. The single new point to confirm at review:
**available-RPM-version source = locally cached rpm-md primary.xml parsing**
(§4) — chosen because D3 forbids refreshes and AppStream is not a complete
inventory; if the reviewer prefers a different source, task 5 changes but
nothing upstream.
