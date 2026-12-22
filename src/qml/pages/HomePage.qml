// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    HomePage — Discover-style home: a featured-recommendation banner on top,
    real category rails below.

    Focus graph:
      Left at banner pick 0 / card column 0 -> rail
      Up at banner / Up at row 0            -> rail / banner respectively
      Left/Right on banner                  -> cycle featured picks
      Left/Right                            -> previous/next card in row (clamped)
      Up at row > 0 / Down at last row      -> neighbor rows (clamped)
      Return                                -> app detail page

    Featured picks are selected deterministically from real catalog rows
    (rich metadata first: icon + description + homepage); no popularity or
    rating data exists locally, so nothing here claims to be "top rated".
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
    objectName: "homePage"

    // Same curated sections and source definitions as desktop Discover's
    // BrowsingPage.qml (Plasma 6.8): ODRS global ranks, featured JSON, and
    // rating-sorted Game/Development categories.
    readonly property var rowsModel: [
        {kind: "popular", label: "Most Popular"},
        {kind: "featured", label: "Editor’s Choice"},
        {kind: "rated", label: "Highest-Rated Games", category: "Game"},
        {kind: "rated", label: "Highest-Rated Developer Tools", category: "Development"}
    ]
    readonly property int rowCount: rowsModel.length
    property var railApps: [[], [], [], []]

    // computed from the real catalog; ordered by the synced KDE featured
    // list (featuredModel — the same JSON desktop Discover's carousel
    // fetches), then filled with local rich-metadata picks
    property var featuredPicks: []

    function rebuildRails() {
        const apps = [];
        const popular = typeof odrsRankModel !== "undefined" && odrsRankModel
            ? odrsRankModel.popularIds : [];
        const editors = typeof featuredModel !== "undefined" && featuredModel
                && featuredModel.ids.length > 0
            ? featuredModel.ids
            : page.featuredPicks.map((entry) => entry.identityId);
        const rated = typeof odrsRankModel !== "undefined" && odrsRankModel
            ? odrsRankModel.ratedIds : [];
        for (let i = 0; i < rowCount; ++i) {
            const section = rowsModel[i];
            let ids = [];
            let limit = 0;
            let category = "";
            if (section.kind === "popular") {
                ids = popular;
                limit = 8; // desktop Discover: maximumColumns * 2
            } else if (section.kind === "featured") {
                ids = editors;
            } else {
                ids = rated;
                category = section.category;
                limit = 4; // desktop Discover: maximumColumns
            }
            apps.push(pageCatalog.identityFieldsForIds(ids, category, limit));
        }
        page.railApps = apps;
    }

    function rebuildFeatured() {
        const picks = [];
        const seen = {};
        const n = pageCatalog.count;
        if (n === 0) {
            page.featuredPicks = [];
            page.rebuildRails();
            return;
        }

        // 1. KDE's featured list (synced with desktop Discover), in order
        if (typeof featuredModel !== "undefined" && featuredModel
                && featuredModel.ids.length > 0) {
            const ids = featuredModel.ids;
            for (let k = 0; k < ids.length && picks.length < 4; ++k) {
                const row = pageCatalog.rowForIdentityId(ids[k]);
                if (row < 0 || seen[ids[k]])
                    continue;
                const f = pageCatalog.identityFields(row);
                if (f.name === undefined || f.name === "")
                    continue;
                seen[ids[k]] = true;
                picks.push(f);
            }
        }

        // 2. local fill (offline / ids not in the catalog): deterministic
        // stride over the catalog, rich metadata first
        const stride = Math.max(1, Math.floor(n / 150));
        let fallback = null;
        for (let i = 0; i < n && picks.length < 4; i += stride) {
            const f = pageCatalog.identityFields(i);
            if (f.name === undefined || f.name === "" || seen[f.identityId])
                continue;
            // The offline fallback is for catalog recommendations, not
            // arbitrary search-created identities from any backend. Ranked
            // source-backed picks above remain provider-neutral.
            if (!f.appstreamCovered)
                continue;
            // rich metadata first: real icon + description + homepage
            if (f.iconText !== "" && f.description && f.description !== "" && f.homepage && f.homepage !== "") {
                picks.push(f);
                seen[f.identityId] = true;
            } else if (!fallback) {
                fallback = f;
            }
        }
        if (picks.length === 0 && fallback) {
            picks.push(fallback);
        }
        page.featuredPicks = picks;
        page.rebuildRails();
    }

    function focusInitial() {
        if (banner.visible) {
            banner.focusCurrent();
        } else {
            const row = firstNonEmptyRow();
            if (row) {
                row.focusCard(0);
            }
        }
        // ScrollablePage auto-scrolls to the focused row on focus changes,
        // which on section entry pushed the section header off-screen; show
        // the top of the page (banner and row 0 are fully visible at the top).
        pageScroll.flickable.contentY = 0;
    }

    // first category row that has cards, or null (collapsed rows stay at
    // their fixed Repeater indices)
    function firstNonEmptyRow() {
        for (let i = 0; i < rowCount; ++i) {
            const r = rowsRepeater.itemAt(i);
            if (r && r.row && r.row.cardCount() > 0) {
                return r.row;
            }
        }
        return null;
    }

    function navigate(rowIndex, col, dx, dy) {
        if (dx === -1 && col === 0) {
            page.railLeft();
            return;
        }
        // Up in the topmost card row: back to the banner (Discover flow)
        if (dy === -1 && rowIndex === 0 && dx === 0) {
            if (banner.visible) {
                banner.focusCurrent();
            } else {
                page.railLeft();
            }
            return;
        }
        let targetRow = rowIndex;
        if (dy !== 0) {
            // vertical movement skips collapsed (empty) rows, clamped at
            // the outermost non-empty rows
            targetRow = rowIndex + dy;
            while (targetRow >= 0 && targetRow < rowCount) {
                const r = rowsRepeater.itemAt(targetRow);
                if (r && r.row && r.row.cardCount() > 0) {
                    break;
                }
                targetRow += dy;
            }
            if (targetRow < 0 || targetRow >= rowCount) {
                return; // already at the first/last non-empty row
            }
        }
        let targetCol = dx !== 0 ? col + dx : col;
        const row = rowsRepeater.itemAt(targetRow) ? rowsRepeater.itemAt(targetRow).row : null;
        if (!row || row.cardCount() === 0) {
            return;
        }
        // Right/Left walk EVERY app in the category (the rail scrolls to
        // keep the focused card visible); clamped only at the category ends
        targetCol = Math.max(0, Math.min(row.cardCount() - 1, targetCol));
        row.focusCard(targetCol);
    }

    // rail/column position of the focused card (for reanchoring);
    // -1 anchors the banner
    property int anchorRail: -1
    property int anchorCol: -1

    // Focus anchoring for rails-of-rails (M1 §6.5, D2): same position in
    // the same rail; if that rail emptied, the first rail that still has
    // cards; otherwise the section default.
    // force=true: deliberate programmatic return (M3.4 detail close);
    // forwards to PageBase.applyReanchor through the _forceReanchor flag
    function reanchorFocus(force) {
        if (!force && (!rowHasFocus || overlayOpen || !focusLostOrInsidePage())) {
            return;
        }
        _forceReanchor = force === true;
        if (banner.activeFocus) {
            return; // the banner still holds focus
        }
        for (let i = 0; i < rowCount; ++i) {
            const r = rowsRepeater.itemAt(i);
            if (r && r.row && r.row.focusedCard() >= 0) {
                return; // a card still holds focus
            }
        }
        if (anchorRail < 0) {
            // the banner was the anchor (or nothing was); prefer it
            if (banner.visible) {
                banner.focusCurrent();
                return;
            }
            focusInitial();
            return;
        }
        const rail = anchorRail >= 0 ? rowsRepeater.itemAt(anchorRail) : null;
        if (rail && rail.row && rail.row.cardCount() > 0) {
            rail.row.focusCard(Math.max(0, Math.min(anchorCol, rail.row.cardCount() - 1)));
            return;
        }
        for (let i = 0; i < rowCount; ++i) {
            const r = rowsRepeater.itemAt(i);
            if (r && r.row && r.row.cardCount() > 0) {
                r.row.focusCard(0);
                return;
            }
        }
        focusInitial();
    }

    // Focus anchoring (M1 §6.5, D2) — card removals surface as rowsRemoved
    // on the shared catalog model.
    Connections {
        target: pageCatalog
        function onRowsRemoved() { page.reanchorFocus(); }
        // rebuild the featured picks when the catalog (re)populates
        function onCountChanged() {
            page.rebuildFeatured();
            page.rebuildRails();
        }
    }

    // synced KDE featured list and ODRS global ranks may arrive after the catalog
    Connections {
        target: typeof featuredModel !== "undefined" ? featuredModel : null
        function onIdsChanged() {
            page.rebuildFeatured();
            page.rebuildRails();
        }
    }
    Connections {
        target: typeof odrsRankModel !== "undefined" ? odrsRankModel : null
        function onPopularIdsChanged() { page.rebuildRails(); }
        function onRatedIdsChanged() { page.rebuildRails(); }
    }

    CatalogModel {
        id: pageCatalog
        section: CatalogModel.Section.Home
        // M2 task 3: bind to the shared real catalog store (assembler-fed);
        // without the context property (tests) the fixture store remains
        Component.onCompleted: {
            if (typeof catalogStore !== "undefined" && catalogStore)
                store = catalogStore
            page.rebuildFeatured();
        }
    }

    Bigscreen.ScrollablePage {
        id: pageScroll
        objectName: "homeScrollPage"
        anchors.fill: parent
        background: Item {} // shell paints the dark background

        Column {
            width: parent.width
            spacing: Kirigami.Units.gridUnit * 1.5

            SectionHeader {
                objectName: "homeHeader"
                title: "Home"
                subtitle: catalogLoading
                          ? "Reading software catalog…"
                          : pageCatalog.count + " applications for this device"
            }

            SectionState {
                state: catalogLoading ? "loading"
                                      : (pageCatalog.count === 0 ? "empty" : "data")
                message: "No applications found in the software catalog"
            }

            FeaturedBanner {
                id: banner
                picks: page.featuredPicks

                onActivated: (data) => page.detailRequested(data)
                onMoveFocus: (dx, dy) => {
                    if (dx < 0 || dy < 0) {
                        page.railLeft();
                    } else if (dy > 0) {
                        const row = page.firstNonEmptyRow();
                        if (row) {
                            row.focusCard(0);
                        }
                    }
                }
                onActiveFocusChanged: if (activeFocus) {
                    page.noteRowFocus("", -1);
                    page.anchorRail = -1;
                    page.anchorCol = -1;
                }
            }

            Repeater {
                id: rowsRepeater

                model: page.rowsModel

                delegate: Column {
                    id: rowColumn
                    required property var modelData
                    required property int index

                    readonly property string rowKind: modelData.kind
                    readonly property string rowLabel: modelData.label

                    // Keep the four fixed Discover sections addressable by
                    // index, but collapse any section with no local matches.
                    visible: page.railApps[index] && page.railApps[index].length > 0

                    width: parent.width
                    readonly property Item row: cardsRow

                    Text {
                        text: rowColumn.rowLabel
                        font.pixelSize: Bigscreen.Units.headingFontPixelSize
                        color: Kirigami.Theme.textColor
                    }

                    CardRow {
                        id: cardsRow
                        width: rowColumn.width
                        objectName: "homeCardRow." + rowColumn.rowLabel
                        model: page.railApps[rowColumn.index] || []

                        delegate: Item {
                            id: cardRoot
                            required property var modelData
                            required property int index

                            width: card.width
                            height: card.height

                            AppCard {
                                id: card
                                compact: true
                                availableWidth: cardsRow.width

                                name: cardRoot.modelData.name || ""
                                summary: cardRoot.modelData.summary || ""
                                identityId: cardRoot.modelData.identityId || ""
                                iconText: cardRoot.modelData.iconText || ""
                                iconColor: cardRoot.modelData.iconColor || Kirigami.Theme.highlightColor
                                sourceOrigin: cardRoot.modelData.origin || ""

                                onActiveFocusChanged: {
                                    if (activeFocus) {
                                        page.noteRowFocus(cardRoot.modelData.identityId || "", -1);
                                        page.anchorRail = rowColumn.index;
                                        page.anchorCol = cardRoot.index;
                                    }
                                }

                                onActivated: page.detailRequested(cardRoot.modelData)
                                onMoveFocus: (dx, dy) => page.navigate(rowColumn.index, cardRoot.index, dx, dy)
                            }
                        }
                    }
                }
            }
        }
    }

}
