/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Source (repository / remote) model — read-only in M0.

    Rows are `Source` entities per Phase 0.1: identity + availability state.
    No repository modification is performed anywhere.
*/

#include "sourcemodel.h"

#include "catalog/packagereader.h"
#include "catalog/rpmmcachereader.h"

#include <QtConcurrent/QtConcurrentRun>
#include <QDir>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <algorithm>

namespace {

// Root helper installed once (data/polkit/install-priv-helper.sh). When it
// is present, privileged operations go through its single polkit action
// (auth_admin_keep: one password, then a short no-prompt window). When it
// is absent we fall back to direct paths that prompt every time.
QString privHelperPath()
{
    return QStringLiteral("/usr/libexec/softwarecenter-priv");
}

// lastRefresh is a human display string (never a machine timestamp in this
// model); parse what we can — anything unsortable yields 0 and the row
// keeps its relative position via the stable sort
qint64 parseRefreshSeconds(const QString &text)
{
    QDateTime dt = QDateTime::fromString(text, Qt::ISODate);
    if (!dt.isValid())
        dt = QDateTime::fromString(text, Qt::TextDate);
    return dt.isValid() ? dt.toSecsSinceEpoch() : 0;
}

bool privHelperInstalled()
{
    return QFileInfo::exists(privHelperPath());
}

// pkexec the helper (or the fallback program) with the given arguments.
SourceModel::ToggleResult runPrivileged(const QStringList &args)
{
    QProcess proc;
    proc.setProgram(QStringLiteral("pkexec"));
    proc.setArguments(args);
    proc.start();
    if (!proc.waitForStarted(10000)) {
        return {false, QStringLiteral("Could not start pkexec: %1").arg(proc.errorString())};
    }
    // polkit may wait for the user to type a password on screen
    if (!proc.waitForFinished(180000)) {
        proc.kill();
        return {false, QStringLiteral("Authorization timed out or was cancelled")};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        const QString err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
        return {false, err.isEmpty() ? QStringLiteral("Operation failed") : err.left(200)};
    }
    return {true, {}};
}

// rpm repository ids from the system repo configuration (read-only INI
// parse of the directories dnf5 reads) with their enabled flag. This is
// the source of truth: PackageKit 1.4 dropped GetRepoList/SetRepoEnabled,
// and a disabled repo has no cache to discover it from.
QHash<QString, bool> rpmRepoConfigStates()
{
    QHash<QString, bool> out;
    const QStringList dirs = {
        QStringLiteral("/etc/yum.repos.d"),
        QStringLiteral("/etc/dnf/dnf.repo.d"),
    };
    for (const auto &dir : dirs) {
        QDir d(dir);
        const auto files = d.entryList({QStringLiteral("*.repo")}, QDir::Files);
        for (const auto &file : files) {
            QSettings ini(dir + QLatin1Char('/') + file, QSettings::IniFormat);
            const auto groups = ini.childGroups();
            for (const auto &group : groups) {
                ini.beginGroup(group);
                const bool enabled = ini.value(QStringLiteral("enabled"), 1).toInt() != 0;
                ini.endGroup();
                out.insert(group, enabled); // later files win, like dnf
            }
        }
    }
    return out;
}

// M1.1 backend: flip the enabled flag of one rpm repository. Preferred
// path is the installed helper (single polkit action, auth_admin_keep);
// fallback is direct pkexec dnf5, which prompts every time. No transaction
// is ever started; the id is validated so it can never introduce arguments.
SourceModel::ToggleResult pkSetRepoEnabled(const QString &repoId, bool enabled)
{
    static const QRegularExpression validId(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:-]*$"));
    if (!validId.match(repoId).hasMatch()) {
        return {false, QStringLiteral("Invalid repository id: %1").arg(repoId)};
    }
    const QString action = enabled ? QStringLiteral("enable") : QStringLiteral("disable");
    if (privHelperInstalled()) {
        return runPrivileged({privHelperPath(), QStringLiteral("toggle-repo"), action, repoId});
    }
    return runPrivileged({QStringLiteral("dnf5"), QStringLiteral("config-manager"), action, repoId});
}

// M1.1 backend: system Flatpak remote through the helper (shared
// auth_admin_keep window with the rpm path). Returns false when the helper
// is not installed so the caller can fall back to libflatpak/polkit.
bool helperSetRemoteEnabled(const QString &remoteId, bool enabled, SourceModel::ToggleResult *result)
{
    if (!privHelperInstalled()) {
        return false;
    }
    static const QRegularExpression validId(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._:-]*$"));
    if (!validId.match(remoteId).hasMatch()) {
        *result = {false, QStringLiteral("Invalid remote id: %1").arg(remoteId)};
        return true;
    }
    const QString action = enabled ? QStringLiteral("enable") : QStringLiteral("disable");
    *result = runPrivileged({privHelperPath(), QStringLiteral("toggle-remote"), action, remoteId});
    return true;
}

} // namespace

