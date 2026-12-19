// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    AppDetailPage — M3.4: full-page application detail (replaces the M0
    popup dialog). Identity-anchored (D1): everything on the page derives
    from the identity the user came from; the artifacts submodel updates in
    place after transactions (§6.2), so Install flips to Remove live.

    Actions run per artifact through transactionStore (M3.3): rpm via
    PackageKit (polkit prompt is the system agent's own UI), flatpak via
    FlatpakTransaction. Remove is a two-step confirm — a stray Return must
    never uninstall anything.

    Keyboard contract (arrows + Return + Back only):
      Up/Down   move between the action buttons
      Left      back to the rail
      Return    run the focused action (remove: arm, then confirm)
      Back      the shell closes the page and restores the opening section

    Screenshots and reviews arrive with M3.5 (network).
*/

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import "../components"

FocusScope {
    id: page

    objectName: "appDetailPage"

    // size the loaded page to the shell's detail layer. Loader roots may
    // not ANCHOR to their parent Loader (silently ignored) — bind instead.
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0

    signal railLeft()

    // opaque page background — the loader covers the section page entirely
    Rectangle {
        anchors.fill: parent
        color: Kirigami.Theme.backgroundColor
        z: -1
    }

    // set by AppShell.openDetail(): { identityId, name, summary, origin,
    // status, note, description, license, homepage, artifacts (submodel) }
    property var detail: null
    readonly property var artifacts: detail ? detail.artifacts : null

    readonly property QtObject odrsClient: typeof odrs !== "undefined" ? odrs : null
    readonly property var txs: typeof transactionStore !== "undefined"
                               && transactionStore ? transactionStore : null

    // live status derived from the artifacts submodel — in-place updates
    // make this flip after a transaction completes (no stale scalar)
    // hasInstalledArtifact() is a C++ invokable — .data() on a model from
    // QML is not invokable and always returned undefined (the "everything
    // looks Available" bug)
    // reactive property, NOT the Q_INVOKABLE: bindings cannot track
    // invokable calls — the status line went stale after remove/uninstall
    readonly property bool anyInstalled: artifacts ? artifacts.hasInstalled
                                                   : false

    // ── M3.6.1: explicit action list (Discover parity) ─────────────────
    // One entry per (artifact, verb). An installed artifact with a
    // GENUINELY newer candidate (EVR compare, not string compare —
    // IceCat's epoch-less installed string vs epoch'd candidate made the
    // old single-button layout run a no-op update for "Remove") offers
    // BOTH Update and Remove. Reactive on the artifacts submodel's
    // reset-driven properties, so the list follows transactions.
    readonly property var actionList: {
        const out = [];
        const art = page.artifacts;
        if (!art)
            return out;
        void art.hasInstalled;   // reactive dependency (reset emits these)
        void art.metadataNote;
        const n = art.rowCount();
        for (let i = 0; i < n; ++i) {
            const a = art.artifactAt(i);
            if (a.artifactId === undefined || a.artifactId === "")
                continue;
            const installed = a.installedVersion;
            const available = a.availableVersion;
            if (installed !== "") {
                const evrNewer = available !== "" && available !== installed
                    && art.compareVersionStrings(available, installed) > 0;
                if (evrNewer) {
                    out.push({ aid: a.artifactId, isFlatpak: !a.kindPackageKit,
                               installed: installed, available: available,
                               packageData: a.packageData, verb: "Update" });
                }
                out.push({ aid: a.artifactId, isFlatpak: !a.kindPackageKit,
                           installed: installed, available: available,
                           packageData: a.packageData, verb: "Remove" });
            } else if (available !== "") {
                out.push({ aid: a.artifactId, isFlatpak: !a.kindPackageKit,
                           installed: "", available: available,
                           packageData: a.packageData, verb: "Install" });
            }
        }
        return out;
    }

    // ODRS keys reviews by the appstream id with a .desktop suffix; legacy
    // claimed ids already carry it — mirror the fetch id for state guards
    readonly property string odrsAppId: page.detail && page.detail.identityId !== ""
        ? (page.detail.identityId.endsWith(".desktop")
           ? page.detail.identityId
           : page.detail.identityId + ".desktop")
        : ""

    // M3.5: ratings/reviews for the open identity (refetches on identity
    // change; OdrsClient itself dedupes in-flight requests)
    onDetailChanged: {
        // read detail directly: dependent bindings (odrsAppId) can still
        // evaluate stale inside this handler
        if (!page.detail || page.detail.identityId === "")
            return;
        const id = page.detail.identityId.endsWith(".desktop")
            ? page.detail.identityId
            : page.detail.identityId + ".desktop";
        page.odrsClient.fetch(id);
    }

    function focusInitial() {
        if (actionsRepeater.count > 0) {
            actionsRepeater.itemAt(0).forceActiveFocus();
        } else {
            // no actions (should not happen — every artifact yields one):
            // keep focus on the page, not the card beneath
            forceActiveFocus();
        }
    }

    function storeKeyForArtifact(artifactId) {
        if (!artifactId)
            return "";
        if (artifactId.startsWith("package:") || artifactId.startsWith("rpm:")) {
            const parts = artifactId.split(":");
            return parts.length > 1 ? parts[1] : "";
        }
        if (artifactId.startsWith("flatpak:")) {
            const i = artifactId.indexOf(":app/");
            return i > 0 ? artifactId.substring(i + 1) : "";
        }
        return "";
    }

    // PackageKit ID: "name;version;arch;data". An empty data field is
    // valid; the backend resolves the enabled source. The old rpm: fixture
    // form remains accepted during test-fixture migration.
    function nativePackageId(artifactId, version, packageData) {
        if (!artifactId || (!artifactId.startsWith("package:")
                            && !artifactId.startsWith("rpm:")))
            return "";
        const parts = artifactId.split(":");
        const name = parts.length > 1 ? parts[1] : "";
        const arch = parts.length > 2 ? parts[2] : "";
        const data = parts.length > 3 ? parts[3] : "";
        return name + ";" + version + ";" + arch + ";" + (packageData || data);
    }

    function flatpakRef(artifactId) {
        if (!artifactId || !artifactId.startsWith("flatpak:"))
            return "";
        const i = artifactId.indexOf(":app/");
        return i > 0 ? artifactId.substring(i + 1) : "";
    }

    function artifactIsFlatpak(artifactId) {
        return artifactId ? artifactId.startsWith("flatpak:") : false;
    }

    // verb-routed actions: the button decides (Remove ALWAYS removes —
    // the version fields only feed id construction). String-comparing
    // installed/available to pick the verb made IceCat's Remove run a
    // no-op update instead ("5:153.9.0-2" vs "153.9.0-2": same version
    // by EVR, different strings).
    function runAction(aid, isFlatpak, verb, installed, available, packageData) {
        if (!page.txs || page.txs.busy)
            return;
        if (isFlatpak) {
            const ref = page.flatpakRef(aid);
            if (ref === "")
                return;
            if (verb === "Update") {
                page.txs.updateFlatpakRef(ref);
            } else if (verb === "Remove") {
                page.txs.uninstallFlatpakRef(ref);
            } else {
                page.txs.installFlatpakRef(ref);
            }
            return;
        }
        if (verb === "Remove") {
            // the version feeds id construction only — resolve-then-remove
            // matches by package name
            const pkgId = page.nativePackageId(aid,
                installed !== "" ? installed : available, packageData);
            if (pkgId !== "")
                page.txs.removePackages([pkgId]);
            return;
        }
        if (verb === "Update") {
            // prefer the id PackageKit itself resolved during the last
            // check; fall back to the artifact-derived id
            const key = page.storeKeyForArtifact(aid);
            const resolved = page.txs.packageIdForName(key);
            const id = resolved !== "" ? resolved
                : page.nativePackageId(aid, available, packageData);
            page.txs.updatePackages([id]);
            return;
        }
        const pkgId = page.nativePackageId(aid, available, packageData);
        if (pkgId !== "")
            page.txs.installPackages([pkgId]);
    }

    Column {
        id: column
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            margins: Kirigami.Units.gridUnit * 1.5
        }
        spacing: Kirigami.Units.gridUnit

        // ── header ──────────────────────────────────────────────────────
        Row {
            id: headerRow
            width: column.width
            spacing: Kirigami.Units.gridUnit

            Rectangle {
                id: iconFrame
                width: Kirigami.Units.gridUnit * 4
                height: width
                radius: 8
                color: Kirigami.Theme.alternateBackgroundColor

                Image {
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    source: page.detail && page.detail.identityId
                            ? "image://catalog/" + page.detail.identityId : ""
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                }
            }

            Column {
                width: headerRow.width - iconFrame.width - headerRow.spacing
                spacing: Kirigami.Units.smallSpacing

                Text {
                    width: parent.width
                    text: page.detail ? page.detail.name : ""
                    font.pixelSize: Bigscreen.Units.headingFontPixelSize
                    font.weight: Font.DemiBold
                    color: Kirigami.Theme.textColor
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    visible: page.detail && page.detail.summary !== ""
                    text: page.detail ? page.detail.summary : ""
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                    color: Kirigami.Theme.disabledTextColor
                    wrapMode: Text.Wrap
                }
                Text {
                    width: parent.width
                    text: page.anyInstalled ? "Installed" : "Available"
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
                    color: page.anyInstalled ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.disabledTextColor
                }
            }
        }

        Text {
            width: column.width
            // metadata-only identity (M1): no installable artifact exists
            visible: artifacts !== null && actionsRepeater.count === 0
            text: "No installable package for this system — the app is known "
                  + "through its upstream metadata only."
            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 1
            color: Kirigami.Theme.disabledTextColor
            wrapMode: Text.Wrap
        }

        // ── actions: one button per artifact (kept above the fold) ──────
        Column {
            id: actionsColumn
            width: column.width
            spacing: Kirigami.Units.smallSpacing
            visible: actionsRepeater.count > 0

            Repeater {
                id: actionsRepeater
                model: page.actionList

                delegate: FocusScope {
                    id: actionRow

                    objectName: "appDetailPage.actionRow"

                    // model is page.actionList — JS objects with the verb
                    // decided up front (EVR-compared); the button never
                    // re-derives it from string version inequality
                    required property int index
                    required property var modelData
                    readonly property string aid: modelData.aid
                    readonly property bool isFlatpak: modelData.isFlatpak
                    readonly property string actionVerb: modelData.verb
                    readonly property string actionSuffix: {
                        if (isFlatpak)
                            return " (Flathub)";
                        const org = page.detail ? page.detail.origin : "";
                        return org.length > 0 ? " (" + org + ")" : "";
                    }

                    width: actionsColumn.width
                    height: actionButton.height

                    // Keys live on the root FocusScope: it receives active
                    // focus (ListRow pattern)
                    Keys.onReturnPressed: (event) => {
                        actionRow.activate();
                        event.accepted = true;
                    }
                    Keys.onUpPressed: (event) => {
                        if (actionRow.index > 0) {
                            actionsRepeater.itemAt(actionRow.index - 1).forceActiveFocus();
                        } else {
                            // top of the page: back to the rail
                            page.railLeft();
                        }
                        event.accepted = true;
                    }
                    Keys.onDownPressed: (event) => {
                        if (actionRow.index + 1 < actionsRepeater.count) {
                            actionsRepeater.itemAt(actionRow.index + 1).forceActiveFocus();
                        }
                        event.accepted = true;
                    }
                    Keys.onLeftPressed: (event) => {
                        page.railLeft();
                        event.accepted = true;
                    }
                    onActiveFocusChanged: {
                        if (!activeFocus && actionButton.armed) {
                            actionButton.armed = false; // leaving disarms
                        }
                    }

                    function activate() {
                        if (!page.txs || page.txs.busy)
                            return;
                        if (actionRow.actionVerb === "Remove" && !actionButton.armed) {
                            actionButton.armed = true; // two-step remove
                            return;
                        }
                        actionButton.armed = false;
                        page.runAction(actionRow.aid, actionRow.isFlatpak,
                            actionRow.actionVerb, actionRow.modelData.installed,
                            actionRow.modelData.available, actionRow.modelData.packageData);
                    }

                    Bigscreen.Button {
                        id: actionButton

                        objectName: "appDetailPage.actionButton." + actionRow.actionVerb

                        property bool armed: false

                        width: Math.min(parent.width, Kirigami.Units.gridUnit * 22)
                        enabled: !(page.txs && page.txs.busy)
                        text: actionButton.armed
                              ? "Press Return again to confirm removal"
                              : actionRow.actionVerb + actionRow.actionSuffix
                        highlighted: actionRow.activeFocus

                        onClicked: actionRow.activate()
                    }

                    // focus ring (couch-visible, same language as ListRow)
                    Rectangle {
                        anchors.fill: actionButton
                        radius: Kirigami.Units.cornerRadius * 2
                        color: actionRow.activeFocus ? Qt.alpha(Kirigami.Theme.highlightColor, 0.12) : "transparent"
                        border.width: actionRow.activeFocus ? 4 : 0
                        border.color: Kirigami.Theme.highlightColor
                        z: 1
                    }
                }
            }
        }

        Text {
            width: column.width
            // live from the submodel when covered (recomputed on catalog
            // rebuilds). The openDetail payload note applies ONLY when the
            // view has no model row at all — a model-backed page must not
            // resurrect a stale captured note after the state it described
            // is gone (the note outlived an uninstall: found live)
            readonly property bool modelBacked: artifacts !== null
            visible: modelBacked
                     ? artifacts.metadataNote !== ""
                     : (page.detail && page.detail.note !== "")
            text: modelBacked
                  ? artifacts.metadataNote
                  : (page.detail ? page.detail.note : "")
            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
            color: Kirigami.Theme.neutralTextColor
            wrapMode: Text.Wrap
        }

        Text {
            width: column.width
            visible: page.detail && page.detail.description !== ""
            text: page.detail ? page.detail.description : ""
            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 1
            color: Kirigami.Theme.disabledTextColor
            wrapMode: Text.Wrap
        }

        // ── metadata rows ───────────────────────────────────────────────
        Column {
            width: column.width
            spacing: Kirigami.Units.smallSpacing

            component MetaRow: Row {
                property string metaLabel: ""
                property string metaValue: "—"
                spacing: Kirigami.Units.gridUnit
                Text {
                    text: metaLabel
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
                    color: Kirigami.Theme.disabledTextColor
                }
                Text {
                    text: metaValue
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
                    color: Kirigami.Theme.textColor
                    elide: Text.ElideMiddle
                }
            }

            MetaRow {
                metaLabel: "Source"
                metaValue: page.detail && page.detail.origin !== ""
                           ? page.detail.origin : "—"
            }
            MetaRow {
                metaLabel: "License"
                metaValue: page.detail && page.detail.license !== ""
                           ? page.detail.license : "—"
            }
            MetaRow {
                metaLabel: "Homepage"
                metaValue: page.detail && page.detail.homepage !== ""
                           ? page.detail.homepage : "—"
            }
        }

        // ── transaction progress / error ────────────────────────────────
        Column {
            width: column.width
            spacing: Kirigami.Units.gridUnit / 2
            visible: page.txs && page.txs.busy

            QQC2.ProgressBar {
                width: parent.width
                from: 0
                to: 100
                value: page.txs ? Math.min(page.txs.progress, 100) : 0
                indeterminate: page.txs && page.txs.progress > 100
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                color: Kirigami.Theme.disabledTextColor
                text: page.txs ? page.txs.statusText : ""
                visible: text !== ""
            }
        }

        Text {
            width: column.width
            visible: page.txs && page.txs.lastError !== ""
            text: page.txs ? "Transaction error: " + page.txs.lastError : ""
            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
            color: Kirigami.Theme.negativeTextColor
            wrapMode: Text.Wrap
        }

        // ── M3.5: community ratings + reviews (ODRS) ────────────────────
        // Read-only content only: no new focusables, so the gamepad rule
        // (arrows + Return + Back) is preserved — Up/Down page scrolling
        // continues to cover this section.
        Column {
            width: column.width
            spacing: Kirigami.Units.gridUnit / 2

            readonly property bool haveRatings: page.odrsClient && page.odrsClient.state === "ok"
                && page.odrsClient.ratings["total"] > 0

            SectionHeader {
                width: column.width
                title: "Reviews"
                subtitle: {
                    if (!page.odrsClient || page.odrsClient.appId !== page.odrsAppId)
                        return "";
                    if (page.odrsClient.state === "loading")
                        return "Fetching community ratings…";
                    if (page.odrsClient.state === "unavailable")
                        return "Ratings unavailable (offline)";
                    if (page.odrsClient.state === "stale")
                        return "Cached ratings (offline)";
                    // NOTE: haveRatings lives on the wrapping Column —
                    // unqualified access from a child object is out of
                    // scope in QML (binding would error once and freeze)
                    return (page.odrsClient.ratings["total"] || 0) > 0
                        ? page.odrsClient.ratings["total"] + " community ratings"
                        : "No community ratings yet";
                }
            }

            // star histogram (total-bar split per star, like Discover's)
            Row {
                width: parent.width
                spacing: Kirigami.Units.gridUnit / 2
                visible: parent.haveRatings

                Repeater {
                    model: [5, 4, 3, 2, 1]

                    delegate: Row {
                        required property int modelData

                        readonly property int starCount:
                            page.odrsClient.ratings["star" + modelData] || 0
                        readonly property real frac: {
                            const total = page.odrsClient.ratings["total"];
                            return (total && total > 0) ? starCount / total : 0;
                        }

                        Text {
                            text: modelData
                            color: Kirigami.Theme.disabledTextColor
                            font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                            width: Kirigami.Units.gridUnit
                        }
                        Rectangle {
                            width: column.width * 0.5
                            height: Kirigami.Units.gridUnit / 2
                            radius: 3
                            color: Kirigami.Theme.alternateBackgroundColor
                            Rectangle {
                                width: parent.width * frac
                                height: parent.height
                                radius: parent.radius
                                color: Kirigami.Theme.positiveTextColor
                            }
                        }
                        Text {
                            text: starCount
                            color: Kirigami.Theme.disabledTextColor
                            font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
                        }
                    }
                }
            }

            Repeater {
                // newest five only — a TV page must stay scroll-light; the
                // full list would need focusable paging (deferred with
                // "write review")
                model: page.odrsClient && page.odrsClient.state !== "unavailable"
                       && page.odrsClient.appId === page.odrsAppId
                       ? Math.min(page.odrsClient.reviews.length, 5) : 0

                delegate: Column {
                    required property int modelData

                    width: column.width
                    spacing: Kirigami.Units.gridUnit / 4

                    readonly property var review: page.odrsClient.reviews[modelData]

                    Text {
                        width: parent.width
                        text: review.summary !== ""
                              ? review.summary
                              : review.text.split("\n")[0]
                        font.weight: Font.DemiBold
                        color: Kirigami.Theme.textColor
                        elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        text: review.text
                        color: Kirigami.Theme.textColor
                        font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
                        wrapMode: Text.Wrap
                        visible: review.summary !== "" && review.text !== ""
                    }
                    Text {
                        width: parent.width
                        text: "★".repeat(review.stars) + "☆".repeat(5 - review.stars)
                              + "  — " + (review.author !== "" ? review.author : "anonymous")
                              + (review.version !== "" ? ", version " + review.version : "")
                        color: Kirigami.Theme.disabledTextColor
                        font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 2
                        elide: Text.ElideRight
                    }
                }
            }
        }

    }
}
