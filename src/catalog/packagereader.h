/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include "catalogtypes.h"

#include <QMetaType>
#include <QString>
#include <QVector>

/*
    Flatpak state enumeration through libflatpak; native package state is
    queried through PackageKitReader.

    M3 permits transactions and network planning through platform APIs;
    this reader uses libflatpak's own installed-ref update query.

    Threading: the assembler invokes libflatpak enumeration on its worker
    thread. Native PackageKit queries run on their owning Qt thread.

    Failure contract (plan §6.7): on failure the function returns an empty
    set and fills `error` with a human-readable message; the last good
    catalog is preserved upstream.
*/

namespace Catalog
{

struct PackageKitPackage {
    QString name;
    QString arch;
    QString version;   // PackageKit package-ID version field
    QString packageData; // fourth PackageKit package-ID field; backend-defined
    QString packageId;   // exact PackageKit ID returned by the backend
    bool updateCandidate = false; // authoritative PackageKit GetUpdates result
    UpdateKind updateKind = UpdateKind::None;
    qint64 sizeBytes = 0;    // unknown unless the backend exposes it
    qint64 installedAt = 0;  // populated only when available from installed state
};

// Retain the installed-state name used by the resolver and existing tests.
using InstalledPackage = PackageKitPackage;

struct InstalledFlatpakRef {
    QString kindLabel;  // "app" | "runtime"
    QString name;       // e.g. org.kde.kdenlive
    QString branch;     // e.g. stable
    QString arch;       // e.g. x86_64
    QString version;    // from appdata version metadata; empty if unknown
    QString updateVersion; // candidate appdata version, if supplied by libflatpak
    QString remote;     // origin remote id
    Scope scope = Scope::System;
    bool updateCandidate = false; // libflatpak update-query result
    qint64 sizeBytes = 0;   // installed size
    qint64 installedAt = 0; // install timestamp epoch seconds
};

struct FlatpakRemoteState {
    QString id;
    QString url;
    bool disabled = false;
    Scope scope = Scope::System;
};

// Flatpak installed refs across system AND user installations. Returns
// false with `error` filled only when an installation cannot be opened at
// all; per-installation failures are reported through the same error path.
bool flatpakInstalledRefs(QVector<InstalledFlatpakRef> *out, QString *error,
                          QString *updateError = nullptr);

// Locally configured Flatpak remotes (system + user), local state only.
bool flatpakRemotes(QVector<FlatpakRemoteState> *out, QString *error);

// Persist the enabled/disabled flag of the specified Flatpak installation's
// remote through libflatpak. System authorization is delegated to Flatpak's
// platform helper. Returns false with `error` filled on failure.
bool flatpakSetRemoteEnabled(const QString &remoteId, bool enabled, QString *error, Scope scope);

} // namespace Catalog

Q_DECLARE_METATYPE(Catalog::InstalledPackage)