SourceModel::SourceModel(QObject *parent)
    : QAbstractListModel(parent)
{
    loadFixtures(); // M0 rows until real state is requested/arrives
    connect(&m_realStateWatcher, &QFutureWatcher<QList<Row>>::finished, this,
            [this]() { applyRows(m_realStateWatcher.result()); });
    connect(&m_toggleWatcher, &QFutureWatcher<ToggleResult>::finished, this, [this]() {
        const ToggleResult result = m_toggleWatcher.result();
        const QString id = m_pendingToggleId;
        const bool enabled = m_pendingToggleEnabled;
        m_pendingToggleId.clear();
        if (result.ok) {
            const auto it = std::find_if(m_rows.begin(), m_rows.end(),
                                         [&](const Row &r) { return r.id == id; });
            if (it != m_rows.end()) {
                it->enabled = enabled;
                const QModelIndex idx = index(std::distance(m_rows.begin(), it));
                Q_EMIT dataChanged(idx, idx, {EnabledRole});
            }
        }
        Q_EMIT sourceToggleFinished(result.ok, result.error, id, enabled);
    });
}

void SourceModel::loadRealState()
{
    if (m_loaded)
        return;
    // pure local reads on a worker thread (plan §6.7); the future crosses
    // back as a value and rows are applied on the home (GUI) thread
    m_realStateWatcher.setFuture(QtConcurrent::run([]() -> QList<Row> {
        QList<Row> rows;
        QString error;

        // All configured rpm repositories from the repo configuration files
        // (read-only INI parse), including disabled ones so they can be
        // re-enabled. Joined with the local cache states for the
        // "metadata cached" badge (§7).
        {
            const QHash<QString, bool> config = rpmRepoConfigStates();
            const auto cached = Catalog::rpmRepoCacheStates(Catalog::defaultRpmMdCacheDirs());
            QHash<QString, bool> primaryCached;
            for (const auto &st : cached) {
                primaryCached.insert(st.repoId, st.primaryCached);
            }
            QList<QString> ids = config.keys();
            ids.sort();
            for (const auto &id : ids) {
                Row row;
                row.id = id;
                row.name = id;
                row.kind = Kind::RpmRepo;
                row.enabled = config.value(id);
                row.appstreamCoverage = primaryCached.value(id, false);
                rows.append(row);
            }
            if (config.isEmpty()) {
                // no readable repo configuration: fall back to cached repos
                for (const auto &st : cached) {
                    Row row;
                    row.id = st.repoId;
                    row.name = st.repoId;
                    row.kind = Kind::RpmRepo;
                    row.enabled = true;
                    row.appstreamCoverage = st.primaryCached;
                    rows.append(row);
                }
            }
        }

        // configured flatpak remotes (system + user), local state only
        QVector<Catalog::FlatpakRemoteState> remotes;
        if (Catalog::flatpakRemotes(&remotes, &error)) {
            for (const auto &remote : remotes) {
                Row row;
                row.id = remote.id;
                row.name = remote.id;
                row.kind = Kind::FlatpakRemote;
                row.enabled = !remote.disabled;
                row.originUrl = remote.url;
                row.appstreamCoverage = remote.appstreamTimestamp >= 0;
                rows.append(row);
            }
        }
        return rows;
    }));
}

void SourceModel::setToggleFunction(ToggleFunction fn)
{
    m_toggleFn = std::move(fn);
}

void SourceModel::setSourceEnabled(const QString &id, bool enabled)
{
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(),
                                 [&](const Row &r) { return r.id == id; });
    if (it == m_rows.cend()) {
        Q_EMIT sourceToggleFinished(false, QStringLiteral("Unknown source: %1").arg(id), id, enabled);
        return;
    }
    if (it->enabled == enabled) {
        Q_EMIT sourceToggleFinished(true, {}, id, enabled);
        return;
    }

    m_pendingToggleId = id;
    m_pendingToggleEnabled = enabled;
    Row row = *it; // copy for the worker thread
    if (!m_toggleFn) {
        m_toggleFn = [](const Row &r, bool enable) -> ToggleResult {
            switch (r.kind) {
            case Kind::FlatpakRemote: {
                // user installation first: no privileges, no prompt
                QString error;
                if (Catalog::flatpakSetRemoteEnabled(r.id, enable, &error, /*allowSystem=*/false)) {
                    return {true, {}};
                }
                // system remote: helper (shared auth_admin_keep window) or
                // fall back to libflatpak, whose own polkit action prompts
                ToggleResult viaHelper;
                if (helperSetRemoteEnabled(r.id, enable, &viaHelper)) {
                    return viaHelper;
                }
                if (Catalog::flatpakSetRemoteEnabled(r.id, enable, &error, /*allowSystem=*/true)) {
                    return {true, {}};
                }
                return {false, error};
            }
            case Kind::RpmRepo:
                return pkSetRepoEnabled(r.id, enable);
            }
            return {false, QStringLiteral("Unsupported source kind")};
        };
    }
    // backend call on a worker thread; the result is applied on the home
    // thread by the watcher (DBUS round-trips may block on polkit)
    m_toggleWatcher.setFuture(QtConcurrent::run([fn = m_toggleFn, row, enabled]() -> ToggleResult {
        return fn(row, enabled);
    }));
}

