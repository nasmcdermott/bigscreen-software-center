// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    InstalledPage — real installed applications list (M2 task 6: the list is
    virtualized via SectionListView; the M0 Column+Repeater instantiated all
    ~3.6k rows at once and made the page crawl).
*/


import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import org.kde.softwarecenter.catalog 1.0

import "../components"

PageBase {

    // M3.4: open the full-page detail view (AppShell hosts it)
    signal detailRequested(var data)
    id: page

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

    // M2 task 6: PageBase reanchor routes through the virtualized list
    listView: list

    CatalogModel {
        id: pageCatalog
        section: CatalogModel.Section.Installed
        // M2 task 3: bind to the shared real catalog store (assembler-fed);
        // without the context property (tests) the fixture store remains
        Component.onCompleted: if (typeof catalogStore !== "undefined" && catalogStore)
                                   store = catalogStore
        }
    CatalogFilterModel {
        id: installedModel
        source: pageCatalog
        section: CatalogModel.Section.Installed
    }

    // Focus anchoring (M1 §6.5): a background refresh that removes the
    // focused row must not leave the page focusless (D2). Store removals
    // and section-filter removals both surface as rowsRemoved here.
    Connections {
        target: installedModel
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
            title: "Installed"
            subtitle: catalogLoading
                      ? "Reading software catalog…"
                      : installedModel.count + " applications installed"
        }

        SortBar {
            id: sortBar
            filter: installedModel
            page: page
        }

        SectionState {
            width: headerColumn.width
            state: catalogLoading ? "loading"
                                  : (installedModel.count === 0 ? "empty" : "data")
            message: "No installed applications"
        }
    }

    SectionListView {
        id: list
        objectName: "installed.list"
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
        model: installedModel
        visible: installedModel.count > 0

        delegate: ListRow {
            width: ListView.view.width

            title: model.name
            description: "Installed " + model.installedVersion
            originText: model.sourceOrigin
            anchorId: model.identityId
            iconIdentityId: model.identityId
            badgeText: model.presentationStatus === CatalogModel.Status.UpdateAvailable ? "Update available" : ""
            badgeColor: Kirigami.Theme.neutralTextColor

            onActiveFocusChanged: {
                if (activeFocus) {
                    list.noteFocused(index);
                    page.noteRowFocus(model.identityId, index);
                }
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
                screenshots: model.screenshots,
                artifacts: model.artifacts
            })
            onMoveFocus: (dx, dy) => page.navigate(index, 0, dx, dy)
        }
    }

}
