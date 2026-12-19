/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "appicons.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>

using namespace Qt::Literals::StringLiterals;

namespace {

// smallest icon size worth loading for a card tile; larger files are
// scaled by the QML side
constexpr int kMinIconPx = 48;
constexpr int kDefaultIconPx = 128;

QImage firstReadableImage(const QStringList &paths, int requestHeight)
{
    for (const QString &path : paths) {
        if (!QFileInfo::exists(path))
            continue;
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QSize native = reader.size();
        if (native.isValid() && native.width() >= kMinIconPx && requestHeight > 0
            && native.width() > requestHeight * 4) {
            // avoid decoding absurdly large sources twice: let the reader
            // downscale in one step
            reader.setScaledSize(QSize(requestHeight, requestHeight));
        }
        const QImage img = reader.read();
        if (!img.isNull())
            return img;
    }
    return {};
}

} // namespace

CatalogIconProvider::CatalogIconProvider(QObject *parent)
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

void CatalogIconProvider::setIconIndex(QHash<QString, IconSource> index)
{
    auto snapshot = std::make_shared<const QHash<QString, IconSource>>(
        std::move(index));
    QMutexLocker lock(&m_mutex);
    m_index = std::move(snapshot);
}

QHash<QString, CatalogIconProvider::IconSource>
CatalogIconProvider::indexFromIdentities(const QVector<Catalog::AppIdentity> &identities)
{
    QHash<QString, IconSource> out;
    out.reserve(identities.size());
    for (const Catalog::AppIdentity &ai : identities) {
        if (ai.iconThemeNames.isEmpty() && ai.iconFilePaths.isEmpty())
            continue; // nothing to serve; QML shows the letter tile
        IconSource src;
        src.filePaths = ai.iconFilePaths;
        src.themeNames = ai.iconThemeNames;
        src.name = ai.name;
        out.insert(ai.id, std::move(src));
    }
    return out;
}

QImage CatalogIconProvider::resolveImage(const IconSource &source, int requestHeight)
{
    // 1. local files (AppStream Local/Cached icons)
    const QImage file = firstReadableImage(source.filePaths,
                                           requestHeight > 0 ? requestHeight
                                                             : kDefaultIconPx);
    if (!file.isNull())
        return file;

    // 2. theme icons (AppStream Stock icons)
    for (const QString &name : source.themeNames) {
        const QIcon icon = QIcon::fromTheme(name);
        if (!icon.isNull()) {
            const int px = requestHeight > 0 ? qMax(requestHeight, kMinIconPx)
                                             : kDefaultIconPx;
            return icon.pixmap(px, px).toImage();
        }
    }
    return {};
}

QImage CatalogIconProvider::requestImage(const QString &id, QSize *size,
                                         const QSize &requestedSize)
{
    QMutexLocker lock(&m_mutex);
    const auto snapshot = m_index;
    lock.unlock();

    // ids may carry a cache-buster query ("?v=N") appended by QML to force
    // re-requests after the index snapshot lands
    const QString key = id.left(id.indexOf('?'));
    const IconSource empty;
    const IconSource &src = snapshot ? snapshot->value(key, empty) : empty;

    const int requestHeight = requestedSize.height() > 0 ? requestedSize.height()
                                                         : requestedSize.width();
    QImage img = resolveImage(src, requestHeight);
    if (size)
        *size = img.size();
    return img;
}
