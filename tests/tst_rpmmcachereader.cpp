/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    RpmMdCacheReader unit tests — synthetic rpm-md cache (gzip + real
    primary.xml structure), no host state. Gating suite.

    Note: the XML fixture is an escaped C string, not a raw string literal —
    moc's lexer mishandles raw strings and emits an empty meta-object.
*/

#include <QtTest/QtTest>

#include "catalog/rpmmcachereader.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <zlib.h>

using namespace Catalog;

namespace
{
// real rpm-md primary.xml shape (abridged)
const char *PRIMARY_XML =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<metadata xmlns=\"http://linux.duke.edu/metadata/common\" packages=\"3\">\n"
    "<package type=\"rpm\"><name>appone</name><arch>x86_64</arch>"
    "<version epoch=\"0\" ver=\"1.2.3\" rel=\"1.fc45\"/></package>\n"
    "<package type=\"rpm\"><name>appone</name><arch>x86_64</arch>"
    "<version epoch=\"0\" ver=\"1.3.0\" rel=\"1.fc45\"/></package>\n"
    "<package type=\"rpm\"><name>other</name><arch>noarch</arch>"
    "<version epoch=\"1\" ver=\"9.0\" rel=\"2.fc45\"/></package>\n"
    "</metadata>";

bool writeGzip(const QString &path, const QByteArray &data)
{
    gzFile f = gzopen(path.toUtf8().constData(), "wb");
    if (!f)
        return false;
    const int written = gzwrite(f, data.constData(), data.size());
    gzclose(f);
    return written == data.size();
}

QString makeCacheRepo(const QString &root, const QString &dirName)
{
    const QString dir = root + QLatin1Char('/') + dirName + QStringLiteral("/repodata");
    QDir().mkpath(dir);
    return dir;
}
} // namespace

class RpmMdCacheReaderTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesSyntheticCache();
    void repoIdStripsHashSuffix();
    void missingCacheIsNotFatal();
};

void RpmMdCacheReaderTest::parsesSyntheticCache()
{
    QTemporaryDir tmp;
    const QString dir = makeCacheRepo(tmp.path(), QStringLiteral("myrepo-0123456789abcdef"));
    QVERIFY(writeGzip(dir + QStringLiteral("/primary.xml.gz"), QByteArray(PRIMARY_XML)));

    QString error;
    const auto out = rpmMdCandidates({tmp.path()}, &error);
    QVERIFY2(out.size() == 3, qPrintable(error));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    int apponeNewer = 0, apponeOld = 0, other = 0;
    for (const RpmCandidate &c : out) {
        QCOMPARE(c.repo, QStringLiteral("myrepo"));
        if (c.name == QLatin1String("appone")) {
            if (c.version == QLatin1String("1.3.0-1.fc45"))
                ++apponeNewer;
            if (c.version == QLatin1String("1.2.3-1.fc45"))
                ++apponeOld;
            QCOMPARE(c.arch, QStringLiteral("x86_64"));
        }
        if (c.name == QLatin1String("other")) {
            ++other;
            QCOMPARE(c.version, QStringLiteral("1:9.0-2.fc45")); // epoch kept
            QCOMPARE(c.arch, QStringLiteral("noarch"));
        }
    }
    QCOMPARE(apponeNewer, 1);
    QCOMPARE(apponeOld, 1);
    QCOMPARE(other, 1);
}

void RpmMdCacheReaderTest::repoIdStripsHashSuffix()
{
    QTemporaryDir tmp;
    makeCacheRepo(tmp.path(), QStringLiteral("fedora-0123456789abcdef"));
    makeCacheRepo(tmp.path(), QStringLiteral("@commandline-0123456789abcdef"));
    QDir().mkpath(tmp.path() + QStringLiteral("/plainrepo/repodata"));
    QVERIFY(writeGzip(tmp.path() + QStringLiteral("/fedora-0123456789abcdef/repodata/primary.xml.gz"),
                      QByteArray(PRIMARY_XML)));
    QVERIFY(writeGzip(tmp.path() + QStringLiteral("/plainrepo/repodata/primary.xml.gz"),
                      QByteArray(PRIMARY_XML)));

    QString error;
    const auto out = rpmMdCandidates({tmp.path()}, &error);
    QVERIFY2(out.size() == 6, qPrintable(error)); // 2 commandline pkgs skipped
    bool sawFedora = false, sawPlain = false;
    for (const RpmCandidate &c : out) {
        if (c.repo == QLatin1String("fedora"))
            sawFedora = true;
        if (c.repo == QLatin1String("plainrepo"))
            sawPlain = true;
        QVERIFY(!c.repo.contains(QLatin1String("commandline")));
    }
    QVERIFY(sawFedora);
    QVERIFY(sawPlain);
}

void RpmMdCacheReaderTest::missingCacheIsNotFatal()
{
    QTemporaryDir tmp; // empty cache dir
    QString error;
    const auto out = rpmMdCandidates({tmp.path()}, &error);
    QVERIFY(out.isEmpty());
    QVERIFY(!error.isEmpty()); // availability unknown, reported (plan §7)
}

QTEST_MAIN(RpmMdCacheReaderTest)
#include "tst_rpmmcachereader.moc"
