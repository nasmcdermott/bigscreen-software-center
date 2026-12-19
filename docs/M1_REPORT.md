# M1 Acceptance Report

Real catalog data milestone. Each criterion of the M1_PLAN.md §10 gate is
listed with its evidence (test name / executed verification). All gating
suites pass: **11/11** (9 gate suites incl. `refresh` and `edgecases`, plus
2 `host`-labeled integration suites). Screenshots: 5 sections × 1080p and
4K@2× (`SC_SCREENSHOT_SCALE=2`, now with real device-pixel-ratio scaling —
the tool previously only renamed the file). Real-session launch verified
under `plasma-bigscreen-wayland`: 10 s alive, empty log, clean shutdown.

## §10 gate, criterion by criterion

1. **One identity can contain multiple RPM and Flatpak artifacts.**
   `Artifact` list per `AppIdentity`; rpm/flatpak merge covered by
   `tst_resolver::flatpakRefMergesWithRpmArtifact` and `multiArchProducesDistinctArtifacts`;
   fixture merge verified visually (Firefox/Kdenlive single cards).
2. **One artifact can contain multiple installation instances.**
   Separate `Installation` entities keyed by `artifactKey`;
   `tst_resolver` multi-scope cases; role coverage in `tst_catalog`
   (`InstallationsSubModel`).
3. **Installed and available versions remain independently represented.**
   `Installation.installedVersion` vs artifact `Version` candidates;
   `tst_resolver::releaseCandidateProducesUpdateOnlyWhenNewer`;
   `hasUpdate()` compares EVR via `compareVersions` (rpmvercmp-style, own
   implementation).
4. **Ambiguous package mappings never silently merge identities.**
   `tst_resolver::onePackageManyComponentsIsAmbiguousWeak`,
   `ambiguityNeverMerges`; `ambiguousCandidates` audit trail; claim priority
   pkgname > desktop-id > binary.
5. **Disabling a source does not hide an otherwise installed application.**
   Source filter drops only availability/source rows, never installed
   identities — `tst_catalog` source-filter merge test + visibility-policy
   tests (weak pkg identities stay in Installed).
6. **Identity-level filtering works without fragmenting listings.**
   Filter predicates operate on identity rows only; `sourceId` filter keeps
   the identity in one row (`tst_catalog`), debounced search
   (`QTRY`-tested), section-context `presentationStatus` per §6.4.
7. **Refreshes preserve focus according to the accepted fallback rules (D2).**
   `tst_refresh`: focused-row removal → nearest surviving row (list AND
   grid), removal above focused row → focus stays (identity-keyed), only-row
   removal → section default, dialog-deferral case → graceful close +
   re-anchor; no-op swap → zero notifications (`tst_edgecases`,
   `rebuildWithSameDataIsNoOp`).
8. **Pool/backend failures preserve the last known good catalog.**
   `tst_edgecases::assemblerFailureKeepsLastGoodAndRecovers`,
   `firstEverFailureLeavesStoreEmpty` (empty-with-error); assembler swaps
   only on `result.ok`.
9. **The existing five-section shell still works without regressions.**
   `tst_navigation` + `tst_layout` pass unchanged in contract; Sources page
   upgraded to real state (deduped repo ids, metadata-cached badges);
   screenshots verified at both scales.
10. **No transaction, repository mutation, privileged operation, or metadata
    refresh has been introduced.**
    The §5.1 forbidden-API table is enforced by absence: no
    `update_appstream_sync*`/`fetch_remote_metadata*`, no remote
    add/modify/delete, no `rpmtsRun` install/erase, no Polkit. rpmdb opens
    with `O_RDONLY`. Network-freedom of the pool load was proven in task 4
    with an LD_PRELOAD `connect()` hook (zero IPv4/IPv6 connections during
    pool load, 6925 components). Flatpak remote state reads local config
    only; rpm-md reads only `/var/cache/dnf` + `/var/cache/libdnf5`
    (including `.zck` via zchunk-libs, feature-detected at configure time).

## Real-host verification (this machine, Fedora 45)

- 3796 installed RPM packages, 66 installed Flatpak refs, 5 remotes
- 306,300 rpm-md candidates from 15+ cached repos (zchunk primaries decode
  the 191 MB Fedora primary; dnf5 hashed filenames supported)
- 7,674 identities (strong/weak/metadata-only mix), 435 with update offers,
  ~10 s single-threaded cold build
- Sources page lists real repos alphabetically with metadata-cached state

## Known limits (not gate items)

- No GUI refresh trigger exists (by design, D3): the assembler runs at
  startup; wiring an explicit "check" action is M2 scope together with
  transactions.
- rpm repo base URLs are not recoverable from the cache (dnf5 cache carries
  no metalink) — Sources shows repo ids without URLs for RPM repos.
- Update `updateKind` is conservative `Stable`; security tagging awaits
  release-urgency metadata (plan §3).

## Verdict (user review, 2026-12-16)

**PASS.** User-verified in the live Bigscreen session after post-review
fixes: Home rail Up/Down (`rowColumn.index` was undefined → navigate()
computed NaN), ListRow focus rings (Bigscreen delegates draw no focus
indication on keyboard focus), Check-for-updates button reachability
(Up past the first list row), CardRow horizontal scrolling (removed
nonexistent `Flickable.ensureVisible`), and diagnostics logging.

M1.1 (source enable/disable) was built, CLI-verified end-to-end
(polkit auth_admin_keep caching confirmed) and then **parked at user
request** — see docs/M1.1_PARKED.md. It is not part of the M1 gate.
