/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include <QtTest/QtTest>

#include "catalog/catalogstore.h"

using namespace Catalog;

namespace
{
AppIdentity makeIdentity(const QString &id, const QString &name, const QString &summary)
{
    AppIdentity ai;
    ai.id = id;
    ai.quality = IdentityQuality::Strong;
    ai.name = name;
    ai.summary = summary;
    ai.appstreamCovered = true;
    return ai;
}

Artifact makeRpmArtifact(const QString &pkg, const QString &arch, const QString &repo,
                         const QString &version)
{
    Artifact a;
    a.kind = ArtifactKind::PackageKit;
    a.pkgName = pkg;
    a.arch = arch;
    a.repoId = repo;
    a.id = QStringLiteral("package:%1:%2:%3").arg(pkg, arch, repo);
    Version v;
    v.version = version;
    v.sourceId = repo;
    a.versions.append(v);
    return a;
}

Installation makeInstallation(ArtifactKind kind, const QString &artifactKey, Scope scope,
                              const QString &version)
{
    Installation inst;
    inst.kind = kind;
    inst.artifactKey = artifactKey;
    inst.scope = scope;
    inst.installedVersion = version;
    return inst;
}

class RecordSpy : public QObject
{
    Q_OBJECT
public:
    explicit RecordSpy(CatalogStore &store)
    {
        connect(&store, &CatalogStore::identityAdded, this, [this](const QString &id) {
            added.append(id);
        });
        connect(&store, &CatalogStore::identityRemoved, this, [this](const QString &id) {
            removed.append(id);
        });
        connect(&store, &CatalogStore::identityChanged, this, [this](const QString &id) {
            changed.append(id);
        });
        connect(&store, &CatalogStore::identityArtifactsChanged, this,
                [this](const QString &id) { artifactsChanged.append(id); });
        connect(&store, &CatalogStore::identityInstallationsChanged, this,
                [this](const QString &id) { installationsChanged.append(id); });
        connect(&store, &CatalogStore::catalogReloaded, this, [this]() { reloaded++; });
    }
    QStringList added, removed, changed, artifactsChanged, installationsChanged;
    int reloaded = 0;
    void clear()
    {
        added.clear();
        removed.clear();
        changed.clear();
        artifactsChanged.clear();
        installationsChanged.clear();
        reloaded = 0;
    }
};
} // namespace

class StoreTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void addEmitsIdentityAdded();
    void identicalUpdateIsNoOp();
    void metadataChangeEmitsOnlyIdentityChanged();
    void artifactChangeEmitsOnlyArtifactsChanged();
    void installationChangeEmitsOnlyInstallationsChanged();
    void removeEmitsIdentityRemoved();
    void stableInsertionOrder();
    void swapCatalogDiffs();
    void bumpRevisionBumpsAndEmits();
    void oneIdentityMultipleArtifactsAndInstallations();
    void derivedFacts();
};

void StoreTest::addEmitsIdentityAdded()
{
    CatalogStore store;
    RecordSpy spy(store);
    QVERIFY(store.addOrUpdateIdentity(makeIdentity(QStringLiteral("c1"), QStringLiteral("App One"),
                                                   QStringLiteral("Sum"))));
    QCOMPARE(spy.added, QStringList{QStringLiteral("c1")});
    QCOMPARE(store.count(), 1);
    QVERIFY(store.contains(QStringLiteral("c1")));
    QCOMPARE(store.identity(QStringLiteral("c1"))->name, QStringLiteral("App One"));
}

void StoreTest::identicalUpdateIsNoOp()
{
    CatalogStore store;
    RecordSpy spy(store);
    auto ai = makeIdentity(QStringLiteral("c1"), QStringLiteral("App One"), QStringLiteral("Sum"));
    store.addOrUpdateIdentity(ai);
    spy.clear();
    QVERIFY(!store.addOrUpdateIdentity(ai));
    QCOMPARE(spy.added.size() + spy.changed.size() + spy.artifactsChanged.size()
                 + spy.installationsChanged.size(),
             0);
    QCOMPARE(store.count(), 1);
}

void StoreTest::metadataChangeEmitsOnlyIdentityChanged()
{
    CatalogStore store;
    RecordSpy spy(store);
    store.addOrUpdateIdentity(
        makeIdentity(QStringLiteral("c1"), QStringLiteral("App One"), QStringLiteral("Sum")));
    spy.clear();

    auto ai = makeIdentity(QStringLiteral("c1"), QStringLiteral("App One"), QStringLiteral("New summary"));
    QVERIFY(store.addOrUpdateIdentity(ai));
    QCOMPARE(spy.changed, QStringList{QStringLiteral("c1")});
    QVERIFY(spy.artifactsChanged.isEmpty());
    QVERIFY(spy.installationsChanged.isEmpty());
    QVERIFY(spy.added.isEmpty());
    QCOMPARE(store.identity(QStringLiteral("c1"))->summary, QStringLiteral("New summary"));
}

