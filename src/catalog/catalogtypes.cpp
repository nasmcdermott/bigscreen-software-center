/*
    SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "catalogtypes.h"

#include <QHash>
#include <QRegularExpression>

namespace Catalog
{

bool AppIdentity::hasUpdate() const
{
    for (const Artifact &a : artifacts) {
        // highest installed version of this artifact; an artifact with no
        // installation contributes availability, never an update offer
        QString installed;
        for (const Installation &inst : installations) {
            if (inst.artifactKey != a.id)
                continue;
            if (installed.isEmpty() || compareVersions(inst.installedVersion, installed) > 0)
                installed = inst.installedVersion;
        }
        if (installed.isEmpty())
            continue;
        // any candidate strictly newer than the highest installation?
        // AppStream release entries (sourceId "appstream") are upstream
        // announcements, not installable packages — dnf/PackageKit offer
        // nothing for them, so they must never claim "update available"
        // (the VMM 5.1.0.3 lesson: the grid badge promised what Update all
        // could never apply). Discover parity: update status = installable.
        for (const Version &v : a.versions) {
            if (v.version.isEmpty() || v.sourceId == QLatin1String("appstream"))
                continue;
            if (isUpdateCandidate(installed, v.version))
                return true;
        }
    }
    return false;
}

bool AppIdentity::inSource(const QString &sourceId) const
{
    for (const Artifact &a : artifacts) {
        if (a.repoId == sourceId || a.remote == sourceId)
            return true;
        for (const Version &v : a.versions)
            if (v.sourceId == sourceId)
                return true;
    }
    return false;
}

bool metadataEqual(const AppIdentity &a, const AppIdentity &b)
{
    return a.quality == b.quality && a.name == b.name && a.summary == b.summary
        && a.iconText == b.iconText && a.iconColor == b.iconColor
        && a.categories == b.categories && a.appstreamCovered == b.appstreamCovered
        && a.ambiguousCandidates == b.ambiguousCandidates;
}

bool artifactsEqual(const AppIdentity &a, const AppIdentity &b)
{
    if (a.artifacts.size() != b.artifacts.size())
        return false;
    // order-insensitive compare keyed by artifact id
    QHash<QString, Artifact> byId;
    byId.reserve(a.artifacts.size());
    for (const Artifact &art : a.artifacts)
        byId.insert(art.id, art);
    for (const Artifact &art : b.artifacts) {
        auto it = byId.constFind(art.id);
        if (it == byId.constEnd() || *it != art)
            return false;
    }
    return true;
}

bool installationsEqual(const AppIdentity &a, const AppIdentity &b)
{
    return a.installations == b.installations;
}

} // namespace Catalog
namespace Catalog
{

bool AppIdentity::hasFlatpakArtifact() const
{
    for (const Artifact &a : artifacts)
        if (a.kind == ArtifactKind::Flatpak)
            return true;
    return false;
}

// Faithful rpmvercmp (own implementation from the documented algorithm; no
// librpm dep — see rpmvercmp spec: byte-runs, numeric runs with leading-zero
// tiebreak, '~' pre-release sorts before everything, '^' sorts between '~'
// and anything else). Tilde handling is load-bearing: repo metadata lists
// "1.5.35~beta2-2.fc45" pre-releases in the GA repo — without the rule they
// looked like updates (M3.2 ibus/cldr rows).
namespace
{
int digitRunCompare(const QChar *a, int *ia, int na, const QChar *b, int *ib, int nb)
{
    // strip leading zeros, then longer digit run wins, else lexicographic
    int za = *ia;
    while (za < na && a[za] == '0')
        ++za;
    int zb = *ib;
    while (zb < nb && b[zb] == '0')
        ++zb;
    int ea = za, eb = zb;
    while (ea < na && a[ea].isDigit())
        ++ea;
    while (eb < nb && b[eb].isDigit())
        ++eb;
    const int la = ea - za, lb = eb - zb;
    if (la != lb)
        return la < lb ? -1 : 1;
    for (int k = 0; k < la; ++k) {
        if (a[za + k] != b[zb + k])
            return a[za + k] < b[zb + k] ? -1 : 1;
    }
    *ia = ea;
    *ib = eb;
    return 0;
}

int rpmVerCmp(const QString &a, const QString &b)
{
    int i = 0, j = 0;
    const int na = a.size(), nb = b.size();
    while (i < na || j < nb) {
        while (i < na && !a.at(i).isLetterOrNumber() && a.at(i) != '~' && a.at(i) != '^')
            ++i;
        while (j < nb && !b.at(j).isLetterOrNumber() && b.at(j) != '~' && b.at(j) != '^')
            ++j;
        // '^' pre-release marker: sorts below anything except '~'
        if ((i < na && a.at(i) == '^') || (j < nb && b.at(j) == '^')) {
            const bool aCaret = i < na && a.at(i) == '^';
            const bool bCaret = j < nb && b.at(j) == '^';
            if (!aCaret)
                return -1;
            if (!bCaret)
                return 1;
            ++i;
            ++j;
            continue;
        }
        // '~' pre-release marker: sorts below anything
        if ((i < na && a.at(i) == '~') || (j < nb && b.at(j) == '~')) {
            const bool aTilde = i < na && a.at(i) == '~';
            const bool bTilde = j < nb && b.at(j) == '~';
            if (!aTilde)
                return 1;
            if (!bTilde)
                return -1;
            ++i;
            ++j;
            continue;
        }
        if (i >= na && j >= nb)
            break;
        if (i < na && a.at(i).isDigit()) {
            if (!(j < nb && b.at(j).isDigit()))
                return 1; // numeric runs beat alphabetic
            const int r = digitRunCompare(a.constData(), &i, na, b.constData(), &j, nb);
            if (r != 0)
                return r;
        } else if (j < nb && b.at(j).isDigit()) {
            return -1;
        } else {
            // alphabetic runs: plain byte order per rpmvercmp
            int ea = i, eb = j;
            while (ea < na && a.at(ea).isLetter())
                ++ea;
            while (eb < nb && b.at(eb).isLetter())
                ++eb;
            const int r = QStringView(a.constData() + i, ea - i)
                              .compare(QStringView(b.constData() + j, eb - j));
            if (r != 0)
                return r < 0 ? -1 : 1;
            i = ea;
            j = eb;
        }
    }
    return 0;
}
} // namespace

int compareVersions(const QString &a, const QString &b)
{
    if (a == b)
        return 0;
    if (a.isEmpty())
        return -1;
    if (b.isEmpty())
        return 1;

    // epoch prefix "n:..."
    QString ea = a, va = a, eb = b, vb = b;
    const int ca = a.indexOf(QLatin1Char(':'));
    const int cb = b.indexOf(QLatin1Char(':'));
    if (ca > 0) {
        ea = a.left(ca);
        va = a.mid(ca + 1);
    }
    if (cb > 0) {
        eb = b.left(cb);
        vb = b.mid(cb + 1);
    }
    const long long na = ca > 0 ? ea.toLongLong() : 0;
    const long long nb = cb > 0 ? eb.toLongLong() : 0;
    if (na != nb)
        return na < nb ? -1 : 1;

    // full rpmvercmp over the ver-release remainder (dots/hyphens are just
    // separators; '~'/'^' carry ordering semantics)
    return rpmVerCmp(va, vb);
}

namespace
{
// distro release tag: "fc45" / "el10" inside the release segment
int distroReleaseTag(const QString &evr)
{
    static const QRegularExpression re(QStringLiteral("(?:fc|el)(\\d+)"));
    const QRegularExpressionMatch m = re.match(evr);
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}
}

int compareInstalledVsCandidate(const QString &installed, const QString &candidate)
{
    // The rpm db ALWAYS composes the installed EVR with its epoch
    // (packagereader), while AppStream/dnf-cache candidates drop the
    // "n:" prefix for epoch-0 and sometimes for epoch'd packages (a
    // notation gap, not epoch 0). A candidate WITHOUT an epoch prefix
    // against an installed WITH one must therefore compare by
    // ver-release only — otherwise every such candidate looks like a
    // downgrade and the detail page's Remove button turned into a
    // no-op update (user report: GNU IceCat would not uninstall).
    const int ci = installed.indexOf(QLatin1Char(':'));
    const int cc = candidate.indexOf(QLatin1Char(':'));
    if (ci > 0 && cc < 0) {
        // strip the installed epoch, compare remainders (dnf5
        // hierarchical semantics: version decides, release breaks ties)
        const QString remI = installed.mid(ci + 1);
        const int dc = candidate.lastIndexOf(QLatin1Char('-'));
        const int di = remI.lastIndexOf(QLatin1Char('-'));
        const QString verC = dc > 0 ? candidate.left(dc) : candidate;
        const QString relC = dc > 0 ? candidate.mid(dc + 1) : QString();
        const QString verI = di > 0 ? remI.left(di) : remI;
        const QString relI = di > 0 ? remI.mid(di + 1) : QString();
        const int v = compareVersions(verC, verI);
        if (v != 0)
            return v > 0 ? 1 : -1;
        return compareVersions(relC, relI);
    }
    return compareVersions(candidate, installed);
}

bool isUpdateCandidate(const QString &installed, const QString &available)
{
    const int relInstalled = distroReleaseTag(installed);
    const int relAvailable = distroReleaseTag(available);
    // Both tagged and the candidate targets an older release: metadata for
    // another distro release — never an update (dnf downgrade protection).
    if (relInstalled >= 0 && relAvailable >= 0 && relAvailable < relInstalled) {
        return false;
    }
    // Hierarchical EVR compare (libsolv/dnf5 semantics, verified via dnf5
    // downgrade verdicts): VERSION decides first; RELEASE only breaks ties.
    // A raw whole-string rpmvercmp would rank "2.3-4.fc45" above
    // "2.3.2-3.fc45" (release "4" beats "2" mid-stream) and offer GA-repo
    // candidates as updates that dnf5 itself calls downgrades.
    const int da = available.lastIndexOf(QLatin1Char('-'));
    const int db = installed.lastIndexOf(QLatin1Char('-'));
    const QString verA = da > 0 ? available.left(da) : available;
    const QString relA = da > 0 ? available.mid(da + 1) : QString();
    const QString verB = db > 0 ? installed.left(db) : installed;
    const QString relB = db > 0 ? installed.mid(db + 1) : QString();
    const int v = compareVersions(verA, verB);
    if (v != 0)
        return v > 0;
    return compareVersions(relA, relB) > 0;
}

} // namespace Catalog
