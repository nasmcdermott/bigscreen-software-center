/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "snapreader.h"

#include <QDateTime>
#include <QEventLoop>
#include <QHash>
#include <QTimer>

#include <Snapd/Category>
#include <Snapd/Client>
#include <Snapd/Request>
#include <Snapd/Snap>

namespace Catalog
{

namespace
{

constexpr int SnapConnectTimeoutMs = 10000;
constexpr int SnapQueryTimeoutMs = 30000;

QString discoverCategoryForSnap(const QString &category)
{
    static const QHash<QString, QString> categoryMap = {
        {QStringLiteral("internet"), QStringLiteral("Network")},
        {QStringLiteral("network"), QStringLiteral("Network")},
        {QStringLiteral("social"), QStringLiteral("Network")},
        {QStringLiteral("communication"), QStringLiteral("Network")},
        {QStringLiteral("media"), QStringLiteral("AudioVideo")},
        {QStringLiteral("audio"), QStringLiteral("AudioVideo")},
        {QStringLiteral("music"), QStringLiteral("AudioVideo")},
        {QStringLiteral("video"), QStringLiteral("AudioVideo")},
        {QStringLiteral("games"), QStringLiteral("Game")},
        {QStringLiteral("game"), QStringLiteral("Game")},
        {QStringLiteral("graphics"), QStringLiteral("Graphics")},
        {QStringLiteral("design"), QStringLiteral("Graphics")},
        {QStringLiteral("office"), QStringLiteral("Office")},
        {QStringLiteral("productivity"), QStringLiteral("Office")},
        {QStringLiteral("utility"), QStringLiteral("Utility")},
        {QStringLiteral("utilities"), QStringLiteral("Utility")},
        {QStringLiteral("developer-tools"), QStringLiteral("Utility")},
    };
    const QString normalized = category.trimmed().toCaseFolded();
    const auto it = categoryMap.constFind(normalized);
    return it == categoryMap.constEnd() ? category : it.value();
}

// One bounded wait per snapd request: run the request's async operation on
// the caller's thread and spin a local event loop until complete/timeout.
bool waitForRequest(QSnapdRequest *request, int timeoutMs, QString *error)
{
    if (!request) {
        if (error)
            *error = QStringLiteral("Could not start snapd query");
        return false;
    }
    QEventLoop loop;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(request, &QSnapdRequest::complete, &loop, &QEventLoop::quit);
    QObject::connect(&watchdog, &QTimer::timeout, &loop, &QEventLoop::quit);
    request->runAsync();
    watchdog.start(timeoutMs);
    loop.exec();
    watchdog.stop();
    if (!request->isFinished()) {
        if (error)
            *error = QStringLiteral("snapd query timed out");
        return false;
    }
    if (request->error() != QSnapdRequest::NoError) {
        if (error)
            *error = request->errorString().isEmpty()
                ? QStringLiteral("snapd query failed") : request->errorString();
        return false;
    }
    return true;
}

InstalledSnapRef fromSnap(QSnapdSnap *snap)
{
    InstalledSnapRef ref;
    ref.name = snap->name();
    ref.title = snap->title();
    ref.summary = snap->summary();
    ref.publisher = snap->publisherDisplayName();
    ref.version = snap->version();
    ref.channel = snap->trackingChannel();
    ref.revision = snap->revision();
    ref.iconUrl = snap->icon();
    for (int i = 0; i < snap->categoryCount(); ++i) {
        const QString category = discoverCategoryForSnap(snap->category(i)->name());
        if (!category.isEmpty() && !ref.categories.contains(category))
            ref.categories.append(category);
    }
    ref.sizeBytes = snap->installedSize();
    const QDateTime installed = snap->installDate();
    ref.installedAt = installed.isValid() ? installed.toSecsSinceEpoch() : 0;
    return ref;
}

} // namespace

bool snapInstalledRefs(QVector<InstalledSnapRef> *out, QString *error,
                       QString *updateError)
{
    if (!out)
        return false;
    out->clear();

    QSnapdClient client;
    auto *connectRequest = client.connect();
    if (!waitForRequest(connectRequest, SnapConnectTimeoutMs, error))
        return false;

    auto *snapsRequest = client.getSnaps();
    if (!waitForRequest(snapsRequest, SnapQueryTimeoutMs, error))
        return false;

    auto *refreshableRequest = client.findRefreshable();
    if (!waitForRequest(refreshableRequest, SnapQueryTimeoutMs, updateError)) {
        // Refresh discovery is a separate capability; installed state remains
        // useful and the update error is surfaced independently.
        for (int i = 0; i < snapsRequest->snapCount(); ++i) {
            QSnapdSnap *snap = snapsRequest->snap(i);
            if (snap->snapType() != QSnapdEnums::SnapTypeApp
                && snap->snapType() != QSnapdEnums::SnapTypeUnknown)
                continue;
            out->append(fromSnap(snap));
        }
        return true;
    }
    QHash<QString, InstalledSnapRef> refreshable;
    for (int i = 0; i < refreshableRequest->snapCount(); ++i) {
        InstalledSnapRef ref = fromSnap(refreshableRequest->snap(i));
        refreshable.insert(ref.name, ref);
    }

    for (int i = 0; i < snapsRequest->snapCount(); ++i) {
        QSnapdSnap *snap = snapsRequest->snap(i);
        if (snap->snapType() != QSnapdEnums::SnapTypeApp
            && snap->snapType() != QSnapdEnums::SnapTypeUnknown)
            continue;
        InstalledSnapRef ref = fromSnap(snap);
        auto it = refreshable.constFind(ref.name);
        if (it != refreshable.constEnd()) {
            ref.updateCandidate = true;
            ref.updateVersion = it->version;
            ref.updateRevision = it->revision;
        }
        out->append(std::move(ref));
    }
    return true;
}

bool snapStoreSearch(const QString &query, QVector<InstalledSnapRef> *out,
                     QString *error, int limit)
{
    if (!out || limit <= 0)
        return false;
    out->clear();

    QSnapdClient client;
    auto *connectRequest = client.connect();
    if (!waitForRequest(connectRequest, SnapConnectTimeoutMs, error))
        return false;

    const QString normalizedQuery = query.trimmed();
    // Blank search requests snapd's featured store section, not a local list.
    // Non-empty input uses snapd's server-side store search.
    auto *findRequest = normalizedQuery.isEmpty()
        ? client.findSection(QSnapdClient::None, QStringLiteral("featured"), QString())
        : client.find(normalizedQuery);
    if (!waitForRequest(findRequest, SnapQueryTimeoutMs, error))
        return false;
    const int count = qMin(findRequest->snapCount(), limit);
    out->reserve(count);
    for (int i = 0; i < count; ++i) {
        QSnapdSnap *snap = findRequest->snap(i);
        if (snap->name().isEmpty())
            continue;
        out->append(fromSnap(snap));
    }
    return true;
}

bool snapStoreFind(const QString &name, InstalledSnapRef *out, QString *error)
{
    if (!out || name.isEmpty())
        return false;

    QSnapdClient client;
    auto *connectRequest = client.connect();
    if (!waitForRequest(connectRequest, SnapConnectTimeoutMs, error))
        return false;

    auto *findRequest = client.find(QSnapdClient::MatchName, name);
    if (!waitForRequest(findRequest, SnapQueryTimeoutMs, error))
        return false;
    if (findRequest->snapCount() == 0) {
        if (error)
            *error = QStringLiteral("Snap store does not offer %1").arg(name);
        return false;
    }
    *out = fromSnap(findRequest->snap(0));
    return true;
}

} // namespace Catalog