void StoreTest::artifactChangeEmitsOnlyArtifactsChanged()
{
    CatalogStore store;
    RecordSpy spy(store);
    auto ai = makeIdentity(QStringLiteral("c1"), QStringLiteral("App One"), QStringLiteral("Sum"));
    store.addOrUpdateIdentity(ai);
    spy.clear();

    ai.artifacts.append(makeRpmArtifact(QStringLiteral("appone"), QStringLiteral("x86_64"),
                                        QStringLiteral("fedora"), QStringLiteral("1.0")));
    QVERIFY(store.addOrUpdateIdentity(ai));
    QCOMPARE(spy.artifactsChanged, QStringList{QStringLiteral("c1")});
    QVERIFY(spy.changed.isEmpty());
    QVERIFY(spy.installationsChanged.isEmpty());
    // in-place mutation, not re-creation: pointer identity of stored value
    // is not testable directly, but the same object must remain present
    QVERIFY(store.contains(QStringLiteral("c1")));
    QCOMPARE(store.count(), 1);
}

void StoreTest::installationChangeEmitsOnlyInstallationsChanged()
{
    CatalogStore store;
    RecordSpy spy(store);
    auto ai = makeIdentity(QStringLiteral("c1"), QStringLiteral("App One"), QStringLiteral("Sum"));
    ai.artifacts.append(makeRpmArtifact(QStringLiteral("appone"), QStringLiteral("x86_64"),
                                        QStringLiteral("fedora"), QStringLiteral("1.0")));
    store.addOrUpdateIdentity(ai);
    spy.clear();

    ai.installations.append(makeInstallation(ArtifactKind::PackageKit,
                                             QStringLiteral("package:appone:x86_64:fedora"),
                                             Scope::System, QStringLiteral("1.0")));
    QVERIFY(store.addOrUpdateIdentity(ai));
    QCOMPARE(spy.installationsChanged, QStringList{QStringLiteral("c1")});
    QVERIFY(spy.changed.isEmpty());
    QVERIFY(spy.artifactsChanged.isEmpty());
    QCOMPARE(store.identity(QStringLiteral("c1"))->installations.size(), 1);
}

void StoreTest::removeEmitsIdentityRemoved()
{
    CatalogStore store;
    RecordSpy spy(store);
    store.addOrUpdateIdentity(makeIdentity(QStringLiteral("c1"), QStringLiteral("A"), QStringLiteral("")));
    spy.clear();
    QVERIFY(store.removeIdentity(QStringLiteral("c1")));
    QCOMPARE(spy.removed, QStringList{QStringLiteral("c1")});
    QCOMPARE(store.count(), 0);
    QVERIFY(!store.removeIdentity(QStringLiteral("c1"))); // no record for unknown id
    QCOMPARE(spy.removed.size(), 1);
}

