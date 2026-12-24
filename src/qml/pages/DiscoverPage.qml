// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    DiscoverPage — search + category chips + result grid (M3.6: the grid is
    a virtualized AppGridView — only viewport cards exist).

    Focus graph:
      Left at column 0 (search/chips/grid) -> rail
      Search: Down -> chips; Left -> rail
      Chips:  Up -> search, Down -> grid current card, Left/Right -> chip
      Grid:   Up at row 0 -> chips; Left at column 0 -> rail;
              Left/Right/Down within grid (clamped; scrolling is internal)
      Return  -> full detail page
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
        searchField.forceActiveFocus();
        // keep the section header visible on entry (see other pages)
        pageScroll.flickable.contentY = 0;
    }

    // Up past the grid's first row lands on the category chips (the page
    // has no SortBar — PageBase's default railLeft is overridden here)
    function upPastList() {
        chips.focusFirst();
    }

    function focusGrid() {
        if (grid.count > 0)
            grid.focusIndex(0);
    }

    CatalogModel {
        id: pageCatalog
        section: CatalogModel.Section.Discover
        // M2 task 3: bind to the shared real catalog store (assembler-fed);
        // without the context property (tests) the fixture store remains
        Component.onCompleted: if (typeof catalogStore !== "undefined" && catalogStore)
                                   store = catalogStore
        }
    CatalogFilterModel {
        id: resultModel
        source: pageCatalog
        section: CatalogModel.Section.Discover
        searchText: searchField.query
        category: chips.currentCategory
    }

    // Snap Store hits are merged into the shared catalog as stable identities;
    // the ordinary catalog filter/grid/details then handle every source alike.
    // D2 reanchor contract: the virtualized grid plays the listView role
    // (off-screen cards do not exist; PageBase reanchors via the view)
    readonly property var listView: grid

    // Focus anchoring (M1 §6.5, D2) — see InstalledPage
    Connections {
        target: resultModel
        function onRowsRemoved() { page.reanchorFocus(); }
    }

    Bigscreen.ScrollablePage {
        id: pageScroll
        anchors.fill: parent
        background: Item {} // shell paints the dark background

        Column {
            width: parent.width
            spacing: Kirigami.Units.gridUnit

            SectionHeader {
                title: "Discover"
                subtitle: catalogLoading
                          ? "Reading software catalog…"
                          : pageCatalog.count + " applications in the catalog"
            }

            Bigscreen.TextField {
                id: searchField
                objectName: "discover.search"

                // Virtual keyboards commit text with a trailing newline;
                // filtering on the raw committed text matched nothing.
                readonly property string query: text.replace(/[\n\r]/g, "")

                anchors.left: parent.left
                anchors.right: parent.right
                placeholderText: "Search applications…"

                onActiveFocusChanged: {
                    if (activeFocus) {
                        page.noteNonRowFocus();
                    }
                }

                Keys.onDownPressed: (event) => {
                    chips.focusFirst();
                    event.accepted = true;
                }
                Keys.onUpPressed: (event) => {
                    // back to the rail (search is the first content element)
                    page.railLeft();
                    event.accepted = true;
                }
                Keys.onLeftPressed: (event) => {
                    page.railLeft();
                    event.accepted = true;
                }
                onTextChanged: {
                    if (typeof snapStoreModel !== "undefined" && snapStoreModel)
                        snapStoreModel.searchText = searchField.query;
                }
            }

            Row {
                id: chips

                property string currentCategory: "All"

                spacing: Kirigami.Units.smallSpacing * 2

                function focusFirst() {
                    const chip = children.find((c) => c.objectName === "discover.chip");
                    if (chip) {
                        chip.forceActiveFocus();
                    }
                }
                function chipAt(i) {
                    return children.filter((c) => c.objectName === "discover.chip")[i];
                }
                function chipCount() {
                    return children.filter((c) => c.objectName === "discover.chip").length;
                }
                function selectCategory(name) {
                    currentCategory = name;
                    if (grid.count > 0) {
                        grid.focusIndex(0);
                    }
                }

                Repeater {
                    model: ["All", "Network", "AudioVideo", "Game", "Utility", "Graphics", "Office"]

                    delegate: FocusScope {
                        id: chip

                        required property int index
                        required property string modelData

                        objectName: "discover.chip"
                        width: chipBg.implicitWidth
                        height: chipBg.implicitHeight

                        readonly property bool selected: chips.currentCategory === modelData

                        onActiveFocusChanged: {
                            if (activeFocus) {
                                page.noteNonRowFocus();
                            }
                        }

                        Keys.onLeftPressed: (event) => {
                            if (index === 0) {
                                page.railLeft();
                            } else {
                                chips.chipAt(index - 1).forceActiveFocus();
                            }
                            event.accepted = true;
                        }
                        Keys.onRightPressed: (event) => {
                            if (index + 1 < chips.chipCount()) {
                                chips.chipAt(index + 1).forceActiveFocus();
                            }
                            event.accepted = true;
                        }
                        Keys.onUpPressed: (event) => {
                            searchField.forceActiveFocus();
                            event.accepted = true;
                        }
                        Keys.onDownPressed: (event) => {
                            page.focusGrid();
                            event.accepted = true;
                        }
                        Keys.onReturnPressed: (event) => {
                            chips.selectCategory(modelData);
                            event.accepted = true;
                        }

                        Rectangle {
                            id: chipBg

                            anchors.fill: parent
                            implicitWidth: chipLabel.implicitWidth + Kirigami.Units.gridUnit * 1.6
                            implicitHeight: chipLabel.implicitHeight + Kirigami.Units.gridUnit
                            radius: height / 2
                            color: {
                                if (chip.activeFocus) {
                                    return Kirigami.Theme.highlightColor;
                                }
                                return chip.selected ? Qt.rgba(1, 1, 1, 0.3) : Qt.rgba(1, 1, 1, 0.1);
                            }
                            border.width: chip.activeFocus ? 3 : 0
                            border.color: Kirigami.Theme.textColor

                            Text {
                                id: chipLabel
                                anchors.centerIn: parent
                                text: chip.modelData
                                font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 4
                                color: Kirigami.Theme.textColor
                            }
                        }

                        TapHandler {
                            onTapped: chips.selectCategory(chip.modelData)
                        }
                    }
                }
            }

            AppGridView {
                id: grid
                objectName: "discover.grid"

                page: page

                width: parent.width
                model: resultModel

                delegate: Item {
                    // required model/index live on the delegate ROOT: context
                    // injection (ComponentBehavior: Bound) does not reach
                    // nested children
                    id: cardRoot
                    required property var model
                    required property int index

                    width: grid.cellWidth
                    height: grid.cellHeight

                    AppCard {
                        id: card
                        anchors.fill: parent

                        name: cardRoot.model.name
                        summary: cardRoot.model.summary
                        identityId: cardRoot.model.identityId
                        iconText: cardRoot.model.iconText
                        iconColor: cardRoot.model.iconColor
                        sourceOrigin: cardRoot.model.sourceOrigin
                        anchorId: model.identityId
                        statusText: {
                            switch (cardRoot.model.presentationStatus) {
                            case CatalogModel.Status.IsInstalled: return "Installed";
                            case CatalogModel.Status.UpdateAvailable: return "Update available";
                            default: return "";
                            }
                        }
                        statusColor:
                            cardRoot.model.presentationStatus === CatalogModel.Status.UpdateAvailable
                            ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.positiveTextColor

                        onActiveFocusChanged: {
                            if (activeFocus) {
                                grid.noteFocused(cardRoot.index);
                                page.noteRowFocus(cardRoot.model.identityId, cardRoot.index);
                            }
                        }

                        onActivated: page.detailRequested({
                            identityId: cardRoot.model.identityId,
                            name: cardRoot.model.name,
                            summary: cardRoot.model.summary,
                            origin: cardRoot.model.sourceOrigin,
                            note: cardRoot.model.metadataNote,
                            description: cardRoot.model.description,
                            license: cardRoot.model.projectLicense,
                            homepage: cardRoot.model.homepageUrl,
                            screenshots: cardRoot.model.screenshots,
                            artifacts: cardRoot.model.artifacts
                        })
                        onMoveFocus: (dx, dy) => grid.navigate(dx, dy)
                    }
                }
            }

            SectionState {
                state: catalogLoading
                       || (resultModel.count === 0 && typeof snapStoreModel !== "undefined"
                           && snapStoreModel && snapStoreModel.loading)
                       ? "loading" : (resultModel.count === 0 ? "empty" : "data")
                message: typeof snapStoreModel !== "undefined" && snapStoreModel
                         && snapStoreModel.loading && resultModel.count === 0
                         ? "Searching Snap Store…"
                         : "No results. Try a different search or category."
            }

            SectionState {
                visible: typeof snapStoreModel !== "undefined" && snapStoreModel
                         && snapStoreModel.error.length > 0
                state: "error"
                message: typeof snapStoreModel !== "undefined" && snapStoreModel
                         ? snapStoreModel.error : ""
            }

        }
    }
}
