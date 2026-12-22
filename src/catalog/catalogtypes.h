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
      Artifact      a package/ref candidate (PackageKit: package name+arch;
                    Flatpak: remote+ref+branch as typed fields)
      Installation  a particular installed instance of an artifact
                    (Flatpak may be installed in system AND user scope)
      Version       available-version information of an artifact from a
                    specific source

    Multiplicity rules (M1 acceptance 1-3):
      - one identity  -> many artifacts (PackageKit and/or Flatpak)
      - one artifact  -> many installations (scopes)
      - installed and available versions are independently represented
*/
namespace Catalog
{

enum class ArtifactKind { PackageKit, Flatpak, Snap };
enum class Scope { System, User };
enum class IdentityQuality { Strong, Weak, Ambiguous };
enum class UpdateKind { None, Stable, Security, Bugfix };

struct Version {
    QString version;
    QString sourceId; // repo/remote providing this candidate; empty when PackageKit omits it
    QString packageData; // opaque PackageKit package-ID data; never a source identifier
    bool updateCandidate = false; // marked by the owning package backend
    UpdateKind updateKind = UpdateKind::None;

    bool operator==(const Version &o) const
    {
        return version == o.version && sourceId == o.sourceId
            && packageData == o.packageData && updateCandidate == o.updateCandidate
            && updateKind == o.updateKind;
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
    QString branch; // Flatpak branch (stable, beta, ...) / Snap tracking channel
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

struct ScreenshotEntry {
    QString previewUrl; // thumbnail (largest AppStream thumbnail), may be empty
    QString imageUrl;   // full source image

    bool operator==(const ScreenshotEntry &o) const
    {
        return previewUrl == o.previewUrl && imageUrl == o.imageUrl;
    }
    bool operator!=(const ScreenshotEntry &o) const { return !(*this == o); }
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
    // snapd-provided icon source for pure snap identities (transient fetch
    // input, not user-visible metadata): downloaded into the icon disk cache
    // and then recorded in iconFilePaths by SnapIconFetcher
    QString snapIconUrl;
    // AppStream screenshot media (Discover detail-page parity): remote
    // preview/image URL pairs, primary screenshot first
    QVector<ScreenshotEntry> screenshots;

    QVector<Artifact> artifacts;
    QVector<Installation> installations;
    // resolution audit trail (M1 plan §8): component ids that also claimed
    // this identity's package(s) — populated only when quality is Ambiguous
    QStringList ambiguousCandidates;

    // Available-only install sources (desktop-Discover parity): explicit
    // <pkgname> relationships from AppStream for an uninstalled component —
    // no system state references these yet. PackageKit turns them into real
    // artifacts when the configured backend reports the package available.
    QStringList availablePkgNames;

    // Available-only Snap install sources (backend parity with the deb/rpm
    // path above): snap bundle names declared by AppStream for an uninstalled
    // component. The assembler turns them into snap:<name> artifacts only
    // after the Snap store confirms the snap exists.
    QStringList availableSnapNames;

    // Identity-level derived facts — computed, never stored per artifact.
    bool hasInstallation() const { return !installations.isEmpty(); }
    bool hasUpdate() const;
    bool hasFlatpakArtifact() const;
    bool hasSnapArtifact() const;
    bool inSource(const QString &sourceId) const;

    bool operator==(const AppIdentity &o) const
    {
        return id == o.id && quality == o.quality && name == o.name && summary == o.summary
            && iconText == o.iconText && iconColor == o.iconColor && categories == o.categories
            && appstreamCovered == o.appstreamCovered && artifacts == o.artifacts
            && installations == o.installations && ambiguousCandidates == o.ambiguousCandidates
            && availablePkgNames == o.availablePkgNames
            && availableSnapNames == o.availableSnapNames
            && snapIconUrl == o.snapIconUrl
            && screenshots == o.screenshots
            && description == o.description && projectLicense == o.projectLicense
            && homepageUrl == o.homepageUrl && iconThemeNames == o.iconThemeNames
            && iconFilePaths == o.iconFilePaths;
    }
    bool operator!=(const AppIdentity &o) const { return !(*this == o); }
};

// Fine-grained comparison helpers used by CatalogStore's change records.
bool metadataEqual(const AppIdentity &a, const AppIdentity &b);
bool artifactsEqual(const AppIdentity &a, const AppIdentity &b);
bool installationsEqual(const AppIdentity &a, const AppIdentity &b);

} // namespace Catalog
