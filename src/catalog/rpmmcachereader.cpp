/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "rpmmcachereader.h"

#ifdef SC_HAVE_ZCK
#include <zck.h>
#endif
#include <zstd.h>

#include <fcntl.h>
#include <unistd.h>

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <algorithm>
#include <QXmlStreamReader>
#include <zlib.h>

#include <QTemporaryDir>

namespace Catalog
{

QStringList defaultRpmMdCacheDirs()
{
    // Priority order matters: the same repo id can be cached in several
    // roots, and rpmMdCandidates keeps the FIRST root that has it.
    //
    // /var/cache/PackageKit/<VERSION_ID>/metadata is what the PackageKit
    // daemon itself (hence desktop Discover and pkcon) reads, and what our
    // own "Check for updates" (RefreshCache) refreshes — always the
    // freshest snapshot. The dnf5/libdnf5 roots only update when the
    // makecache timer runs and go stale for days otherwise.
    QString pkRoot = QStringLiteral("/var/cache/PackageKit");
    QFile osFile(QStringLiteral("/etc/os-release"));
    if (osFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        while (!osFile.atEnd()) {
            const QByteArray line = osFile.readLine();
            if (line.startsWith("VERSION_ID=")) {
                const QString v = QString::fromLatin1(line.mid(11).trimmed())
                                      .remove(QLatin1Char('"'));
                if (!v.isEmpty())
                    pkRoot += QLatin1Char('/') + v + QStringLiteral("/metadata");
                break;
            }
        }
    }
    return {pkRoot, QStringLiteral("/var/cache/dnf"), QStringLiteral("/var/cache/libdnf5")};
}

namespace
{
#ifdef SC_HAVE_ZCK
// zchunk container (libzck): Fedora's main repos cache primary.xml as .zck.
// Pure local read of the already-cached file — no refresh (D3).
//
// NOTE: zck_get_length() returns the COMPRESSED data-section length on this
// zchunk version, not the decompressed size (verified: repomd open-size
// 191MB vs length 36MB) — so we stream until zck_read() reports exhaustion
// instead of pre-reserving "the" length.
bool inflateZck(const QString &path, QByteArray *out, QString *error)
{
    const int fd = open(path.toUtf8().constData(), O_RDONLY);
    if (fd < 0) {
        if (error)
            *error = QStringLiteral("cannot open %1").arg(path);
        return false;
    }
    zckCtx *zck = zck_create();
    if (!zck || !zck_init_read(zck, fd)) {
        zck_free(&zck);
        close(fd);
        if (error)
            *error = QStringLiteral("zck_init_read failed for %1").arg(path);
        return false;
    }

    QByteArray chunk;
    chunk.resize(1 << 20);
    bool ok = true;
    for (;;) {
        const ssize_t r = zck_read(zck, chunk.data(), chunk.size());
        if (r < 0) {
            if (error)
                *error = QStringLiteral("zck_read failed for %1 (error flag=%2)")
                             .arg(path)
                             .arg(zck_is_error(zck));
            ok = false;
            break;
        }
        if (r == 0)
            break; // decompressed stream exhausted
        out->append(chunk.constData(), r);
    }
    zck_free(&zck);
    close(fd);
    return ok;
}
#endif

// whole-file zstd decompress (primary.xml.zst — libdnf5/dnf5 ≥ 5.2 cache
// format). Streaming: libdnf5 zst files are multi-frame, so the frame
// content size is "unknown" and one-shot ZSTD_decompress cannot be used.
bool inflateZstd(const QString &path, QByteArray *out, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot open %1").arg(path);
        return false;
    }
    const QByteArray compressed = f.readAll();
    f.close();

