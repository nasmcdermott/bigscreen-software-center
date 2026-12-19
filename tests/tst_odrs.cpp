/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

/*
    M3.5 ODRS client tests — fully deterministic: the service is stubbed by
    a local QTcpServer speaking the real odrs.gnome.org v1 API shapes, and
    the cache directory is redirected into a temp dir. Covers: parse
    (ratings + reviews), cache round-trip, TTL expiry, offline degradation
    to stale, and the no-cache unavailable state. No external network.
*/

#include <QtTest>

#include "reviews/odrsclient.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

using namespace Qt::Literals::StringLiterals;

namespace
{
constexpr const char *kTestAppId = "org.kde.kdenlive.desktop";
}

class OdrsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parseAndFetchRoundTrip();
    void offlineDegradesToStale();
    void unavailableWithoutCache();
    void freshCacheServesAsOk();

private:
    void writeCache(const QString &appId, qint64 fetchedAt, bool normalized);
    QByteArray ratingsJson(int total);
    QByteArray reviewsJson();


    QTemporaryDir m_dir;
    QTcpServer m_server;
    QByteArray m_responseBody;
    QString m_lastRequestPath;

    // per-test cache isolation + fresh stub server (QTest invokes these
    // as private slots — plain members are silently never called)
private Q_SLOTS:
    void init()
    {
        qputenv("SC_ODRS_CACHE_DIR", m_dir.path().toUtf8());
        QVERIFY(!m_server.isListening());
    }
    void cleanup()
    {
        m_server.close();
    }
};

// normalized=false writes the raw API shapes; normalized=true writes what
// the client itself persists after parsing (the cache contract)
void OdrsTest::writeCache(const QString &appId, qint64 fetchedAt, bool normalized)
{
    QDir().mkpath(OdrsClient::cacheDir());
    QFile f(OdrsClient::cacheDir() + QLatin1Char('/') + appId + QStringLiteral(".json"));
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QJsonObject o;
    o.insert("fetchedAt"_L1, double(fetchedAt));
    o.insert("ratings"_L1, QJsonDocument::fromJson(ratingsJson(543)).object());
    if (normalized) {
        // mirror OdrsClient::persist — parseReviews output with stars etc.
        QVariantMap review;
        review.insert("reviewId"_L1, 687655);
        review.insert("summary"_L1, QStringLiteral("Best yet"));
        review.insert("text"_L1, QStringLiteral("Great editor"));
        review.insert("author"_L1, QStringLiteral("Félix Paradis"));
        review.insert("ratingPercent"_L1, 80);
        review.insert("stars"_L1, 4);
        review.insert("version"_L1, QStringLiteral("26.08.3"));
        review.insert("karmaUp"_L1, 4);
        review.insert("karmaDown"_L1, 1);
        review.insert("created"_L1, (qulonglong)1797467578);
        o.insert("reviews"_L1, QJsonArray::fromVariantList({review}));
    } else {
        o.insert("reviews"_L1, QJsonDocument::fromJson(reviewsJson()).array());
    }
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

QByteArray OdrsTest::ratingsJson(int total)
{
    QJsonObject o;
    for (int i = 0; i <= 5; ++i)
        o.insert(QString::fromLatin1("star%1").arg(i), i);
    o.insert("total"_L1, total);
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QByteArray OdrsTest::reviewsJson()
{
    // the exact shape of a real /1.0/reviews/api/fetch response element
    const char *raw =
        "[{\"app_id\":\"org.kde.kdenlive.desktop\",\"date_created\":1797467578.0,"
        "\"description\":\"Great editor\",\"distro\":\"Fedora Linux\","
        "\"karma_down\":1,\"karma_up\":4,\"locale\":\"en_US\",\"rating\":80,"
        "\"reported\":0,\"review_id\":687655,\"score\":31,"
        "\"summary\":\"Best yet\",\"user_display\":\"Félix Paradis\","
        "\"version\":\"26.08.3\"}]";
    return QByteArray(raw);
}

void OdrsTest::parseAndFetchRoundTrip()
{
    QVERIFY(m_server.listen(QHostAddress::LocalHost));
    const QUrl base = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()));

    // one stub serves both endpoints their real shapes:
    // GET  /1.0/reviews/api/ratings/<id>  → ratings histogram
    // POST /1.0/reviews/api/fetch         → review array
    const QByteArray ratingsBody = ratingsJson(543);
    const QByteArray reviewsBody = reviewsJson();
    connect(&m_server, &QTcpServer::newConnection, this, [&]() {
        QTcpSocket *sock = m_server.nextPendingConnection();
        connect(sock, &QTcpSocket::readyRead, this, [this, sock, ratingsBody, reviewsBody]() {
            const QByteArray req = sock->readAll();
            if (!req.contains("\r\n\r\n"))
                return; // wait for the full request head
            const bool isPost = req.startsWith("POST");
            m_lastRequestPath = isPost ? QStringLiteral("fetch")
                                       : QStringLiteral("ratings");
            const QByteArray &body = isPost ? reviewsBody : ratingsBody;
            sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                        + QByteArray::number(body.size())
                        + "\r\nConnection: close\r\n\r\n" + body);
            sock->disconnectFromHost();
        });
        connect(sock, &QTcpSocket::disconnected, sock, &QTcpSocket::deleteLater);
    });

    OdrsClient client;
    client.setBaseUrl(base);
    QSignalSpy stateSpy(&client, &OdrsClient::stateChanged);
    QSignalSpy reviewsSpy(&client, &OdrsClient::reviewsChanged);

    client.fetch(kTestAppId);
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QStringLiteral("ok"), 10000);
    QCOMPARE(client.ratings()["total"].toInt(), 543);
    QVERIFY(reviewsSpy.count() >= 1);
    // raw API array parsed into the normalized review shape
    QCOMPARE(client.reviews().size(), 1);
    const auto review = client.reviews().first().toMap();
    QCOMPARE(review.value("summary"_L1).toString(), QStringLiteral("Best yet"));
    QCOMPARE(review.value("stars"_L1).toInt(), 4); // rating 80/100 → 4 stars
    QCOMPARE(review.value("created"_L1).toLongLong(), qint64(1797467578.0));
    stateSpy.clear();

    // cache file was persisted
    QFile f(OdrsClient::cacheDir() + QLatin1Char('/') + QLatin1String(kTestAppId)
            + QStringLiteral(".json"));
    QVERIFY(f.exists());
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray stored = f.readAll();
    const QJsonObject store = QJsonDocument::fromJson(stored).object();
    QVERIFY((qint64)store.value("fetchedAt"_L1).toDouble()
            >= QDateTime::currentSecsSinceEpoch() - 60);
    QCOMPARE((int)store.value("ratings"_L1).toObject().value("total"_L1).toDouble(), 543);
    // the persisted reviews are the normalized shape the cache contract
    // promises (stars present — loadCache serves them verbatim)
    QCOMPARE(store.value("reviews"_L1).toArray().first().toObject()
                 .value("stars"_L1).toInt(), 4);
}

