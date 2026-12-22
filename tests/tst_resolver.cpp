/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later

    Resolver unit tests — the full M1 plan §8 ambiguity matrix, plus merge,
    candidate and multi-scope rules. These run on plain-struct index entries
    (no AppStream dependency) and gate the standard suite.
*/

#include <QtTest/QtTest>

#include "catalog/packageresolver.h"

using namespace Catalog;

namespace
{
ComponentIndexEntry entry(const QString &id, const QString &name,
                          const QStringList &pkgNames = {},
                          const QStringList &desktopIds = {},
                          const QString &release = {})
{
    ComponentIndexEntry e;
    e.id = id;
    e.name = name;
    e.summary = QStringLiteral("summary of ") + name;
    e.categories = QStringList{QStringLiteral("Test")};
    e.packageNames = pkgNames;
    e.desktopIds = desktopIds;
    e.latestReleaseVersion = release;
    return e;
}

InstalledPackage pkg(const QString &name, const QString &version, const QString &arch = QStringLiteral("x86_64"))
{
    return InstalledPackage{name, arch, version};
}

InstalledFlatpakRef flatRef(const QString &name, const QString &version,
                            const QString &branch = QStringLiteral("stable"),
                            Scope scope = Scope::System,
                            const QString &remote = QStringLiteral("flathub"))
{
    InstalledFlatpakRef r;
    r.kindLabel = QStringLiteral("app");
    r.name = name;
    r.branch = branch;
    r.arch = QStringLiteral("x86_64");
    r.version = version;
    r.remote = remote;
    r.scope = scope;
    return r;
}

InstalledSnapRef snapRef(const QString &name, const QString &version,
                         const QString &channel = QStringLiteral("latest/stable"),
                         bool updateCandidate = false)
{
    InstalledSnapRef r;
    r.name = name;
    r.title = name;
    r.version = version;
    r.channel = channel;
    r.revision = QStringLiteral("100");
    r.updateCandidate = updateCandidate;
    r.updateVersion = updateCandidate ? QStringLiteral("200") : QString();
    r.updateRevision = updateCandidate ? QStringLiteral("200") : QString();
    return r;
}

const AppIdentity *find(const QVector<AppIdentity> &v, const QString &id)
{
    for (const AppIdentity &ai : v)
        if (ai.id == id)
            return &ai;
    return nullptr;
}
} // namespace

class ResolverTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void onePackageOneComponentIsStrong();
    void onePackageManyComponentsIsAmbiguousWeak();
    void manyPackagesOneComponentMergeIntoOneIdentity();
    void componentWithoutPackageIsMetadataOnly();
    void packageWithoutComponentIsWeak();
    void flatpakRefMergesWithRpmArtifact();
    void flatpakRefWithoutComponentIsWeak();
    void flatpakUpdateCandidatePropagatesToArtifact();
    void releaseCandidateProducesUpdateOnlyWhenNewer();
    void multiArchProducesDistinctArtifacts();
    void ambiguityNeverMerges();
    void componentMetadataPropagatesToIdentity();
    void snapClaimedByComponentMergesIntoStrongIdentity();
    void snapWithoutComponentIsWeakSnapIdentity();
    void snapUpdateCandidatePropagatesToArtifact();
    void snapClaimRecordedAsAvailableInstallSource();

private:
    ResolverIndex idx;
};