    ZSTD_DStream *ds = ZSTD_createDStream();
    if (!ds) {
        if (error)
            *error = QStringLiteral("ZSTD_createDStream failed");
        return false;
    }
    if (ZSTD_initDStream(ds) != 0 /* zero on first call is expected */) {
        // init returns the suggested first-read size; nothing to fail on
    }
    size_t srcPos = 0;
    QByteArray inChunk, outChunk;
    inChunk.resize(1 << 18);
    outChunk.resize(1 << 20);
    bool ok = true;
    while (srcPos < size_t(compressed.size())) {
        const size_t inLeft = qMin(size_t(inChunk.size()),
                                   size_t(compressed.size()) - srcPos);
        memcpy(inChunk.data(), compressed.constData() + srcPos, inLeft);
        ZSTD_inBuffer in = { inChunk.constData(), inLeft, 0 };
        for (;;) {
            ZSTD_outBuffer outBuf = { outChunk.data(), outChunk.size(), 0 };
            const size_t ret = ZSTD_decompressStream(ds, &outBuf, &in);
            if (ZSTD_isError(ret)) {
                if (error)
                    *error = QStringLiteral("zstd decompress failed for %1: %2")
                                 .arg(path, ZSTD_getErrorName(ret));
                ok = false;
                break;
            }
            out->append(outChunk.constData(), size_t(outBuf.pos));
            if (outBuf.pos < outChunk.size())
                break; // needs more input
        }
        if (!ok)
            break;
        if (out->size() > (1ULL << 31)) {
            if (error)
                *error = QStringLiteral("zstd output too large for %1").arg(path);
            ok = false;
            break;
        }
        srcPos += in.pos;
    }
    ZSTD_freeDStream(ds);
    return ok;
}

// whole-file gzip inflate (primary.xml.gz); returns false on malformed data
bool inflateGzip(const QString &path, QByteArray *out, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot open %1").arg(path);
        return false;
    }
    const QByteArray compressed = f.readAll();
    f.close();

    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    // windowBits 16+MAX_WBITS enables gzip decoding
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        if (error)
            *error = QStringLiteral("inflateInit failed for %1").arg(path);
        return false;
    }
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.constData()));
    zs.avail_in = compressed.size();

    QByteArray chunk;
    chunk.resize(1 << 20);
    int ret = Z_OK;
    do {
        zs.next_out = reinterpret_cast<Bytef *>(chunk.data());
        zs.avail_out = chunk.size();
        ret = inflate(&zs, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END && ret != Z_BUF_ERROR) {
            inflateEnd(&zs);
            if (error)
                *error = QStringLiteral("inflate failed for %1 (%2)").arg(path).arg(ret);
            return false;
        }
        if (ret == Z_BUF_ERROR && zs.avail_in == 0) {
            // truncated stream: input exhausted without Z_STREAM_END
            inflateEnd(&zs);
            if (error)
                *error = QStringLiteral("truncated gzip stream in %1").arg(path);
            return false;
        }
        out->append(chunk.constData(), chunk.size() - zs.avail_out);
    } while (ret != Z_STREAM_END);
    inflateEnd(&zs);
    return true;
}

// dnf5 cache dirs are "<repoid>-<hash>"; strip a trailing hex hash segment
QString repoIdForDir(const QString &dirName)
{
    static const QRegularExpression hashSuffix(
        QStringLiteral("-(?:[0-9a-f]{8,32})$"), QRegularExpression::CaseInsensitiveOption);
    QString id = dirName;
    id.remove(hashSuffix);
    return id;
}

// locate the locally cached primary.xml for a repo's repodata dir; returns
// an empty string when not cached (dnf: "primary.xml.gz", dnf5:
// "<sha256>-primary.xml.zck")
QString findCachedPrimary(const QString &repodataDir, bool *isZck)
{
    QDir rd(repodataDir);
    if (!rd.exists())
        return QString();
    const auto zckFiles =
        rd.entryList(QStringList{QStringLiteral("*primary.xml.zck")}, QDir::Files);
    const auto zstFiles =
        rd.entryList(QStringList{QStringLiteral("*primary.xml.zst")}, QDir::Files);
    const auto gzFiles =
        rd.entryList(QStringList{QStringLiteral("*primary.xml.gz")}, QDir::Files);
    if (!zckFiles.isEmpty()) {
        *isZck = true;
        return repodataDir + QLatin1Char('/') + zckFiles.first();
    }
    if (!zstFiles.isEmpty()) {
        *isZck = false;
        return repodataDir + QLatin1Char('/') + zstFiles.first();
    }
    if (!gzFiles.isEmpty()) {
        *isZck = false;
        return repodataDir + QLatin1Char('/') + gzFiles.first();
    }
    return QString(); // primary not cached in this repo (plan §7)
}
} // namespace