void StoreTest::stableInsertionOrder()
{
    CatalogStore store;
    store.addOrUpdateIdentity(makeIdentity(QStringLiteral("a"), QStringLiteral("A"), {}));
    store.addOrUpdateIdentity(makeIdentity(QStringLiteral("b"), QStringLiteral("B"), {}));
    store.addOrUpdateIdentity(makeIdentity(QStringLiteral("c"), QStringLiteral("C"), {}));

    // updating "a" must not move it
    auto ai = makeIdentity(QStringLiteral("a"), QStringLiteral("A2"), {});
    store.addOrUpdateIdentity(ai);
    QStringList order;
    for (const AppIdentity &id : store.identities())
        order.append(id.id);
    QCOMPARE(order, (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
}

void StoreTest::bumpRevisionBumpsAndEmits()
{
    CatalogStore store;
    store.addOrUpdateIdentity(makeIdentity(QStringLiteral("c1"), QStringLiteral("App One"),
                                           QStringLiteral("Sum")));
    const int before = store.revision();
    int emitted = 0;
    QMetaObject::Connection c = connect(&store, &CatalogStore::revisionChanged,
                                        [&emitted]() { ++emitted; });
    store.bumpRevision();
    store.bumpRevision();
    disconnect(c);
    QCOMPARE(emitted, 2);
    QCOMPARE(store.revision(), before + 2);
}

void StoreTest::swapCatalogDiffs()
{
    CatalogStore store;
    RecordSpy spy(store);
    store.addOrUpdateIdentity(makeIdentity(QStringLiteral("keep"), QStringLiteral("K"), {}));
    store.addOrUpdateIdentity(makeIdentity(QStringLiteral("drop"), QStringLiteral("D"), {}));
    spy.clear();

    QVector<AppIdentity> candidate;
    candidate.append(makeIdentity(QStringLiteral("keep"), QStringLiteral("K2"), {})); // metadata change
    candidate.append(makeIdentity(QStringLiteral("new"), QStringLiteral("N"), {}));   // addition
    // "drop" is absent -> removal
    store.swapCatalog(candidate);

    QCOMPARE(spy.removed, QStringList{QStringLiteral("drop")});
    QCOMPARE(spy.added, QStringList{QStringLiteral("new")});
    QCOMPARE(spy.changed, QStringList{QStringLiteral("keep")});
    QCOMPARE(spy.reloaded, 1);
    QCOMPARE(store.count(), 2);
    QVERIFY(store.contains(QStringLiteral("keep")));
    QVERIFY(store.contains(QStringLiteral("new")));
    QVERIFY(!store.contains(QStringLiteral("drop")));
    QCOMPARE(store.identity(QStringLiteral("keep"))->name, QStringLiteral("K2"));
}

void StoreTest::oneIdentityMultipleArtifactsAndInstallations()
{
    CatalogStore store;
    auto ai = makeIdentity(QStringLiteral("firefox"), QStringLiteral("Firefox"), QStringLiteral("Browser"));

    // two PackageKit candidates from different repos + one Flatpak artifact
    ai.artifacts.append(makeRpmArtifact(QStringLiteral("firefox"), QStringLiteral("x86_64"),
                                        QStringLiteral("fedora"), QStringLiteral("148.0")));
    ai.artifacts.append(makeRpmArtifact(QStringLiteral("firefox"), QStringLiteral("x86_64"),
                                        QStringLiteral("rpmfusion"), QStringLiteral("148.0.1")));
    Artifact flat;
    flat.kind = ArtifactKind::Flatpak;
    flat.ref = QStringLiteral("app/org.mozilla.firefox/x86_64/stable");
    flat.branch = QStringLiteral("stable");
    flat.remote = QStringLiteral("flathub");
    flat.id = QStringLiteral("flatpak:flathub:app/org.mozilla.firefox/x86_64/stable");
    ai.artifacts.append(flat);

    // the same Flatpak artifact installed in BOTH scopes
    ai.installations.append(makeInstallation(ArtifactKind::PackageKit,
                                             QStringLiteral("package:firefox:x86_64:fedora"),
                                             Scope::System, QStringLiteral("148.0")));
    ai.installations.append(
        makeInstallation(ArtifactKind::Flatpak,
                         QStringLiteral("flatpak:flathub:app/org.mozilla.firefox/x86_64/stable"),
                         Scope::System, QStringLiteral("148.0.2")));
    ai.installations.append(
        makeInstallation(ArtifactKind::Flatpak,
                         QStringLiteral("flatpak:flathub:app/org.mozilla.firefox/x86_64/stable"),
                         Scope::User, QStringLiteral("148.0.2")));

    store.addOrUpdateIdentity(ai);
    const AppIdentity *stored = store.identity(QStringLiteral("firefox"));
    QVERIFY(stored);
    QCOMPARE(stored->artifacts.size(), 3);
    QCOMPARE(stored->installations.size(), 3);
    // one artifact with two installation instances (scopes differ)
    int flatInstalls = 0;
    for (const Installation &inst : stored->installations)
        if (inst.kind == ArtifactKind::Flatpak)
            ++flatInstalls;
    QCOMPARE(flatInstalls, 2);
}

void StoreTest::derivedFacts()
{
    auto ai = makeIdentity(QStringLiteral("c1"), QStringLiteral("App"), {});
    ai.artifacts.append(makeRpmArtifact(QStringLiteral("app"), QStringLiteral("x86_64"),
                                        QStringLiteral("fedora"), QStringLiteral("2.0")));
    ai.artifacts.first().versions.first().updateCandidate = true;
    QVERIFY(!ai.hasInstallation());
    // candidate without any installation: availability, never an update offer
    QVERIFY(!ai.hasUpdate());

    ai.installations.append(makeInstallation(ArtifactKind::PackageKit,
                                             QStringLiteral("package:app:x86_64:fedora"),
                                             Scope::System, QStringLiteral("1.0")));
    QVERIFY(ai.hasInstallation());
    QVERIFY(ai.hasUpdate()); // backend-marked candidate is actionable

    // Version syntax/ordering is opaque; the backend flag remains authoritative.
    ai.installations.first().installedVersion = QStringLiteral("2.0");
    QVERIFY(ai.hasUpdate());
    ai.installations.first().installedVersion = QStringLiteral("3.0");
    QVERIFY(ai.hasUpdate());
    ai.artifacts.first().versions.first().updateCandidate = false;
    QVERIFY(!ai.hasUpdate());

    // uninstalled second artifact must not create an update offer
    Artifact second = makeRpmArtifact(QStringLiteral("appdata"), QStringLiteral("x86_64"),
                                      QStringLiteral("fedora"), QStringLiteral("9.9"));
    ai.artifacts.append(second);
    QVERIFY(!ai.hasUpdate());

    // source membership: artifact repo + candidate source + remote
    QVERIFY(ai.inSource(QStringLiteral("fedora")));
    QVERIFY(!ai.inSource(QStringLiteral("flathub")));
}

QTEST_MAIN(StoreTest)
#include "tst_store.moc"