// A snap claimed by a component (AppStream <bundle type="snap">) joins that
// component's strong identity alongside PackageKit/Flatpak artifacts.
void ResolverTest::snapClaimedByComponentMergesIntoStrongIdentity()
{
    ComponentIndexEntry e = entry(QStringLiteral("org.mozilla.firefox.desktop"),
                                  QStringLiteral("Firefox"), {QStringLiteral("firefox")});
    e.snapNames.append(QStringLiteral("firefox"));
    idx = buildResolverIndex({e});
    const auto out = resolveCatalogWithSnaps(
        idx, {pkg(QStringLiteral("firefox"), QStringLiteral("148.0"))},
        {flatRef(QStringLiteral("org.mozilla.firefox.desktop"), QStringLiteral("148.0.2"))},
        {snapRef(QStringLiteral("firefox"), QStringLiteral("147.0"))});

    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QCOMPARE(ai.id, QStringLiteral("org.mozilla.firefox.desktop"));
    QCOMPARE(int(ai.quality), int(IdentityQuality::Strong));
    QCOMPARE(ai.artifacts.size(), 3); // PackageKit + Flatpak + Snap
    QCOMPARE(ai.installations.size(), 3);
    QCOMPARE(ai.artifacts.last().kind, ArtifactKind::Snap);
    QCOMPARE(ai.artifacts.last().id, QStringLiteral("snap:firefox"));
    QCOMPARE(ai.artifacts.last().branch, QStringLiteral("latest/stable"));
}

void ResolverTest::snapWithoutComponentIsWeakSnapIdentity()
{
    idx = buildResolverIndex({});
    const auto out = resolveCatalogWithSnaps(
        idx, {}, {}, {snapRef(QStringLiteral("some-snap"), QStringLiteral("1.2"))});

    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QCOMPARE(ai.id, QStringLiteral("snap:some-snap"));
    QCOMPARE(int(ai.quality), int(IdentityQuality::Weak));
    QCOMPARE(ai.artifacts.first().kind, ArtifactKind::Snap);
    QCOMPARE(ai.artifacts.first().id, QStringLiteral("snap:some-snap"));
    QCOMPARE(ai.installations.first().scope, Scope::System);
    QVERIFY(!ai.appstreamCovered);
}

// snapd's revision comparison is backend truth: the update marker must
// propagate to the artifact's versions, never be inferred from version text.
void ResolverTest::snapUpdateCandidatePropagatesToArtifact()
{
    idx = buildResolverIndex({});
    const auto out = resolveCatalogWithSnaps(
        idx, {}, {}, {snapRef(QStringLiteral("some-snap"), QStringLiteral("1.0"),
                              QStringLiteral("latest/stable"), true)});

    const AppIdentity *identity = find(out, QStringLiteral("snap:some-snap"));
    QVERIFY(identity);
    QVERIFY(identity->hasUpdate());
    QCOMPARE(identity->artifacts.first().versions.size(), 1);
    QCOMPARE(identity->artifacts.first().versions.first().version, QStringLiteral("200"));
    QVERIFY(identity->artifacts.first().versions.first().updateCandidate);
}

// Uninstalled components record their snap claims as available install
// sources; the assembler creates snap:<name> artifacts only after the store
// confirms the snap.
void ResolverTest::snapClaimRecordedAsAvailableInstallSource()
{
    // metadata-only listing needs a desktop id (resolver rule)
    ComponentIndexEntry e = entry(QStringLiteral("org.example.app"), QStringLiteral("App"),
                                  {}, {QStringLiteral("org.example.app.desktop")});
    e.snapNames.append(QStringLiteral("example-app"));
    idx = buildResolverIndex({e});
    const auto out = resolveCatalogWithSnaps(idx, {}, {}, {});

    const AppIdentity *identity = find(out, QStringLiteral("org.example.app"));
    QVERIFY(identity);
    QCOMPARE(identity->availableSnapNames,
        QStringList({QStringLiteral("example-app")}));
    QVERIFY(!identity->hasSnapArtifact());
}