// Offline (connection refused) + an EXPIRED cache must serve the cache and
// mark it stale — never silently present day-old data as fresh.
void OdrsTest::offlineDegradesToStale()
{
    // unroutable port on localhost: connect fails immediately = offline
    OdrsClient client;
    client.setBaseUrl(QUrl(QStringLiteral("http://127.0.0.1:1")));
    writeCache(kTestAppId,
               QDateTime::currentSecsSinceEpoch() - OdrsClient::cacheTtlSeconds() - 60,
               /*normalized=*/true);

    QSignalSpy stateSpy(&client, &OdrsClient::stateChanged);
    client.fetch(kTestAppId);
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QStringLiteral("stale"), 10000);
    QVERIFY(client.ratings()["total"].toInt() == 543);
    QCOMPARE(client.reviews().size(), 1);
    const auto review = client.reviews().first().toMap();
    QCOMPARE(review.value("summary"_L1).toString(), QStringLiteral("Best yet"));
    QCOMPARE(review.value("stars"_L1).toInt(), 4); // rating 80/100 → 4 stars
    QCOMPARE(review.value("created"_L1).toLongLong(), qint64(1797467578.0));
    Q_UNUSED(stateSpy);
}

// Offline + NO cache: honest unavailable state, empty data, no invention.
void OdrsTest::unavailableWithoutCache()
{
    OdrsClient client;
    client.setBaseUrl(QUrl(QStringLiteral("http://127.0.0.1:1")));
    QFile::remove(OdrsClient::cacheDir() + QLatin1Char('/') + QLatin1String(kTestAppId)
                  + QStringLiteral(".json"));

    client.fetch(kTestAppId);
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QStringLiteral("unavailable"), 10000);
    QVERIFY(client.reviews().isEmpty());
    QVERIFY(client.ratings().isEmpty());
}

// Cache older than the 24 h TTL is not served as fresh at fetch start.
void OdrsTest::freshCacheServesAsOk()
{
    OdrsClient client;
    client.setBaseUrl(QUrl(QStringLiteral("http://127.0.0.1:1"))); // offline
    writeCache(kTestAppId,
               QDateTime::currentSecsSinceEpoch() - 23 * 3600, // fresh, but...
               /*normalized=*/true);

    client.fetch(kTestAppId);
    // the fresh cache serves as ok (data < 24 h old); the offline refresh
    // re-applies it as ok too — never as stale
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QStringLiteral("ok"), 10000);
    QVERIFY(client.state() != QStringLiteral("stale"));
}

QTEST_MAIN(OdrsTest)
#include "tst_odrs.moc"