QString SourceModel::sortModeName() const
{
    return m_sortMode == SortMode::LastRefresh ? QStringLiteral("LastRefresh")
                                               : QStringLiteral("Name");
}

void SourceModel::setSortModeByName(const QString &modeName)
{
    const SortMode mode = modeName == QLatin1String("LastRefresh")
        ? SortMode::LastRefresh
        : SortMode::Name;
    if (mode == m_sortMode)
        return;
    m_sortMode = mode;
    Q_EMIT sortModeChanged();
    resort();
}

bool SourceModel::sortAscending() const
{
    return m_sortAscending;
}

void SourceModel::setSortAscending(bool ascending)
{
    if (ascending == m_sortAscending)
        return;
    m_sortAscending = ascending;
    Q_EMIT sortAscendingChanged();
    resort();
}

void SourceModel::toggleSortDirection()
{
    setSortAscending(!m_sortAscending);
}

void SourceModel::resort()
{
    // lastRefresh is a display string; sort by name for determinism when it
    // cannot be parsed — honest fallback instead of a fake timestamp
    std::stable_sort(m_rows.begin(), m_rows.end(),
                     [this](const Row &a, const Row &b) {
                         if (m_sortMode == SortMode::LastRefresh) {
                             const qint64 ta = parseRefreshSeconds(a.lastRefresh);
                             const qint64 tb = parseRefreshSeconds(b.lastRefresh);
                             if (ta != tb)
                                 return m_sortAscending ? ta < tb : ta > tb;
                             return false;
                         }
                         const int c = a.name.compare(b.name, Qt::CaseInsensitive);
                         return m_sortAscending ? c < 0 : c > 0;
                     });
    if (!m_rows.isEmpty()) {
        beginResetModel();
        endResetModel();
    }
}

void SourceModel::applyRows(const QList<Row> &rows)
{
    beginResetModel();
    m_rows = rows;
    endResetModel();
    resort();
    Q_EMIT countChanged();
    if (!m_loaded) {
        m_loaded = true;
        Q_EMIT loadedChanged();
    }
}

int SourceModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant SourceModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) {
        return {};
    }
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case IdRole: return row.id;
    case NameRole: return row.name;
    case KindRole: return QVariant::fromValue(row.kind);
    case EnabledRole: return row.enabled;
    case OriginUrlRole: return row.originUrl;
    case AppStreamCoverageRole: return row.appstreamCoverage;
    case LastRefreshRole: return row.lastRefresh;
    }
    return {};
}

QHash<int, QByteArray> SourceModel::roleNames() const
{
    return {
        {IdRole, "id"},
        {NameRole, "name"},
        {KindRole, "kind"},
        {EnabledRole, "enabled"},
        {OriginUrlRole, "originUrl"},
        {AppStreamCoverageRole, "appstreamCoverage"},
        {LastRefreshRole, "lastRefresh"},
    };
}

void SourceModel::loadFixtures()
{
    m_rows.append({QStringLiteral("fedora"), QStringLiteral("Fedora 45"),
                   Kind::RpmRepo, true, QStringLiteral("https://mirrors.fedoraproject.org/metalink?repo=fedora-45"),
                   true, QStringLiteral("Fixture: 2 h ago")});
    m_rows.append({QStringLiteral("fedora-updates"), QStringLiteral("Fedora 45 Updates"),
                   Kind::RpmRepo, true, QStringLiteral("https://mirrors.fedoraproject.org/metalink?repo=updates-released-f45"),
                   true, QStringLiteral("Fixture: 2 h ago")});
    m_rows.append({QStringLiteral("rpmfusion"), QStringLiteral("RPM Fusion for Fedora 45"),
                   Kind::RpmRepo, true, QStringLiteral("https://mirrors.rpmfusion.org"),
                   true, QStringLiteral("Fixture: 3 h ago")});
    m_rows.append({QStringLiteral("flathub"), QStringLiteral("Flathub"),
                   Kind::FlatpakRemote, true, QStringLiteral("https://dl.flathub.org/repo/"),
                   true, QStringLiteral("Fixture: 1 h ago")});
    m_rows.append({QStringLiteral("flathub-beta"), QStringLiteral("Flathub Beta"),
                   Kind::FlatpakRemote, false, QStringLiteral("https://dl.flathub.org/beta-repo/"),
                   true, QStringLiteral("Fixture: never")});
}