QVector<RpmRepoCacheState> rpmRepoCacheStates(const QStringList &cacheDirs)
{
    // the same repo id can have several hash dirs (old + current metadata);
    // one Sources row per repo id, primaryCached OR-ed over its dirs
    QHash<QString, bool> byRepo;
    for (const QString &cacheDir : cacheDirs) {
        QDir dir(cacheDir);
        if (!dir.exists())
            continue;
        const auto entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &sub : entries) {
            if (sub.startsWith(QLatin1String("@commandline")))
                continue; // locally built packages, no repository
            const QString repodataDir =
                cacheDir + QLatin1Char('/') + sub + QStringLiteral("/repodata");
            bool isZck = false;
            const bool cached = !findCachedPrimary(repodataDir, &isZck).isEmpty();
            const QString repoId = repoIdForDir(sub);
            // dirs without a cached primary stay listed: "metadata not
            // cached" on the Sources page (plan §7 row 3)
            byRepo[repoId] = byRepo.value(repoId, false) || cached;
        }
    }
    QVector<RpmRepoCacheState> out;
    out.reserve(byRepo.size());
    for (auto it = byRepo.constBegin(); it != byRepo.constEnd(); ++it) {
        RpmRepoCacheState st;
        st.repoId = it.key();
        st.primaryCached = it.value();
        out.append(st);
    }
    std::sort(out.begin(), out.end(),
              [](const RpmRepoCacheState &a, const RpmRepoCacheState &b) {
                  return a.repoId < b.repoId;
              });
    return out;
}

QVector<RpmCandidate> rpmMdCandidates(const QStringList &cacheDirs, QString *error)
{
    QVector<RpmCandidate> out;
    bool anyParsed = false;
    // the same repo id can be cached in several roots (PackageKit, dnf5,
    // libdnf5); the first root wins so a stale older snapshot can never
    // shadow the fresh one
    QSet<QString> seenRepoIds;

    for (const QString &cacheDir : cacheDirs) {
        QDir dir(cacheDir);
        if (!dir.exists())
            continue;
        const auto entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &sub : entries) {
            if (sub.startsWith(QLatin1String("@commandline")))
                continue; // locally built packages, no repository
            const QString repoId = repoIdForDir(sub);
            if (seenRepoIds.contains(repoId))
                continue; // fresher snapshot from an earlier root already wins
            const QString repodataDir =
                cacheDir + QLatin1Char('/') + sub + QStringLiteral("/repodata");
            bool isZck = false;
            const QString primary = findCachedPrimary(repodataDir, &isZck);
            if (primary.isEmpty())
                continue; // primary not cached in this repo (plan §7)
            seenRepoIds.insert(repoId);

            QByteArray xml;
            QString parseError;
            bool inflated = false;
#ifdef SC_HAVE_ZCK
            inflated = isZck ? inflateZck(primary, &xml, &parseError) : false;
#endif
            if (!inflated && !isZck) {
                // both zstd and gzip primaries are plain whole-file inflates
                inflated = primary.endsWith(QLatin1String(".zst"))
                               ? inflateZstd(primary, &xml, &parseError)
                               : inflateGzip(primary, &xml, &parseError);
            }
            if (!inflated) {
                if (error)
                    *error = parseError; // last per-repo error surfaces
                continue;
            }

            QXmlStreamReader xmlReader(xml);
            RpmCandidate current;
            bool inPackage = false;
            while (!xmlReader.atEnd()) {
                const auto type = xmlReader.readNext();
                if (type == QXmlStreamReader::StartElement) {
                    if (xmlReader.name() == QLatin1String("package")) {
                        inPackage = true;
                        current = RpmCandidate{};
                        current.repo = repoId;
                    } else if (inPackage && xmlReader.name() == QLatin1String("name")) {
                        current.name = xmlReader.readElementText().trimmed();
                    } else if (inPackage && xmlReader.name() == QLatin1String("arch")) {
                        current.arch = xmlReader.readElementText().trimmed();
                    } else if (inPackage && xmlReader.name() == QLatin1String("version")) {
                        const QString epoch =
                            xmlReader.attributes().value(QLatin1String("epoch")).toString();
                        const QString ver =
                            xmlReader.attributes().value(QLatin1String("ver")).toString();
                        const QString rel =
                            xmlReader.attributes().value(QLatin1String("rel")).toString();
                        current.version =
                            (epoch.isEmpty() || epoch == QLatin1String("0"))
                                ? QStringLiteral("%1-%2").arg(ver, rel)
                                : QStringLiteral("%1:%2-%3").arg(epoch, ver, rel);
                    }
                } else if (type == QXmlStreamReader::EndElement
                           && xmlReader.name() == QLatin1String("package")) {
                    inPackage = false;
                    if (!current.name.isEmpty())
                        out.append(current);
                }
            }
            if (xmlReader.hasError()) {
                if (error)
                    *error = QStringLiteral("parse error in %1: %2")
                                 .arg(primary, xmlReader.errorString());
                continue; // per-repo tolerance (plan §7)
            }
            anyParsed = true;
        }
    }

    if (!anyParsed) {
        if (error && error->isEmpty())
            *error = QStringLiteral("no rpm-md metadata caches found");
        return out; // empty: availability unknown (plan §7), not fatal upstream
    }
    return out;
}

} // namespace Catalog
