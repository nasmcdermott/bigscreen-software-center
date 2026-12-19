/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Read-only package/flatpak state enumeration — see packagereader.h for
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

#include <sys/stat.h>

#include <QFile>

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

bool flatpakInstalledRefs(QVector<InstalledFlatpakRef> *out, QString *error)
{
    Q_ASSERT(out);
    out->clear();

    // Local enumeration only: list_installed_refs reads deployed refs from
    // the installation directories. It never refreshes or downloads (D3).
    const auto collect = [&](FlatpakInstallation *installation, Scope scope,
                             QString *err) -> bool {
        GError *e = nullptr;
        GPtrArray *refs = flatpak_installation_list_installed_refs(installation, nullptr, &e);
        if (!refs) {
            gerrorToQString(e, err);
            return false;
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
    const auto collect = [&](FlatpakInstallation *installation, QString *err) -> bool {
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
            const gchar *url = flatpak_remote_get_url(remote);
            if (url)
                state.url = QString::fromUtf8(url);
            // appstream cache freshness: read the LOCAL timestamp file via
            // the GFile path — a stat/read of local state, never a refresh
            if (auto *tsFile = flatpak_remote_get_appstream_timestamp(remote, QStringLiteral("x86_64").toUtf8().constData())) {
                if (gchar *path = g_file_get_path(tsFile)) {
                    QFile f(QString::fromUtf8(path));
                    if (f.open(QIODevice::ReadOnly)) {
                        state.appstreamTimestamp = f.readAll().trimmed().toLongLong();
                    }
                    g_free(path);
                }
                g_object_unref(tsFile);
 }
            out->append(state);
        }
        g_ptr_array_unref(remotes);
        return true;
    };

    bool ok = true;
    if (auto *sys = flatpak_installation_new_system(nullptr, nullptr)) {
        ok = collect(sys, error) && ok;
        g_object_unref(sys);
    }
    if (auto *user = flatpak_installation_new_user(nullptr, nullptr)) {
        ok = collect(user, error) && ok;
        g_object_unref(user);
    }
    return ok;
}

bool flatpakSetRemoteEnabled(const QString &remoteId, bool enabled, QString *error, bool allowSystem)
{
    // USER installation first: the write stays inside the user's flatpak
    // repository configuration — no privileges, no polkit, no transaction
    // and no network access is involved. System remotes fall back to the
    // system installation, whose flatpak system helper gates the change
    // through polkit (the session's auth agent prompts on screen).
    const QByteArray id = remoteId.toUtf8();
    QString lastError;
    bool foundInUser = false;

    const auto tryInstallation = [&](FlatpakInstallation *installation, bool isUser) -> int {
        // 0 = ok, -1 = remote not found (try next), -2 = hard failure
        GError *e = nullptr;
        auto *remote = flatpak_installation_get_remote_by_name(
            installation, id.constData(), nullptr, &e);
        if (!remote) {
            if (e && e->code == FLATPAK_ERROR_NOT_INSTALLED) {
                g_error_free(e);
                if (isUser) foundInUser = false;
                return -1;
            }
            gerrorToQString(e, &lastError);
            if (e) g_error_free(e);
            return -2;
        }
        if (isUser) foundInUser = true;
        flatpak_remote_set_disabled(remote, enabled ? FALSE : TRUE);
        const gboolean ok = flatpak_installation_modify_remote(installation, remote, nullptr, &e);
        if (!ok) {
            gerrorToQString(e, &lastError);
            if (e) g_error_free(e);
            g_object_unref(remote);
            return -2;
        }
        g_object_unref(remote);
        return 0;
    };

    if (auto *user = flatpak_installation_new_user(nullptr, nullptr)) {
        const int r = tryInstallation(user, true);
        g_object_unref(user);
        if (r == 0) {
            return true;
        }
        if (r == -2) {
            if (error) *error = lastError;
            return false;
        }
    }
    if (allowSystem) {
        if (auto *sys = flatpak_installation_new_system(nullptr, nullptr)) {
            const int r = tryInstallation(sys, false);
            g_object_unref(sys);
            if (r == 0) {
                return true;
            }
            if (error) *error = lastError;
            return false;
        }
    }
    if (error) {
        if (!lastError.isEmpty()) {
            *error = lastError;
        } else if (!foundInUser) {
            *error = QStringLiteral("Remote %1 is not in the user installation").arg(remoteId);
        } else {
            *error = QStringLiteral("Flatpak installations unavailable");
        }
    }
    return false;
}

} // namespace Catalog
