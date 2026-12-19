/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "catalogtypes.h"

#include <QString>
#include <QVector>

/*
    PackageStateSource (M1 plan §4.2, §5) — read-only enumeration of
    installed package/flatpak state.

    D3 boundary (M1_PLAN.md §5.1) — ALLOWED, and implemented here ONLY:
      - read installed RPM package names/versions/architectures from rpmdb
        (librpm, read-only DB open);
      - enumerate installed Flatpak installations (system + user scope),
        installed refs and locally configured remotes (libflatpak queries
        that read local state only).

    FORBIDDEN and deliberately absent from this file: any metadata refresh
    or download (flatpak_installation_update_appstream_sync*,
    fetch_remote_metadata*), any install/update/remove/deploy, any remote or
    repository configuration change, anything requiring Polkit.

    Threading (plan §6.7): these functions are thread-agnostic pure
    enumerations; the assembler (task 4) invokes them on its worker thread.
    Callers must NOT call them on the GUI thread.

    Failure contract (plan §6.7): on failure the function returns an empty
    set and fills `error` with a human-readable message; the last good
    catalog is preserved upstream.
*/

namespace Catalog
{

struct InstalledPackage {
    QString name;
    QString arch;
    QString version;  // EVR string from rpmdb
    qint64 sizeBytes = 0;    // RPMTAG_SIZE (installed size)
    qint64 installedAt = 0;  // RPMTAG_INSTALLTIME epoch seconds
};

struct InstalledFlatpakRef {
    QString kindLabel;  // "app" | "runtime"
    QString name;       // e.g. org.kde.kdenlive
    QString branch;     // e.g. stable
    QString arch;       // e.g. x86_64
    QString version;    // from appdata version metadata; empty if unknown
    QString remote;     // origin remote id
    Scope scope = Scope::System;
    qint64 sizeBytes = 0;   // installed size
    qint64 installedAt = 0; // install timestamp epoch seconds
};

struct FlatpakRemoteState {
    QString id;
    QString url;
    bool disabled = false;
    // locally cached appstream metadata timestamp (seconds since epoch),
    // read from the local file only; < 0 when not cached
    qint64 appstreamTimestamp = -1;
};

// rpmdb read (librpm, O_RDONLY). Returns false with `error` filled when the
// database cannot be opened.
bool rpmInstalledPackages(QVector<InstalledPackage> *out, QString *error);

// Flatpak installed refs across system AND user installations. Returns
// false with `error` filled only when an installation cannot be opened at
// all; per-installation failures are reported through the same error path.
bool flatpakInstalledRefs(QVector<InstalledFlatpakRef> *out, QString *error);

// Locally configured Flatpak remotes (system + user), local state only.
bool flatpakRemotes(QVector<FlatpakRemoteState> *out, QString *error);

// Persist the enabled/disabled flag of a Flatpak remote. The USER
// installation is tried first (no privileges, no polkit, no network
// transaction). With allowSystem the SYSTEM installation is used as a
// fallback (its flatpak system helper gates the change through polkit).
// Returns false with `error` filled when the remote cannot be found or the
// write is rejected.
bool flatpakSetRemoteEnabled(const QString &remoteId, bool enabled, QString *error,
                             bool allowSystem = true);

} // namespace Catalog
