/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    SnapIconFetcher — turns snapd icon URLs into cached local icon files.

    Pure snap identities carry their snapd-provided icon URL in
    AppIdentity::snapIconUrl (AppStream-claimed identities have pool icons
    and are skipped). The fetcher watches the store, downloads each missing
    icon once into a per-user disk cache, records the file in the
    identity's iconFilePaths, and emits identityIconChanged so the owner can
    refresh the QML image provider snapshot.

    All work happens on the owning (GUI) thread: downloads are asynchronous,
    store updates are granular addOrUpdateIdentity calls. Repeated
    identityChanged deliveries are idempotent — identities with icon files
    are never re-fetched.
*/

#include "snapiconfetcher.h"

#include "catalogstore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

using namespace Qt::Literals::StringLiterals;

namespace Catalog
{

SnapIconFetcher::SnapIconFetcher(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
}

void SnapIconFetcher::setStore(CatalogStore *store)
{
    if (m_store == store)
        return;
    if (m_store)
        disconnect(m_store, nullptr, this, nullptr);
    m_store = store;
    if (m_store) {
        connect(m_store, &CatalogStore::identityAdded,
                this, &SnapIconFetcher::onIdentityChanged);
        connect(m_store, &CatalogStore::identityChanged,
                this, &SnapIconFetcher::onIdentityChanged);
        // identities may appear with a full batch swap before any signal
        // consumer ran; sweep once on the next event loop turn
        QMetaObject::invokeMethod(this, &SnapIconFetcher::sweep, Qt::QueuedConnection);
    }
}

QString SnapIconFetcher::cacheDir() const
{
    return m_cacheDir;
}

void SnapIconFetcher::setCacheDir(const QString &dir)
{
    m_cacheDir = dir;
}

void SnapIconFetcher::onIdentityChanged(const QString &id)
{
    maybeFetch(id);
}

void SnapIconFetcher::sweep()
{
    if (!m_store)
        return;
    for (const Catalog::AppIdentity &ai : m_store->identities()) {
        if (ai.snapIconUrl.isEmpty() || ai.iconFilePaths.isEmpty())
            maybeFetch(ai.id);
    }
}

QString SnapIconFetcher::cachePath(const QUrl &url) const
{
    const QString key = QCryptographicHash::hash(url.toString().toUtf8(),
                                                 QCryptographicHash::Sha256)
                            .toHex();
    return QStringLiteral("%1/%2.png").arg(m_cacheDir, key);
}

void SnapIconFetcher::maybeFetch(const QString &id)
{
    if (!m_store)
        return;
    const Catalog::AppIdentity *identity = m_store->identity(id);
    if (!identity)
        return;
    // AppStream-claimed identities have pool icons; only pure snap rows
    // fetch. Anything already carrying icon files is done.
    if (!id.startsWith(u"snap:") || identity->snapIconUrl.isEmpty()
        || !identity->iconFilePaths.isEmpty())
        return;

    const QUrl url(identity->snapIconUrl);
    // local file sources (snapd relay paths or a previous download) apply
    // directly — no network
    if (url.isLocalFile() || identity->snapIconUrl.startsWith(QLatin1Char('/'))) {
        applyIcon(id, url.isLocalFile() ? url.toLocalFile() : identity->snapIconUrl);
        return;
    }
    if (!url.isValid() || (url.scheme() != u"https" && url.scheme() != u"http"))
        return;

    const QString cached = cachePath(url);
    if (QFileInfo::exists(cached)) {
        applyIcon(id, cached);
        return;
    }
    if (m_fetching.contains(id))
        return;
    m_fetching.insert(id);

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_nam->get(request);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, id, cached]() {
                m_fetching.remove(id);
                reply->deleteLater();
                if (!m_store || !m_store->identity(id))
                    return;
                // identity may have gained icons meanwhile (e.g. an
                // AppStream claim merged in) — never overwrite
                const Catalog::AppIdentity *current = m_store->identity(id);
                if (!current->iconFilePaths.isEmpty())
                    return;
                if (reply->error() != QNetworkReply::NoError)
                    return;
                const QByteArray payload = reply->readAll();
                if (payload.isEmpty())
                    return;
                QDir().mkpath(m_cacheDir);
                {
                    QFile out(cached);
                    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
                        return;
                    out.write(payload);
                }
                applyIcon(id, cached);
            });
}

void SnapIconFetcher::applyIcon(const QString &id, const QString &path)
{
    if (!m_store)
        return;
    const Catalog::AppIdentity *current = m_store->identity(id);
    if (!current || !QFileInfo::exists(path))
        return;
    // the file must decode; a corrupt download must not replace the
    // letter-tile fallback with a broken image
    QImageReader sanity(path);
    QImage decoded = sanity.read();
    if (decoded.isNull())
        return;

    Catalog::AppIdentity updated = *current;
    if (updated.iconFilePaths.contains(path))
        return;
    updated.iconFilePaths.append(path);
    m_store->addOrUpdateIdentity(updated);
    Q_EMIT identityIconChanged(id);
}

} // namespace Catalog
