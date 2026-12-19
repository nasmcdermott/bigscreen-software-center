/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

/*
    FeaturedModel tests — fully deterministic: the service is stubbed by a
    local QTcpServer serving the real autoconfig.kde.org/discover
    featured-5.9.json shape (a plain JSON array of appstream:// URIs), and
    the cache directory is redirected into a temp dir. Covers: fetch +
    appstream:// id parsing, cache round-trip, TTL expiry, offline
    degradation to stale, and the no-cache unavailable state. No external
    network.
*/

#include <QtTest>

#include "featured/featuredmodel.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

using namespace Qt::Literals::StringLiterals;

class FeaturedTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void fetchParsesAppstreamUris();
    void offlineDegradesToStale();
    void unavailableWithoutCache();
    void freshCacheServesAsOk();

private:
    void writeCache(qint64 fetchedAt);
    QByteArray featuredJson();

    QTemporaryDir m_dir;
    QTcpServer m_server;
    QUrl m_deadBase;

private Q_SLOTS:
    void init()
    {
        qputenv("SC_FEATURED_CACHE_DIR", m_dir.path().toUtf8());
        QVERIFY(!m_server.isListening());
        // per-test cache isolation
        QDir(FeaturedModel::cacheDir()).removeRecursively();
        // deterministic unreachable base URL: tests that don't start the
        // stub server must never touch the real autoconfig.kde.org
        m_deadBase = QUrl(QStringLiteral("http://127.0.0.1:1"));
    }
    void cleanup()
    {
        m_server.close();
    }
};

void FeaturedTest::writeCache(qint64 fetchedAt)
{
    QDir().mkpath(FeaturedModel::cacheDir());
    QFile f(FeaturedModel::cacheDir() + QStringLiteral("/featured-5.9.json"));
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QJsonObject o;
    o.insert("fetchedAt"_L1, double(fetchedAt));
    o.insert("ids"_L1,
             QJsonArray{QStringLiteral("appstream://org.kde.krita"),
                        QStringLiteral("org.kde.kdenlive.desktop")});
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

QByteArray FeaturedTest::featuredJson()
{
    // the exact shape served by https://autoconfig.kde.org/discover/
    // featured-5.9.json (verified live 2026-12-19)
    const char *raw =
        "[\"appstream://org.kde.kolourpaint.desktop\","
        "\"appstream://org.kde.kate.desktop\","
        "\"appstream://org.kde.krita\","
        "\"appstream://org.kde.gcompris.desktop\"]";
    return QByteArray(raw);
}

void FeaturedTest::fetchParsesAppstreamUris()
{
    QVERIFY(m_server.listen(QHostAddress::LocalHost));
    const QUrl base = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()));

    connect(&m_server, &QTcpServer::newConnection, this, [&]() {
        QTcpSocket *sock = m_server.nextPendingConnection();
        connect(sock, &QTcpSocket::readyRead, this, [this, sock]() {
            const QByteArray req = sock->readAll();
            if (!req.contains("\r\n\r\n"))
                return; // wait for the full request head
            QVERIFY2(req.contains("GET /featured-5.9.json"),
                     req.constData());
            const QByteArray &body = featuredJson();
            sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                        + QByteArray::number(body.size())
                        + "\r\nConnection: close\r\n\r\n" + body);
            sock->disconnectFromHost();
        });
        connect(sock, &QTcpSocket::disconnected, sock, &QTcpSocket::deleteLater);
    });

    FeaturedModel model;
    model.setBaseUrl(base);
    QSignalSpy idsSpy(&model, &FeaturedModel::idsChanged);

    model.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("ok"), 10000);
    // ids in JSON order, appstream:// prefix stripped
    QCOMPARE(model.ids().size(), 4);
    QCOMPARE(model.ids().first().toString(), QStringLiteral("org.kde.kolourpaint.desktop"));
    QCOMPARE(model.ids().last().toString(), QStringLiteral("org.kde.gcompris.desktop"));
    QVERIFY(idsSpy.count() >= 1);

    // cache file was persisted
    QFile f(FeaturedModel::cacheDir() + QStringLiteral("/featured-5.9.json"));
    QVERIFY(f.exists());
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QJsonObject stored = QJsonDocument::fromJson(f.readAll()).object();
    QVERIFY(stored.value("fetchedAt"_L1).toDouble() > 0);
    QCOMPARE(stored.value("ids"_L1).toArray().size(), 4);

    // a fresh cache means the NEXT refresh serves locally without network
    QVERIFY(m_server.isListening());
    m_server.close(); // network down from here
    FeaturedModel offline;
    offline.setBaseUrl(base);
    offline.refresh();
    QTRY_COMPARE_WITH_TIMEOUT(offline.state(), QStringLiteral("ok"), 5000);
    QCOMPARE(offline.ids().size(), 4);
}

void FeaturedTest::offlineDegradesToStale()
{
    // expired cache + network failure -> stale ids, not invented ones
    writeCache(QDateTime::currentSecsSinceEpoch()
               - FeaturedModel::cacheTtlSeconds() - 60);

    FeaturedModel model;
    model.setBaseUrl(m_deadBase);
    model.refresh(); // no server up: connection refused
    QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("stale"), 10000);
    QCOMPARE(model.ids().size(), 2);
    QCOMPARE(model.ids().first().toString(), QStringLiteral("org.kde.krita"));
    QCOMPARE(model.ids().last().toString(), QStringLiteral("org.kde.kdenlive.desktop"));
}

void FeaturedTest::unavailableWithoutCache()
{
    FeaturedModel model;
    model.setBaseUrl(m_deadBase);
    model.refresh(); // no server, no cache
    QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("unavailable"), 10000);
    QVERIFY(model.ids().isEmpty());
}

void FeaturedTest::freshCacheServesAsOk()
{
    writeCache(QDateTime::currentSecsSinceEpoch()); // fresh

    FeaturedModel model;
    model.setBaseUrl(m_deadBase);
    model.refresh(); // no server needed
    QCOMPARE(model.state(), QStringLiteral("ok"));
    QCOMPARE(model.ids().size(), 2);
}

QTEST_GUILESS_MAIN(FeaturedTest)
#include "tst_featured.moc"
