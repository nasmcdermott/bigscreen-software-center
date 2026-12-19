// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    UpdatesPage — M3.2: real PackageKit-backed updates (docs/M3_PLAN.md).

    "Check for updates" drives transactionStore.checkUpdates()
    (refreshCache + getUpdates — passwordless on the active session, like
    desktop Discover). "Update All" applies the update set through
    updatePackages(ONLY_TRUSTED) or, when the host enables
    UseOfflineUpdates, the downloadPackages + Offline::trigger path; a
    reboot banner replaces the list state once updates are staged. Rows
    mirror their transaction state from transactionStore.rowStates (native
    package name is the D1 anchor; package:<name>:<arch> comes from the row's
    artifactId).
*/

import QtQuick
import QtQuick.Controls as QQC2

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import org.kde.softwarecenter.catalog 1.0

import "../components"

PageBase {

    // M3.4: open the full-page detail view (AppShell hosts it)
    signal detailRequested(var data)
    id: page

    // M3.2: absent in unit-test fixtures without the context property
    readonly property var txs: typeof transactionStore !== "undefined"
                                   && transactionStore ? transactionStore : null

    function rows() {
        return rowColumn.children.filter((c) => c.objectName === "listRow");
    }
    readonly property int flatpakCount:
        page.txs ? page.txs.flatpakUpdates.length : 0
    readonly property int totalCount: updatesModel.count + flatpakCount
    readonly property int selectedCount:
        page.txs ? page.txs.selectedCount : 0
    // a proper subset checked: show "Update selected" (Discover applies
    // exactly the checked rows; "Update all" covers the everything-case)
    readonly property bool selectionPartial:
        page.txs && page.txs.selectionInitialized
        && page.selectedCount > 0 && page.selectedCount < page.totalCount

    function focusInitial() {
        // flatpak rows render above the catalog list (store-driven, from
        // FlatpakBridge::listUpdates — commit-level updates the version-based
        // catalog cannot see, e.g. a rebuild with no version bump)
        if (flatpakRepeater.count > 0) {
            flatpakRepeater.itemAt(0).forceActiveFocus();
        } else if (updatesModel.count > 0) {
            list.focusInitial();
        } else {
            // empty section: the list has nothing to focus, so land on the
            // Check button (else focus snaps back to the rail and the page
            // is unreachable — the empty-page grip bug)
            checkButton.forceActiveFocus();
        }
    }
    // SortBar sits between the reboot banner and the action buttons
    function enterListFromSort() {
        checkButton.forceActiveFocus();
    }
    function navigate(rowIndex, col, dx, dy) {
        if (dx === -1 && col === 0) {
            page.railLeft();
            return;
        }
        const idx = list.currentIndex < 0 ? 0 : list.currentIndex;
        if (idx + dy < 0 && dx === 0) {
            // up past the first row: last flatpak row if present, else the
            // Check for updates button
            if (flatpakRepeater.count > 0) {
                flatpakRepeater.itemAt(flatpakRepeater.count - 1).forceActiveFocus();
            } else {
                checkButton.forceActiveFocus();
            }
            return;
        }
        list.navigate(dx, dy);
    }

    // Native package artifacts use "package:<name>:<arch>"; flatpak ids use
    // "flatpak:<remote>:app/<name>/<arch>/<branch>" and key rows by the ref.
    // The old rpm: fixture form remains accepted during test migration.
    function storeKeyFromArtifactId(artifactId) {
        if (!artifactId)
            return "";
        if (artifactId.startsWith("package:") || artifactId.startsWith("rpm:")) {
            const parts = artifactId.split(":");
            return parts.length > 1 ? parts[1] : "";
        }
        if (artifactId.startsWith("flatpak:")) {
            const idx = artifactId.indexOf(":app/");
            return idx > 0 ? artifactId.substring(idx + 1) : "";
        }
        return "";
    }

    function rowTxState(artifactId) {
        const k = storeKeyFromArtifactId(artifactId);
        if (!page.txs || !k)
            return null;
        return page.txs.rowStates[k] || null;
    }

    function checkForUpdates() {
        if (page.txs)
            page.txs.checkUpdates();
    }

    CatalogModel {
        id: pageCatalog
        section: CatalogModel.Section.Updates
        // M2 task 3: bind to the shared real catalog store (assembler-fed);
        // without the context property (tests) the fixture store remains
        Component.onCompleted: if (typeof catalogStore !== "undefined" && catalogStore)
                                   store = catalogStore
        }
    CatalogFilterModel {
        id: updatesModel
        source: pageCatalog
        section: CatalogModel.Section.Updates
    }

    // Focus anchoring (M1 §6.5, D2) — see InstalledPage
    Connections {
        target: updatesModel
        function onRowsRemoved() { page.reanchorFocus(); }
    }

    readonly property int listTop: headerColumn.height + Kirigami.Units.gridUnit

    Column {
        id: headerColumn
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            margins: Kirigami.Units.gridUnit * 1.5
        }
        spacing: Kirigami.Units.gridUnit

        SectionHeader {
            width: headerColumn.width
            title: "Updates"
            subtitle: catalogLoading
                      ? "Reading software catalog…"
                      : (updatesModel.count + page.flatpakCount > 0
                         ? (updatesModel.count + page.flatpakCount) + " updates available"
                         : "Everything up to date")
        }

        // M3.2: staged offline updates (UseOfflineUpdates hosts only)
        Row {
            id: rebootBanner
            width: headerColumn.width
            spacing: Kirigami.Units.gridUnit
            visible: page.txs && page.txs.needsReboot

            Rectangle {
                width: parent.width - rebootButton.width - parent.spacing
                height: rebootButton.height
                radius: 6
                color: Qt.rgba(0.88, 0.64, 0.35, 0.18)
                border.color: Kirigami.Theme.neutralTextColor

                Text {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.gridUnit * 2
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                    color: Kirigami.Theme.neutralTextColor
                    text: "Updates are staged and will be applied at the next reboot"
                }
            }

            Bigscreen.Button {
                id: rebootButton
                objectName: "updates.rebootButton"
                text: "Reboot now"
                Keys.onUpPressed: (event) => { page.railLeft(); event.accepted = true; }
                Keys.onDownPressed: (event) => {
                    checkButton.forceActiveFocus();
                    event.accepted = true;
                }
                Keys.onLeftPressed: (event) => { page.railLeft(); event.accepted = true; }
                onClicked: {
                    // pkClient context property; logind Reboot (allow_active)
                    if (typeof pkClient !== "undefined" && pkClient)
                        pkClient.requestReboot();
                }
                onActiveFocusChanged: {
                    if (activeFocus)
                        page.noteNonRowFocus();
                }
            }
        }

        Row {
            id: sortRow
            SortBar {
                id: sortBar
                filter: updatesModel
                page: page
            }
        }

        Row {
            id: buttonRow
            spacing: Kirigami.Units.gridUnit

            Bigscreen.Button {
                id: checkButton
                objectName: "updates.checkButton"
                text: page.txs && page.txs.busy ? "Checking…" : "Check for updates"
                enabled: !(page.txs && page.txs.busy)
                onClicked: page.checkForUpdates()
                onActiveFocusChanged: {
                    if (activeFocus) {
                        page.noteNonRowFocus();
                    }
                }
                Keys.onLeftPressed: (event) => {
                    page.railLeft();
                    event.accepted = true;
                }
                Keys.onUpPressed: (event) => {
                    if (rebootBanner.visible) {
                        rebootButton.forceActiveFocus();
                    } else {
                        // the sort chips sit directly above the action row
                        sortBar.focusFirst();
                    }
                    event.accepted = true;
                }
                Keys.onRightPressed: (event) => {
                    if (updateSelectedButton.visible) {
                        updateSelectedButton.forceActiveFocus();
                        event.accepted = true;
                    } else if (updateAllButton.visible) {
                        updateAllButton.forceActiveFocus();
                        event.accepted = true;
                    } else {
                        event.accepted = false;
                    }
                }
                Keys.onDownPressed: (event) => {
                    page.focusInitial();
                    event.accepted = true;
                }
            }

            Bigscreen.Button {
                id: updateSelectedButton
                objectName: "updates.updateSelectedButton"
                text: "Update selected (" + page.selectedCount + ")"
                visible: page.selectionPartial && !(page.txs && page.txs.busy)
                enabled: !(page.txs && page.txs.busy)
                onClicked: {
                    if (page.txs)
                        page.txs.updateAll(); // applies exactly the checked rows
                }
                onActiveFocusChanged: {
                    if (activeFocus) {
                        page.noteNonRowFocus();
                    }
                }
                Keys.onLeftPressed: (event) => {
                    checkButton.forceActiveFocus();
                    event.accepted = true;
                }
                Keys.onRightPressed: (event) => {
                    if (updateAllButton.visible) {
                        updateAllButton.forceActiveFocus();
                        event.accepted = true;
                    } else {
                        event.accepted = false;
                    }
                }
                Keys.onUpPressed: (event) => {
                    if (rebootBanner.visible) {
                        rebootButton.forceActiveFocus();
                    } else {
                        page.railLeft();
                    }
                    event.accepted = true;
                }
                Keys.onDownPressed: (event) => {
                    page.focusInitial();
                    event.accepted = true;
                }
            }

            Bigscreen.Button {
                id: updateAllButton
                objectName: "updates.updateAllButton"
                text: "Update all"
                // visible whenever update ROWS are visible (M3.2 review fix):
                // gating it on the store's resolved ids left the page with
                // updates on screen but nothing to press
                visible: (updatesModel.count > 0 || page.flatpakCount > 0)
                         && !(page.txs && page.txs.busy)
                enabled: !(page.txs && page.txs.busy)
                onClicked: {
                    if (page.txs)
                        page.txs.updateAll();
                }
                onActiveFocusChanged: {
                    if (activeFocus) {
                        page.noteNonRowFocus();
                    }
                }
                Keys.onLeftPressed: (event) => {
                    if (updateSelectedButton.visible) {
                        updateSelectedButton.forceActiveFocus();
                        event.accepted = true;
                    } else {
                        checkButton.forceActiveFocus();
                        event.accepted = true;
                    }
                }
                Keys.onUpPressed: (event) => {
                    if (rebootBanner.visible) {
                        rebootButton.forceActiveFocus();
                    } else {
                        page.railLeft();
                    }
                    event.accepted = true;
                }
                Keys.onDownPressed: (event) => {
                    page.focusInitial();
                    event.accepted = true;
                }
            }
        }

        // Bulk transaction progress (checking / updating)
        Column {
            id: progressColumn
            width: headerColumn.width
            spacing: Kirigami.Units.gridUnit / 2
            visible: page.txs && page.txs.busy

            QQC2.ProgressBar {
                id: txProgress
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

        // M3.3: flatpak updates (libflatpak commit-level truth; the catalog's
        // version-based comparison cannot see rebuilds with no version bump).
        // Rows key by the "app/<name>/<arch>/<branch>" ref — the same key the
        // store uses for rowStates.
        Column {
            id: flatpakColumn
            width: headerColumn.width
            spacing: Kirigami.Units.smallSpacing
            visible: page.flatpakCount > 0

            Repeater {
                id: flatpakRepeater
                model: page.txs ? page.txs.flatpakUpdates : 0

                delegate: ListRow {
                    width: flatpakColumn.width

                    readonly property var fup: modelData
                    readonly property var txState:
                        page.txs ? (page.txs.rowStates[fup.ref] || null) : null

                    title: fup.name
                    description: fup.installedVersion !== ""
                                 ? "New build of " + fup.installedVersion + " available"
                                 : "New build available"
                    originText: "Flathub"
                    // flatpak store rows carry no catalog identityId yet —
                    // the row shows the initials tile instead of an icon
                    anchorId: fup.ref
                    selectable: true
                    checked: page.txs && page.txs.selectionInitialized
                             ? page.txs.selectedKeys[fup.ref] === true : true
                    onSelectionToggled: {
                        if (page.txs)
                            page.txs.toggleSelected(fup.ref);
                    }
                    badgeText: {
                        if (txState) {
                            switch (txState.state) {
                            case "queued": return "Queued";
                            case "running": return "Updating…";
                            case "done": return "Updated ✓";
                            case "failed": return "Failed";
                            }
                        }
                        return "Flatpak update";
                    }
                    badgeColor: {
                        if (txState) {
                            switch (txState.state) {
                            case "done": return Kirigami.Theme.positiveTextColor;
                            case "failed": return Kirigami.Theme.negativeTextColor;
                            default: return Kirigami.Theme.neutralTextColor;
                            }
                        }
                        return Kirigami.Theme.neutralTextColor;
                    }

                    onActiveFocusChanged: {
                        if (activeFocus)
                            page.noteNonRowFocus();
                    }
                    onActivated: {
                        if (page.txs)
                            page.txs.updateFlatpakRef(fup.ref);
                    }
                    onMoveFocus: (dx, dy) => {
                        if (dx === -1) {
                            page.railLeft();
                        } else if (dy === -1) {
                            if (index === 0) {
                                if (updateAllButton.visible)
                                    updateAllButton.forceActiveFocus();
                                else
                                    checkButton.forceActiveFocus();
                            } else {
                                flatpakRepeater.itemAt(index - 1).forceActiveFocus();
                            }
                        } else if (dy === 1) {
                            if (index + 1 < flatpakRepeater.count) {
                                flatpakRepeater.itemAt(index + 1).forceActiveFocus();
                            } else if (updatesModel.count > 0) {
                                list.focusInitial();
                            }
                        }
                    }
                }
            }
        }

        SectionState {
            width: headerColumn.width
            state: {
                if (page.txs && page.txs.lastError !== "")
                    return "error";
                return (updatesModel.count === 0 && page.flatpakCount === 0)
                       ? "empty" : "data";
            }
            message: {
                if (page.txs && page.txs.lastError !== "") {
                    return "Could not check for updates: " + page.txs.lastError;
                }
                return "";
            }
        }
    }

    SectionListView {
        id: list
        objectName: "updates.list"
        page: page

        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            bottom: parent.bottom
            leftMargin: Kirigami.Units.gridUnit * 1.5
            rightMargin: Kirigami.Units.gridUnit * 1.5
            topMargin: page.listTop
            bottomMargin: Kirigami.Units.gridUnit * 1.5
        }
        model: updatesModel
        visible: (page.txs == null || page.txs.lastError === "")
                 && updatesModel.count > 0

        delegate: ListRow {
            width: ListView.view.width

            readonly property var txState: page.rowTxState(model.artifactId)

            title: model.name
            description: model.installedVersion + "  →  " + model.availableVersion
            originText: model.sourceOrigin
            anchorId: model.identityId
            iconIdentityId: model.identityId
            badgeText: {
                if (txState) {
                    switch (txState.state) {
                    case "queued": return "Queued";
                    case "running":
                        return txState.progress > 100
                            ? "Updating…"
                            : "Updating… " + txState.progress + "%";
                    case "done": return "Updated ✓";
                    case "failed": return "Failed";
                    }
                }
                // transient during model churn: identity lookup can resolve
                // undefined or null before the swap settles; the attached
                // enum object too (line 329 TypeError was CatalogModel.UpdateKind
                // being undefined mid-churn, not updateKind)
                if (!model.updateKind || !CatalogModel.UpdateKind)
                    return "";
                switch (model.updateKind) {
                case CatalogModel.UpdateKind.Security: return "Security update";
                case CatalogModel.UpdateKind.Bugfix: return "Bugfix update";
                case CatalogModel.UpdateKind.Stable: return "Stable update";
                default: return "";
                }
            }
            badgeColor: {
                if (txState) {
                    switch (txState.state) {
                    case "done": return Kirigami.Theme.positiveTextColor;
                    case "failed": return Kirigami.Theme.negativeTextColor;
                    default: return Kirigami.Theme.neutralTextColor;
                    }
                }
                return Kirigami.Theme.neutralTextColor;
            }

            onActiveFocusChanged: {
                if (activeFocus) {
                    list.noteFocused(index);
                    page.noteRowFocus(model.identityId, index);
                }
            }

            selectable: true
            checked: {
                const k = storeKeyFromArtifactId(model.artifactId);
                return page.txs && page.txs.selectionInitialized
                    ? page.txs.selectedKeys[k] === true : true;
            }
            onSelectionToggled: {
                if (page.txs)
                    page.txs.toggleSelected(storeKeyFromArtifactId(model.artifactId));
            }
            onActivated: page.detailRequested({
                identityId: model.identityId,
                name: model.name,
                summary: model.summary,
                origin: model.sourceOrigin,
                note: model.metadataNote,
                description: model.description,
                license: model.projectLicense,
                homepage: model.homepageUrl,
                artifacts: model.artifacts
            })
            onMoveFocus: (dx, dy) => page.navigate(index, 0, dx, dy)
        }
    }

    listView: list

}