void ResolverTest::onePackageOneComponentIsStrong()
{
    idx = buildResolverIndex({entry(QStringLiteral("app.desktop"), QStringLiteral("App"),
                                    {QStringLiteral("appone")}, {}, QStringLiteral("2.0"))});
    const auto out = resolveCatalog(idx, {pkg(QStringLiteral("appone"), QStringLiteral("1.0"))}, {});

    const AppIdentity *ai = find(out, QStringLiteral("app.desktop"));
    QVERIFY(ai);
    QCOMPARE(int(ai->quality), int(IdentityQuality::Strong));
    QVERIFY(ai->appstreamCovered);
    QCOMPARE(ai->artifacts.size(), 1);
    QCOMPARE(ai->artifacts.first().kind, ArtifactKind::PackageKit);
    QCOMPARE(ai->artifacts.first().pkgName, QStringLiteral("appone"));
    QCOMPARE(ai->installations.size(), 1);
    QCOMPARE(ai->installations.first().installedVersion, QStringLiteral("1.0"));
    QCOMPARE(ai->installations.first().scope, Scope::System);
}

void ResolverTest::onePackageManyComponentsIsAmbiguousWeak()
{
    idx = buildResolverIndex({entry(QStringLiteral("a.desktop"), QStringLiteral("A"), {QStringLiteral("shared")}),
                              entry(QStringLiteral("b.desktop"), QStringLiteral("B"), {QStringLiteral("shared")})});
    const auto out = resolveCatalog(idx, {pkg(QStringLiteral("shared"), QStringLiteral("1.0"))}, {});

    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QCOMPARE(int(ai.quality), int(IdentityQuality::Ambiguous));
    QCOMPARE(ai.id, QStringLiteral("pkg:shared"));
    QVERIFY(ai.ambiguousCandidates.contains(QStringLiteral("a.desktop")));
    QVERIFY(ai.ambiguousCandidates.contains(QStringLiteral("b.desktop")));
    QVERIFY(!ai.ambiguousCandidates.isEmpty());
    QCOMPARE(ai.artifacts.size(), 1); // the package exists, no merge happened
}

void ResolverTest::manyPackagesOneComponentMergeIntoOneIdentity()
{
    idx = buildResolverIndex({entry(QStringLiteral("vlc.desktop"), QStringLiteral("VLC"),
                                    {QStringLiteral("vlc"), QStringLiteral("vlc-core")})});
    const auto out = resolveCatalog(
        idx, {pkg(QStringLiteral("vlc"), QStringLiteral("3.0.22")),
              pkg(QStringLiteral("vlc-core"), QStringLiteral("3.0.22"))}, {});

    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QCOMPARE(ai.id, QStringLiteral("vlc.desktop"));
    QCOMPARE(int(ai.quality), int(IdentityQuality::Strong));
    QCOMPARE(ai.artifacts.size(), 2); // one artifact per package
    QCOMPARE(ai.installations.size(), 2);
}

void ResolverTest::componentWithoutPackageIsMetadataOnly()
{
    idx = buildResolverIndex({entry(QStringLiteral("node.desktop"), QStringLiteral("NodeApp"), {}, {QStringLiteral("node.desktop")})});
    const auto out = resolveCatalog(idx, {}, {});
    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QCOMPARE(ai.id, QStringLiteral("node.desktop"));
    QVERIFY(ai.appstreamCovered);
    QVERIFY(ai.artifacts.isEmpty()); // metadata-only, no installable artifact
    QVERIFY(ai.installations.isEmpty());
    // desktop-id claim counts as a package mapping (listed as available)
    QCOMPARE(int(ai.quality), int(IdentityQuality::Strong));
}

void ResolverTest::packageWithoutComponentIsWeak()
{
    idx = buildResolverIndex({});
    const auto out = resolveCatalog(idx, {pkg(QStringLiteral("mystery"), QStringLiteral("0.1"))}, {});
    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QCOMPARE(ai.id, QStringLiteral("pkg:mystery"));
    QCOMPARE(int(ai.quality), int(IdentityQuality::Weak));
    QVERIFY(!ai.appstreamCovered);
    QCOMPARE(ai.name, QStringLiteral("mystery"));
    QCOMPARE(ai.installations.first().installedVersion, QStringLiteral("0.1"));
}

