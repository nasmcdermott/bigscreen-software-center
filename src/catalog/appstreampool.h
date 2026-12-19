/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "packageresolver.h"

#include <QString>
#include <QVector>

/*
    AppStreamPool (M1 plan §4.1) — a thin, thread-confined wrapper around
    AppStream::Pool.

    Evidence basis (M1_PLAN.md §5.2): Pool::load()/lastError()/components()
    verified against the installed AppStreamQt 1.1.3 headers and Discover's
    usage of the same library. load() is synchronous; the assembler runs it
    on its worker thread — pool objects are created and used on ONE thread
    only. Query helpers run the same way (pool queries are synchronous C++
    calls under the hood).

    Load reads installed swcatalog metadata (/usr/share/swcatalog, flatpak
    appstream caches). No network, no refresh — the strace gate in the task
    4 host verification pins this.
*/

namespace Catalog
{

class AppStreamPool
{
public:
    // Loads the metadata pool. Returns false and fills `error` on hard
    // failure (partial loads still keep whatever was loaded, per upstream
    // behavior — the caller decides whether the result is usable).
    bool load(QString *error);

    // Desktop-app components converted to resolver index entries. Valid
    // after load().
    const QVector<ComponentIndexEntry> &desktopAppEntries() const { return m_entries; }
    int componentCount() const { return m_componentCount; }

private:
    QVector<ComponentIndexEntry> m_entries;
    int m_componentCount = 0;
};

} // namespace Catalog
