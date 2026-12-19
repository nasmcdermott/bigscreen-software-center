/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "appstreampool.h"

#include <AppStreamQt/bundle.h>
#include <AppStreamQt/component.h>
#include <AppStreamQt/icon.h>
#include <AppStreamQt/pool.h>
#include <AppStreamQt/release.h>
#include <AppStreamQt/utils.h>

#include <QSet>

namespace Catalog
{

bool AppStreamPool::load(QString *error)
{
    m_entries.clear();
    m_componentCount = 0;

    // Pool lifetime is confined to the calling (worker) thread.
    AppStream::Pool pool;
    if (!pool.load()) {
        if (error)
            *error = QStringLiteral("AppStream pool load failed: %1").arg(pool.lastError());
        return false;
    }

    const auto components = pool.components().toList();
    m_componentCount = components.size();

    QSet<QString> seenIds;
    for (const AppStream::Component &c : components) {
        if (c.kind() != AppStream::Component::KindDesktopApp)
            continue;
        if (seenIds.contains(c.id()))
            continue; // dedupe merge components across origins
        seenIds.insert(c.id());

        ComponentIndexEntry entry;
        entry.id = c.id();
        entry.name = c.name();
        entry.summary = c.summary();
        entry.categories = c.categories();
        entry.packageNames = c.packageNames();
        entry.origin = c.origin();
        for (const AppStream::Bundle &b : c.bundles()) {
            if (b.kind() == AppStream::Bundle::KindFlatpak && !b.id().isEmpty())
                entry.flatpakBundleRefs.append(b.id());
        }

        const AppStream::Launchable launchable =
            c.launchable(AppStream::Launchable::KindDesktopId);
        entry.desktopIds = launchable.entries();
        // the component id itself is the canonical desktop id on Fedora
        if (!entry.id.endsWith(QLatin1String(".desktop"))) {
            const QString canonical = entry.id + QLatin1String(".desktop");
            if (!entry.desktopIds.contains(canonical))
                entry.desktopIds.append(canonical);
        }

        for (const AppStream::Provided &p : c.provided()) {
            if (p.kind() == AppStream::Provided::KindBinary)
                entry.binaries += p.items();
        }

        // latest release by version comparison (releases are not guaranteed
        // ordered in metadata)
        const auto releases = c.releasesPlain().entries();
        for (const AppStream::Release &r : releases) {
            const QString v = r.version();
            if (v.isEmpty())
                continue;
            if (entry.latestReleaseVersion.isEmpty()
                || AppStream::Utils::vercmpSimple(v, entry.latestReleaseVersion) > 0)
                entry.latestReleaseVersion = v;
        }

        // M2 (task 1): metadata for details + icons. LOCAL state only:
        // stock/theme icon names and local/cached icon files. Remote icon
        // URLs are deliberately skipped (network source, plan §3).
        entry.description = c.description();
        entry.projectLicense = c.projectLicense();
        entry.homepageUrl = c.url(AppStream::Component::UrlKindHomepage).toString();
        for (const AppStream::Icon &icon : c.icons()) {
            switch (icon.kind()) {
            case AppStream::Icon::KindStock:
                if (!icon.name().isEmpty() && !entry.iconThemeNames.contains(icon.name()))
                    entry.iconThemeNames.append(icon.name());
                break;
            case AppStream::Icon::KindLocal:
            case AppStream::Icon::KindCached: {
                // store as a plain filesystem path (M2 task 2: consumers
                // check existence with QFile, not URL strings)
                const QString p = icon.url().toLocalFile();
                if (!p.isEmpty() && !entry.iconFilePaths.contains(p))
                    entry.iconFilePaths.append(p);
                break;
            }
            default:
                break; // KindRemote (network URL) and unknown kinds: skipped
            }
        }

        m_entries.append(entry);
    }
    return true;
}

} // namespace Catalog