void ResolverTest::flatpakRefMergesWithRpmArtifact()
{
    // same component claims an native package AND matches the flatpak ref name
    idx = buildResolverIndex({entry(QStringLiteral("org.mozilla.firefox.desktop"),
                                    QStringLiteral("Firefox"), {QStringLiteral("firefox")})});
    const auto out = resolveCatalog(
        idx, {pkg(QStringLiteral("firefox"), QStringLiteral("148.0"))},
        {flatRef(QStringLiteral("org.mozilla.firefox.desktop"), QStringLiteral("148.0.2"))});

    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QCOMPARE(ai.id, QStringLiteral("org.mozilla.firefox.desktop"));
    QCOMPARE(int(ai.quality), int(IdentityQuality::Strong));
    QCOMPARE(ai.artifacts.size(), 2); // one native package + one Flatpak (acceptance 1)
    QCOMPARE(ai.installations.size(), 2);
    QVERIFY(ai.hasInstallation());

    // both scopes of the same flatpak artifact coexist (acceptance 2)
    const auto out2 = resolveCatalog(
        idx, {pkg(QStringLiteral("firefox"), QStringLiteral("148.0"))},
        {flatRef(QStringLiteral("org.mozilla.firefox.desktop"), QStringLiteral("148.0.2"), QStringLiteral("stable"), Scope::System),
         flatRef(QStringLiteral("org.mozilla.firefox.desktop"), QStringLiteral("148.0.2"), QStringLiteral("stable"), Scope::User)});
    QCOMPARE(out2.size(), 1);
    QCOMPARE(out2.first().artifacts.size(), 2);
    QCOMPARE(out2.first().installations.size(), 3); // PackageKit + system scope + user scope
}

void ResolverTest::flatpakRefWithoutComponentIsWeak()
{
    idx = buildResolverIndex({});
    const auto out = resolveCatalog(idx, {}, {flatRef(QStringLiteral("some.App"), QStringLiteral("1.2"))});
    QCOMPARE(out.size(), 1);
    const AppIdentity &ai = out.first();
    QVERIFY(ai.id.startsWith(QStringLiteral("flatpak:flathub:some.App")));
    QCOMPARE(int(ai.quality), int(IdentityQuality::Weak));
    QCOMPARE(ai.artifacts.first().kind, ArtifactKind::Flatpak);
    QCOMPARE(ai.installations.first().scope, Scope::System);
}

void ResolverTest::flatpakUpdateCandidatePropagatesToArtifact()
{
    idx = buildResolverIndex({entry(QStringLiteral("org.example.app"), QStringLiteral("App"))});
    InstalledFlatpakRef ref = flatRef(QStringLiteral("org.example.app"), QStringLiteral("1.0"));
    ref.updateCandidate = true;
    ref.updateVersion = QStringLiteral("1.1");
    const auto out = resolveCatalog(idx, {}, {ref});

    const AppIdentity *identity = find(out, QStringLiteral("org.example.app"));
    QVERIFY(identity);
    QVERIFY(identity->hasUpdate());
    QCOMPARE(identity->artifacts.first().versions.size(), 1);
    QCOMPARE(identity->artifacts.first().versions.first().version, QStringLiteral("1.1"));
}

void ResolverTest::releaseCandidateProducesUpdateOnlyWhenNewer()
{
    idx = buildResolverIndex({entry(QStringLiteral("app.desktop"), QStringLiteral("App"),
                                    {QStringLiteral("appone")}, {}, QStringLiteral("2.0"))});
    // M3.2 (Discover parity): AppStream release candidates are upstream
    // announcements, not installable packages — they never claim update
    // status on their own (the VMM 5.1.0.3 case: grid badge promised what
    // Update all could not apply)
    auto out = resolveCatalog(idx, {pkg(QStringLiteral("appone"), QStringLiteral("1.0"))}, {});
    QVERIFY(!out.first().hasUpdate());
    out = resolveCatalog(idx, {pkg(QStringLiteral("appone"), QStringLiteral("2.0"))}, {});
    QVERIFY(!out.first().hasUpdate());
    out = resolveCatalog(idx, {pkg(QStringLiteral("appone"), QStringLiteral("3.0"))}, {});
    QVERIFY(!out.first().hasUpdate());
}

