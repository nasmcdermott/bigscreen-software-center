/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Package and Flatpak state enumeration — see packagereader.h for
    the D3 API boundary this code is bound to.

    QT_NO_SIGNALS_SLOTS_KEYWORDS must be defined before any Qt include:
    glib's gdbusintrospection.h has a struct field literally named
    "signals", which Qt's "#define signals public" otherwise rewrites.
*/

#ifndef QT_NO_SIGNALS_SLOTS_KEYWORDS
#define QT_NO_SIGNALS_SLOTS_KEYWORDS
#endif

#include "packagereader.h"

#include <flatpak.h>

#include <QHash>
#include <sys/stat.h>

namespace Catalog
{

namespace
{
void gerrorToQString(GError *e, QString *err)
{
    if (e && err)
        *err = QString::fromUtf8(e->message);
    if (e)
        g_error_free(e);
}
} // namespace

bool flatpakInstalledRefs(QVector<InstalledFlatpakRef> *out, QString *error,
                          QString *updateError)
{
    Q_ASSERT(out);
    out->clear();

    // Enumerate deployed refs and ask libflatpak to plan its update set.
    const auto collect = [&](FlatpakInstallation *installation, Scope scope,
                             QString *err) -> bool {
        GError *e = nullptr;
        GPtrArray *refs = flatpak_installation_list_installed_refs(installation, nullptr, &e);
        if (!refs) {
            gerrorToQString(e, err);
            return false;
        }
        QHash<QString, QString> updateVersions;
        GPtrArray *updates = flatpak_installation_list_installed_refs_for_update(
            installation, nullptr, &e);
        if (!updates) {
            gerrorToQString(e, updateError ? updateError : err);
        } else {
            for (uint i = 0; i < updates->len; ++i) {
                auto *update = static_cast<FlatpakInstalledRef *>(g_ptr_array_index(updates, i));
                const QString key = QStringLiteral("%1/%2/%3/%4")
                    .arg(flatpak_ref_get_kind(FLATPAK_REF(update)) == FLATPAK_REF_KIND_APP
                             ? QStringLiteral("app") : QStringLiteral("runtime"),
                         QString::fromUtf8(flatpak_ref_get_name(FLATPAK_REF(update))),
                         QString::fromUtf8(flatpak_ref_get_arch(FLATPAK_REF(update))),
                         QString::fromUtf8(flatpak_ref_get_branch(FLATPAK_REF(update))));
                const gchar *candidateVersion = flatpak_installed_ref_get_appdata_version(update);
                updateVersions.insert(key, candidateVersion ? QString::fromUtf8(candidateVersion) : QString());
            }
            g_ptr_array_unref(updates);
        }
        for (uint i = 0; i < refs->len; ++i) {
            auto *ref = static_cast<FlatpakInstalledRef *>(g_ptr_array_index(refs, i));
            InstalledFlatpakRef r;
            r.kindLabel = flatpak_ref_get_kind(FLATPAK_REF(ref)) == FLATPAK_REF_KIND_APP
                ? QStringLiteral("app")
                : QStringLiteral("runtime");
            r.name = QString::fromUtf8(flatpak_ref_get_name(FLATPAK_REF(ref)));
            r.branch = QString::fromUtf8(flatpak_ref_get_branch(FLATPAK_REF(ref)));
            r.arch = QString::fromUtf8(flatpak_ref_get_arch(FLATPAK_REF(ref)));
            // appdata version metadata is a local property of the installed ref
            const gchar *ver = flatpak_installed_ref_get_appdata_version(ref);
            if (ver)
                r.version = QString::fromUtf8(ver);
            const QString updateKey = QStringLiteral("%1/%2/%3/%4")
                .arg(r.kindLabel, r.name, r.arch, r.branch);
            r.updateCandidate = updateVersions.contains(updateKey);
            r.updateVersion = updateVersions.value(updateKey);
            const gchar *origin = flatpak_installed_ref_get_origin(ref);
            r.remote = origin ? QString::fromUtf8(origin) : QString();
            r.scope = scope;
            r.sizeBytes = static_cast<qint64>(flatpak_installed_ref_get_installed_size(ref));
            // this flatpak has no install-timestamp API: the deploy
            // directory's mtime is the closest local install-time signal
            const gchar *deploy = flatpak_installed_ref_get_deploy_dir(ref);
            if (deploy) {
                struct stat st{};
                if (::stat(deploy, &st) == 0)
                    r.installedAt = static_cast<qint64>(st.st_mtime);
            }
            out->append(r);
        }
        g_ptr_array_unref(refs);
        return true;
    };

    bool ok = true;
    if (auto *sys = flatpak_installation_new_system(nullptr, nullptr)) {
        ok = collect(sys, Scope::System, error) && ok;
        g_object_unref(sys);
    }
    if (auto *user = flatpak_installation_new_user(nullptr, nullptr)) {
        ok = collect(user, Scope::User, error) && ok;
        g_object_unref(user);
    }
    return ok;
}

bool flatpakRemotes(QVector<FlatpakRemoteState> *out, QString *error)
{
    Q_ASSERT(out);
    out->clear();

    // Local configuration read only (list_remotes); the appstream timestamp
    // is a stat() of the locally cached appstream file — no refresh (D3).
    const auto collect = [&](FlatpakInstallation *installation, Scope scope, QString *err) -> bool {
        GError *e = nullptr;
        GPtrArray *remotes = flatpak_installation_list_remotes(installation, nullptr, &e);
        if (!remotes) {
            gerrorToQString(e, err);
            return false;
        }
        for (uint i = 0; i < remotes->len; ++i) {
            auto *remote = static_cast<FlatpakRemote *>(g_ptr_array_index(remotes, i));
            FlatpakRemoteState state;
            state.id = QString::fromUtf8(flatpak_remote_get_name(remote));
            state.disabled = flatpak_remote_get_disabled(remote) != FALSE;
            state.scope = scope;
            const gchar *url = flatpak_remote_get_url(remote);
            if (url)
                state.url = QString::fromUtf8(url);
            out->append(state);
        }
        g_ptr_array_unref(remotes);
        return true;
    };

    bool ok = true;
    if (auto *sys = flatpak_installation_new_system(nullptr, nullptr)) {
        ok = collect(sys, Scope::System, error) && ok;
        g_object_unref(sys);
    }
    if (auto *user = flatpak_installation_new_user(nullptr, nullptr)) {
        ok = collect(user, Scope::User, error) && ok;
        g_object_unref(user);
    }
    return ok;
}

bool flatpakSetRemoteEnabled(const QString &remoteId, bool enabled, QString *error, Scope scope)
{
    const QByteArray id = remoteId.toUtf8();
    FlatpakInstallation *installation = scope == Scope::User
        ? flatpak_installation_new_user(nullptr, nullptr)
        : flatpak_installation_new_system(nullptr, nullptr);
    if (!installation) {
        if (error)
            *error = QStringLiteral("Flatpak %1 installation is unavailable")
                         .arg(scope == Scope::User ? QStringLiteral("user")
                                                   : QStringLiteral("system"));
        return false;
    }

    GError *e = nullptr;
    FlatpakRemote *remote = flatpak_installation_get_remote_by_name(
        installation, id.constData(), nullptr, &e);
    if (!remote) {
        gerrorToQString(e, error);
        g_object_unref(installation);
        return false;
    }
    flatpak_remote_set_disabled(remote, enabled ? FALSE : TRUE);
    const gboolean ok = flatpak_installation_modify_remote(installation, remote, nullptr, &e);
    if (!ok)
        gerrorToQString(e, error);
    else if (e)
        g_error_free(e);
    g_object_unref(remote);
    g_object_unref(installation);
    return ok;
}

} // namespace Catalog
