/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "catalogtypes.h"

#include <QHash>
#include <algorithm>

namespace Catalog
{

bool AppIdentity::hasUpdate() const
{
    for (const Artifact &artifact : artifacts) {
        const bool installed = std::any_of(installations.cbegin(), installations.cend(),
                                           [&artifact](const Installation &installation) {
            return installation.artifactKey == artifact.id;
        });
        if (!installed)
            continue;
        for (const Version &version : artifact.versions)
            if (version.updateCandidate)
                return true;
    }
    return false;
}

bool AppIdentity::hasFlatpakArtifact() const
{
    return std::any_of(artifacts.cbegin(), artifacts.cend(), [](const Artifact &artifact) {
        return artifact.kind == ArtifactKind::Flatpak;
    });
}

bool AppIdentity::hasSnapArtifact() const
{
    return std::any_of(artifacts.cbegin(), artifacts.cend(), [](const Artifact &artifact) {
        return artifact.kind == ArtifactKind::Snap;
    });
}

bool AppIdentity::inSource(const QString &sourceId) const
{
    for (const Artifact &artifact : artifacts) {
        if (artifact.repoId == sourceId || artifact.remote == sourceId)
            return true;
        for (const Version &version : artifact.versions)
            if (version.sourceId == sourceId)
                return true;
    }
    return false;
}

bool metadataEqual(const AppIdentity &a, const AppIdentity &b)
{
    return a.quality == b.quality && a.name == b.name && a.summary == b.summary
        && a.iconText == b.iconText && a.iconColor == b.iconColor
        && a.categories == b.categories && a.appstreamCovered == b.appstreamCovered
        && a.ambiguousCandidates == b.ambiguousCandidates
        && a.availablePkgNames == b.availablePkgNames
        && a.availableSnapNames == b.availableSnapNames
        && a.description == b.description && a.projectLicense == b.projectLicense
        && a.homepageUrl == b.homepageUrl && a.iconThemeNames == b.iconThemeNames
        && a.iconFilePaths == b.iconFilePaths && a.snapIconUrl == b.snapIconUrl
        && a.screenshots == b.screenshots;
}

bool artifactsEqual(const AppIdentity &a, const AppIdentity &b)
{
    if (a.artifacts.size() != b.artifacts.size())
        return false;
    // order-insensitive compare keyed by artifact id
    QHash<QString, Artifact> byId;
    byId.reserve(a.artifacts.size());
    for (const Artifact &artifact : a.artifacts)
        byId.insert(artifact.id, artifact);
    for (const Artifact &artifact : b.artifacts) {
        const auto it = byId.constFind(artifact.id);
        if (it == byId.constEnd() || *it != artifact)
            return false;
    }
    return true;
}

bool installationsEqual(const AppIdentity &a, const AppIdentity &b)
{
    return a.installations == b.installations;
}

} // namespace Catalog