void ResolverTest::multiArchProducesDistinctArtifacts()
{
    idx = buildResolverIndex({});
    const auto out = resolveCatalog(
        idx, {pkg(QStringLiteral("thing"), QStringLiteral("1.0"), QStringLiteral("x86_64")),
              pkg(QStringLiteral("thing"), QStringLiteral("1.0"), QStringLiteral("i686"))}, {});
    QCOMPARE(out.size(), 1);
    QCOMPARE(out.first().artifacts.size(), 2); // stable package:name:arch distinct ids
    QCOMPARE(out.first().installations.size(), 2);
}

void ResolverTest::ambiguityNeverMerges()
{
    // two components BOTH claiming "shared"; the resolved identity must not
    // become strong nor swallow either component's metadata identity
    idx = buildResolverIndex({entry(QStringLiteral("a.desktop"), QStringLiteral("A"), {QStringLiteral("shared")}),
                              entry(QStringLiteral("b.desktop"), QStringLiteral("B"), {QStringLiteral("shared")})});
    const auto out = resolveCatalog(idx, {pkg(QStringLiteral("shared"), QStringLiteral("1.0"))}, {});
    QCOMPARE(out.size(), 1);
    QVERIFY(out.first().id != QStringLiteral("a.desktop"));
    QVERIFY(out.first().id != QStringLiteral("b.desktop"));
    QVERIFY(find(out, QStringLiteral("a.desktop")) == nullptr);
    QVERIFY(find(out, QStringLiteral("b.desktop")) == nullptr);
}

void ResolverTest::componentMetadataPropagatesToIdentity()
{
    ComponentIndexEntry e = entry(QStringLiteral("app.firefox"),
                                  QStringLiteral("Firefox"),
                                  {QStringLiteral("firefox")},
                                  {QStringLiteral("org.mozilla.firefox.desktop")},
                                  QStringLiteral("148.0"));
    e.description = QStringLiteral("<p>Web browser</p>");
    e.projectLicense = QStringLiteral("MPL-2.0");
    e.homepageUrl = QStringLiteral("https://mozilla.org");
    e.iconThemeNames = {QStringLiteral("firefox")};
    e.iconFilePaths = {QStringLiteral("/usr/share/icons/hicolor/128x128/apps/firefox.png")};
    e.screenshots.append(Catalog::ScreenshotEntry{
        QStringLiteral("https://assets.example/firefox-thumb.png"),
        QStringLiteral("https://assets.example/firefox-full.png")});

    ResolverIndex index = buildResolverIndex({e});
    const auto apps = resolveCatalog(index, {pkg(QStringLiteral("firefox"), QStringLiteral("147.0"))},
                                     {});

    const AppIdentity *ai = find(apps, QStringLiteral("app.firefox"));
    QVERIFY(ai);
    QCOMPARE(ai->description, QStringLiteral("<p>Web browser</p>"));
    QCOMPARE(ai->projectLicense, QStringLiteral("MPL-2.0"));
    QCOMPARE(ai->homepageUrl, QStringLiteral("https://mozilla.org"));
    QCOMPARE(ai->iconThemeNames, QStringList{QStringLiteral("firefox")});
    QCOMPARE(ai->iconFilePaths,
             QStringList{QStringLiteral("/usr/share/icons/hicolor/128x128/apps/firefox.png")});
    QCOMPARE(ai->screenshots.size(), 1);
    QCOMPARE(ai->screenshots.first().previewUrl,
             QStringLiteral("https://assets.example/firefox-thumb.png"));
    QCOMPARE(ai->screenshots.first().imageUrl,
             QStringLiteral("https://assets.example/firefox-full.png"));
    QVERIFY(ai->appstreamCovered);
}

QTEST_MAIN(ResolverTest)
#include "tst_resolver.moc"
