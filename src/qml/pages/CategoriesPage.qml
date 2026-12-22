// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    CategoriesPage — Discover-desktop category browse: a tile grid of all
    top-level categories (from Discover's own packagekit-backend-categories
    taxonomy), drilling down into a virtualized app grid per category.

    Focus graph:
      Tiles:  arrows move (row/column, clamped), Left at column 0 -> rail,
              Return -> drill into the category's app grid
      Grid:   arrows move (internal scrolling), Left at column 0 -> rail,
              Up at row 0 -> back to the tiles, Back/Esc -> tiles
      Return  -> app detail page
*/

pragma ComponentBehavior: Bound

import QtQuick

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import org.kde.softwarecenter.catalog 1.0

import "../components"

PageBase {
    id: page
    objectName: "categoriesPage"

    // M3.4: open the full-page detail view (AppShell hosts it)
    signal detailRequested(var data)

    // Top-level categories of desktop Discover (packagekit-backend-categories
    // .xml), mapped to their primary AppStream/freedesktop-menu category.
    // Tiles without an AppStream mapping (Hardware Drivers, Plasma Addons)
    // are omitted — the catalog filter has nothing to match them against.
    readonly property var categories: [
        {label: "Internet", icon: "applications-internet", category: "Network"},
        {label: "Multimedia", icon: "applications-multimedia", category: "AudioVideo"},
        {label: "Games", icon: "applications-games", category: "Game"},
        {label: "Graphics", icon: "applications-graphics", category: "Graphics"},
        {label: "Office", icon: "applications-office", category: "Office"},
        {label: "Education", icon: "applications-education", category: "Education"},
        {label: "Science & Math", icon: "applications-science", category: "Science"},
        {label: "Development", icon: "applications-development", category: "Development"},
        {label: "Utilities", icon: "applications-utilities", category: "Utility"},
        {label: "System", icon: "applications-system", category: "System"},
        {label: "Accessibility", icon: "preferences-desktop-accessibility", category: "Accessibility"},
        {label: "Fonts", icon: "font", category: "Fonts"},
        {label: "TV Certified", icon: "applications-multimedia", category: "All", tvCertified: true}
    ]
    // Curated TV/controller-friendly clients. Rows only appear if the exact
    // identity exists in this device's assembled catalog (e.g. Flathub).
    readonly property var tvCertifiedIds: [
        "com.valvesoftware.Steam",
        "org.libretro.RetroArch",
        "rocks.shy.VacuumTube",
        "tv.plex.PlexHTPC",
        "org.jellyfin.JellyfinDesktop",
        "com.unicornsonlsd.finamp"
    ]
    readonly property bool tvCertified:
        page.drillDown && categories[activeIndex].tvCertified === true

    // -1: the tile grid; otherwise the index into `categories` being browsed
    property int activeIndex: -1
    readonly property bool drillDown: activeIndex >= 0
    readonly property string activeCategory:
        drillDown ? categories[activeIndex].category : ""
    readonly property string activeLabel:
        drillDown ? categories[activeIndex].label : ""

    // Back in a drill-down returns to the tiles — routed through the
    // shell's BackHandler via backStep() (page-level BackHandler attached
    // properties cannot preempt the shell's own)
    function backStep() {
        if (page.drillDown) {
            page.showTiles();
            return true;
        }
        return false;
    }

    function showTiles() {
        page.activeIndex = -1;
        tilesGrid.focusIndex(0);
        pageScroll.flickable.contentY = 0;
    }

    function focusInitial() {
        if (page.drillDown) {
            categoryGrid.focusInitial();
        } else {
            tilesGrid.focusInitial();
        }
        // keep the section header visible on entry
        pageScroll.flickable.contentY = 0;
    }

    // Up past the drill-down grid's first row returns to the tiles
    function upPastList() {
        if (page.drillDown) {
            page.showTiles();
        } else {
            page.railLeft();
        }
    }

    CatalogModel {
        id: pageCatalog
        section: CatalogModel.Section.Discover
        Component.onCompleted: if (typeof catalogStore !== "undefined" && catalogStore)
                                   store = catalogStore
    }

    CatalogFilterModel {
        id: categoryModel
        source: pageCatalog
        section: CatalogModel.Section.Discover
        category: page.activeCategory
        identityIds: page.tvCertified ? page.tvCertifiedIds : []
    }

    // D2 reanchor contract for the drill-down grid
    readonly property var listView: page.drillDown ? categoryGrid : null

    Bigscreen.ScrollablePage {
        id: pageScroll
        anchors.fill: parent
        background: Item {} // shell paints the dark background

        Column {
            width: parent.width
            spacing: Kirigami.Units.gridUnit

            SectionHeader {
                id: header
                title: page.drillDown ? page.activeLabel : "Categories"
                subtitle: page.drillDown
                          ? (page.tvCertified
                             ? "Curated for big-screen use · input support varies by app · "
                                 + categoryModel.count + " available"
                             : (catalogLoading
                                ? "Reading software catalog…"
                                : categoryModel.count + " applications"))
                          : "Browse by category"
            }

            // ---- drill-down: the category's app grid ----
            AppGridView {
                id: categoryGrid
                objectName: "categories.grid"

                visible: page.drillDown
                page: page
                width: parent.width
                model: categoryModel

                delegate: Item {
                    id: cardRoot
                    required property var model
                    required property int index

                    width: categoryGrid.cellWidth
                    height: categoryGrid.cellHeight

                    AppCard {
                        id: card
                        anchors.fill: parent

                        name: cardRoot.model.name
                        summary: cardRoot.model.summary
                        identityId: cardRoot.model.identityId
                        iconText: cardRoot.model.iconText
                        iconColor: cardRoot.model.iconColor
                        sourceOrigin: cardRoot.model.sourceOrigin
                        anchorId: cardRoot.model.identityId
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
                                categoryGrid.noteFocused(cardRoot.index);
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
                        onMoveFocus: (dx, dy) => categoryGrid.navigate(dx, dy)
                    }
                }
            }

            SectionState {
                visible: page.drillDown
                state: catalogLoading ? "loading"
                                      : (categoryModel.count === 0 ? "empty" : "data")
                message: page.tvCertified
                         ? "No TV Certified applications found in this software catalog"
                         : "No applications in this category"
            }

            // ---- tiles: one per Discover top-level category ----
            AppGridView {
                id: tilesGrid
                objectName: "categories.tiles"

                visible: !page.drillDown
                page: page
                width: parent.width
                model: page.categories

                delegate: FocusScope {
                    id: tileRoot
                    required property var model
                    required property int index

                    objectName: "categoryTile"
                    readonly property bool isTvCertified:
                        page.categories[tileRoot.index].tvCertified === true
                    width: tilesGrid.cellWidth
                    height: tilesGrid.cellHeight

                    readonly property bool focused: tileRoot.activeFocus

                    Keys.onPressed: (event) => {
                        switch (event.key) {
                        case Qt.Key_Left:
                        case Qt.Key_Right:
                        case Qt.Key_Up:
                        case Qt.Key_Down:
                            tilesGrid.navigate(
                                event.key === Qt.Key_Left ? -1
                                    : (event.key === Qt.Key_Right ? 1 : 0),
                                event.key === Qt.Key_Up ? -1
                                    : (event.key === Qt.Key_Down ? 1 : 0));
                            event.accepted = true;
                            break;
                        case Qt.Key_Return:
                        case Qt.Key_Enter:
                            page.activeIndex = tileRoot.index;
                            Qt.callLater(() => page.focusInitial());
                            event.accepted = true;
                            break;
                        }
                    }
                    TapHandler {
                        onTapped: {
                            page.activeIndex = tileRoot.index;
                            Qt.callLater(() => page.focusInitial());
                        }
                    }

                    onActiveFocusChanged: {
                        if (activeFocus) {
                            tilesGrid.noteFocused(tileRoot.index);
                            page.noteNonRowFocus();
                        }
                    }

                    Rectangle {
                        anchors.fill: parent
                        radius: Kirigami.Units.cornerRadius * 2
                        color: tileRoot.focused ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(1, 1, 1, 0.06)
                        border.width: tileRoot.focused ? 4 : 0
                        border.color: Kirigami.Theme.highlightColor

                        Column {
                            anchors.centerIn: parent
                            spacing: Kirigami.Units.gridUnit * 0.6

                            Kirigami.Icon {
                                anchors.horizontalCenter: parent.horizontalCenter
                                source: tileRoot.model.icon
                                width: Kirigami.Units.gridUnit * 3.5
                                height: width
                                isMask: false
                            }

                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: tileRoot.width - Kirigami.Units.gridUnit
                                horizontalAlignment: Text.AlignHCenter
                                text: tileRoot.model.label
                                font.pixelSize: Bigscreen.Units.defaultFontPixelSize + 2
                                font.weight: Font.DemiBold
                                color: Kirigami.Theme.textColor
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
    }
}
