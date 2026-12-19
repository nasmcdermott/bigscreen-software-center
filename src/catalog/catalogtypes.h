/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

/*
    Final entity relationships (M1 plan §3 — fixed before any store code).

      AppIdentity   the canonical application identity joining related
                    artifacts (one listing per identity)
      Artifact      a package/ref candidate (RPM: name+arch+repo;
                    Flatpak: remote+ref+branch as typed fields)
      Installation  a particular installed instance of an artifact
                    (Flatpak may be installed in system AND user scope)
      Version       available-version information of an artifact from a
                    specific source

    Multiplicity rules (M1 acceptance 1-3):
      - one identity  -> many artifacts (RPM and/or Flatpak)
      - one artifact  -> many installations (scopes)
      - installed and available versions are independently represented
*/
namespace Catalog
{

enum class ArtifactKind { PackageKit, Rpm = PackageKit, Flatpak }; // Rpm alias retained for legacy fixtures.
enum class Scope { System, User };
enum class IdentityQuality { Strong, Weak, Ambiguous };
enum class UpdateKind { None, Stable, Security, Bugfix };

struct Version {
    QString version;
    QString sourceId; // repo/remote providing this candidate; empty when PackageKit omits it
    QString packageData; // opaque PackageKit package-ID data; never a source identifier
    UpdateKind updateKind = UpdateKind::None;

    bool operator==(const Version &o) const
    {
        return version == o.version && sourceId == o.sourceId
            && packageData == o.packageData && updateKind == o.updateKind;
    }
    bool operator!=(const Version &o) const { return !(*this == o); }
};

struct Artifact {
    QString id; // canonical: "package:<pkgName>:<arch>" |
                //           "flatpak:<remote>:<ref>"
    ArtifactKind kind = ArtifactKind::PackageKit;
    // PackageKit native-package fields. The artifact key is stable across
    // installed/available state and repository changes.
    QString pkgName;
    QString arch;
    QString repoId; // source/repository associated with this artifact
    // Flatpak fields are typed separately: a remote is not a package source suite.
    QString ref;    // full FlatpakRefText: app/a.b.C/x/y
    QString branch; // Flatpak branch (stable, beta, ...)
    QString remote; // Flatpak remote id

    QVector<Version> versions; // available candidates per source
    qint64 sizeBytes = 0;      // available artifact download size, 0 = unknown

    bool operator==(const Artifact &o) const
    {
        return id == o.id && kind == o.kind && pkgName == o.pkgName && arch == o.arch
            && repoId == o.repoId && ref == o.ref && branch == o.branch && remote == o.remote
            && versions == o.versions;
    }
    bool operator!=(const Artifact &o) const { return !(*this == o); }
};

struct Installation {
    ArtifactKind kind = ArtifactKind::PackageKit;
    QString artifactKey; // matches Artifact::id
    Scope scope = Scope::System;
    QString installedVersion;
    qint64 installedAt = 0; // epoch seconds, 0 = unknown (sorting falls back)
    qint64 sizeBytes = 0;   // installed size, 0 = unknown

    bool operator==(const Installation &o) const
    {
        return kind == o.kind && artifactKey == o.artifactKey && scope == o.scope
            && installedVersion == o.installedVersion && installedAt == o.installedAt
            && sizeBytes == o.sizeBytes;
    }
    bool operator!=(const Installation &o) const { return !(*this == o); }
};

struct AppIdentity {
    QString id; // strong: AppStream component id; weak: "pkg:<name>"
    IdentityQuality quality = IdentityQuality::Weak;
    QString name;
    QString summary;
    QString iconText;
    QString iconColor;
    QStringList categories;
    bool appstreamCovered = false;

    // M2 (task 1): richer identity metadata from the AppStream pool
    // (local state only — never a network source)
    QString description;
    QString projectLicense;
    QString homepageUrl;
    QStringList iconThemeNames;
    QStringList iconFilePaths;

    QVector<Artifact> artifacts;
    QVector<Installation> installations;
    // resolution audit trail (M1 plan §8): component ids that also claimed
    // this identity's package(s) — populated only when quality is Ambiguous
    QStringList ambiguousCandidates;

    // Available-only install sources (desktop-Discover parity): explicit
    // <pkgname> relationships from AppStream for an uninstalled component —
    // no system state references these yet. The rpm-md merge turns them
    // into real artifacts when a repo actually provides the package.
    QStringList availablePkgNames;

    // Identity-level derived facts — computed, never stored per artifact.
    bool hasInstallation() const { return !installations.isEmpty(); }
    bool hasUpdate() const;
    bool inSource(const QString &sourceId) const;

    bool operator==(const AppIdentity &o) const
    {
        return id == o.id && quality == o.quality && name == o.name && summary == o.summary
            && iconText == o.iconText && iconColor == o.iconColor && categories == o.categories
            && appstreamCovered == o.appstreamCovered && artifacts == o.artifacts
            && installations == o.installations && ambiguousCandidates == o.ambiguousCandidates
            && availablePkgNames == o.availablePkgNames
            && description == o.description && projectLicense == o.projectLicense
            && homepageUrl == o.homepageUrl && iconThemeNames == o.iconThemeNames
            && iconFilePaths == o.iconFilePaths;
    }
    bool operator!=(const AppIdentity &o) const { return !(*this == o); }

bool hasFlatpakArtifact() const;
};

// rpm-style EVR comparison (rpmvercmp algorithm segments): >0 if a>b,
// 0 equal, <0 if a<b. Works for rpm EVR strings and plain flatpak versions.
int compareVersions(const QString &a, const QString &b);
// provenance-aware: candidate without an epoch prefix vs installed with
// one compares by ver-release only (metadata notation gap != epoch 0);
// otherwise plain dnf5-semantics compareVersions(candidate, installed)
int compareInstalledVsCandidate(const QString &installed, const QString &candidate);

/*
 * Update-offer decision with downgrade protection (M3.2): a repo candidate
 * whose distro release tag is OLDER than the installed one (fc44 vs fc45)
 * is never an update, even when its version number compares higher — that
 * is repo metadata for another release and dnf would refuse it as a
 * downgrade. Mirrors dnf/PackageKit semantics; without it the Updates page
 * offers stale cross-release artifacts ("qt 84.fc45 → 85.fc44").
 */
bool isUpdateCandidate(const QString &installed, const QString &available);

// Fine-grained comparison helpers used by CatalogStore's change records.
bool metadataEqual(const AppIdentity &a, const AppIdentity &b);
bool artifactsEqual(const AppIdentity &a, const AppIdentity &b);
bool installationsEqual(const AppIdentity &a, const AppIdentity &b);

} // namespace Catalog
