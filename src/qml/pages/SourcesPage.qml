// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    SourcesPage — read-only view of software sources (fixture data, M0).
    Per Phase 0.1: viewing sources and origin display only; repository
    modification is deferred and is never implemented from this page in M0.
*/


import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import org.kde.softwarecenter.catalog 1.0

import "../components"

PageBase {
    id: page

    // last toggle/backend error, shown in the section state line (M1.1)
    property string lastError: ""
    // one toggle in flight — ignore activations until it settles
    property bool toggleBusy: false

    function focusInitial() {
        list.focusInitial();
    }
    function navigate(rowIndex, col, dx, dy) {
        list.navigate(dx, dy);
    }
    // SortBar sits in the header: Up past the topmost row lands on it
    function upPastList() {
        sortBar.focusFirst();
    }

    SourceModel {
        id: sourceModel
        objectName: "sourceModel"
        Component.onCompleted: page.loadSources()
    }

    function loadSources() {
        sourceModel.loadRealState(); // async real system state (task 8)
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
            title: "Sources"
            subtitle: sourceModel.count > 0
                      ? sourceModel.count + " sources configured (M1.1 parked)"
                      : "Reading sources…"
        }

        SortBar {
            id: sortBar
            // SourceModel exposes the same sort API surface (no
            // CatalogFilterModel in between): sources have a name and a
            // last-refresh time only — version/size sorting does not apply
            sourceFilter: sourceModel
            modes: [
                { label: "A-Z", name: "Name" },
                { label: "Refreshed", name: "LastRefresh" }
            ]
            page: page
        }

        // toggle/backend error, shown where the user is looking (M1.1)
        Text {
            objectName: "sources.errorLine"
            width: headerColumn.width
            visible: page.lastError.length > 0
            text: page.lastError
            color: Kirigami.Theme.neutralTextColor
            font.pixelSize: Bigscreen.Units.defaultFontPixelSize
            wrapMode: Text.Wrap
        }

        SectionState {
            width: headerColumn.width
            state: {
                if (page.lastError.length > 0) {
                    return "error";
                }
                return sourceModel.count === 0 ? (sourceModel.loaded ? "empty" : "loading") : "data";
            }
            message: {
                if (page.lastError.length > 0) {
                    return page.lastError;
                }
                return sourceModel.loaded ? "No software sources" : "Reading software sources…";
            }
        }
    }

    SectionListView {
        id: list
        objectName: "sources.list"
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
        model: sourceModel
        visible: sourceModel.count > 0

        delegate: ListRow {
            width: ListView.view.width

            title: model.name
            description: model.kind === SourceModel.Kind.RpmRepo
                         ? ("RPM repository · "
                            + (model.appstreamCoverage
                               ? "package metadata cached"
                               : "metadata not cached"))
                         : ("Flatpak remote · "
                            + (model.appstreamCoverage
                               ? "AppStream metadata cached"
                               : "metadata not cached"))
            originText: model.originUrl
            anchorId: model.id
            badgeText: model.enabled ? "Enabled" : "Disabled"
            badgeColor: model.enabled ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.disabledTextColor

            onActiveFocusChanged: {
                if (activeFocus) {
                    list.noteFocused(index);
                    page.noteRowFocus(model.id, index);
                }
            }

            // M1.1: selecting a source toggles it directly (no confirmation
            // step) — flag change only, never any package operation.
            onActivated: {
                if (!page.toggleBusy) {
                    page.toggleBusy = true;
                    sourceModel.setSourceEnabled(model.id, !model.enabled);
                }
            }
            onMoveFocus: (dx, dy) => page.navigate(index, 0, dx, dy)
        }
    }

    listView: list

    Connections {
        target: sourceModel
        function onSourceToggleFinished(ok, error, id, enabled) {
            page.toggleBusy = false;
            page.lastError = ok ? "" : error;
        }
    }

    // rows arrive asynchronously: focus the first row once they appear,
    // but only when the page is the active section (D2)
    Connections {
        target: sourceModel
        function onLoadedChanged() {
            if (page.visible && page.focusLostOrInsidePage()) {
                page.focusInitial();
            }
        }
    }
}
