// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    AppShell — the M0 navigation shell.

    Focus graph (documented in docs/FOCUS_GRAPH.md):

        rail ──right──▶ page initial focus
        page ──left────▶ rail current item
        Back: overlay/dialog ▸ (dialog BackHandler) ▸ rail ▸ quit request

    All sections stay loaded so returning to a section can restore the last
    focused item. Sections own their fixture models in M0.
*/

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window

import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami

import "pages" as Pages

FocusScope {
    id: root
    objectName: "appShell"
    focus: true

    // no Kirigami.Theme overrides here: the shell (and everything below)
    // follows the Plasma color scheme from the system settings

    Rectangle {
        anchors.fill: parent
        color: Kirigami.Theme.backgroundColor
        z: -1
    }

    readonly property var sections: [
        {id: "home", title: "Home"},
        {id: "categories", title: "Categories"},
        {id: "discover", title: "Discover"},
        {id: "updates", title: "Updates"},
        {id: "installed", title: "Installed"},
        {id: "sources", title: "Sources"},
        {id: "newstuff", title: "Community"},
        {id: "settings", title: "Settings"},
    ]
    property int currentSection: 0

    signal quitRequested()

    function start() {
        rail.focusCurrent();
    }

    /*
        Back policy (single, explicit):
        1. detail page open     -> close it, restore the opening section (D2)
        2. open dialog/overlay  -> handled by the dialog's own BackHandler
        3. focus inside page    -> move focus to the rail
        4. focus on rail        -> request quit
    */
    Bigscreen.BackHandler.enabled: true
    Bigscreen.BackHandler.onActivated: {
        if (detailLoader.active) {
            // detail-page-internal back steps (e.g. closing the screenshot
            // viewer) take priority over closing the page itself
            const detail = detailLoader.item;
            if (detail && detail.backStep && detail.backStep())
                return;
            root.closeDetail();
            return;
        }
        // page-level back step (e.g. Categories drill-down -> tiles)
        const backLoader = contentRepeater.itemAt(root.currentSection);
        if (backLoader && backLoader.item && backLoader.item.backStep
                && backLoader.item.backStep()) {
            return;
        }
        const fi = Window.window.activeFocusItem;
        if (rail.isRailItem(fi) || rail.isAncestorOf(fi)) {
            root.quitRequested();
        } else {
            rail.focusCurrent();
        }
    }

    /*
        M3.4: app detail layer. A pushed full page over the content area;
        the rail stays but focus lives in the detail page. data carries the
        identity's display fields plus its artifacts submodel (updates in
        place §6.2, so actions flip live after transactions).
    */
    property var detailData: null

    function openDetail(data) {
        root.detailData = data;
    }

    function closeDetail() {
        root.detailData = null;
        // D2: restore focus to the opening section's anchored row, not the
        // page top. force=true: this close is deliberate, and the closing
        // layer left focus on the shell root — the heuristic would read
        // that as a focus steal.
        const loader = contentRepeater.itemAt(root.currentSection);
        if (loader && loader.item && loader.item.reanchorFocus) {
            loader.item.reanchorFocus(true);
        }
    }

    NavigationRail {
        id: rail
        objectName: "rail"
        anchors {
            left: parent.left
            top: parent.top
            bottom: parent.bottom
        }
        model: root.sections
        currentIndex: root.currentSection

        onSectionActivated: (index) => {
            // a section switch is a top-level navigation act: an open detail
            // page must not persist above the newly activated section
            // (user report: tab switch did nothing until Escape)
            if (root.detailData !== null)
                root.closeDetail();
            root.currentSection = index;
            const loader = contentRepeater.itemAt(index);
            if (loader && loader.item) {
                loader.item.focusInitial();
            }
        }
        onRequestPageFocus: {
            const loader = contentRepeater.itemAt(root.currentSection);
            if (loader && loader.item) {
                loader.item.focusInitial();
            }
        }
        onQuitRequested: root.quitRequested()
    }

    Repeater {
        id: contentRepeater

        model: root.sections

        delegate: Loader {
            id: pageLoader

            required property int index
            required property var modelData

            anchors {
                left: rail.right
                right: parent.right
                top: parent.top
                bottom: parent.bottom
            }
            active: true // all sections stay loaded so focus can be restored
            visible: root.currentSection === index

            source: {
                switch (modelData.id) {
                case "home": return Qt.resolvedUrl("pages/HomePage.qml");
                case "categories": return Qt.resolvedUrl("pages/CategoriesPage.qml");
                case "discover": return Qt.resolvedUrl("pages/DiscoverPage.qml");
                case "updates": return Qt.resolvedUrl("pages/UpdatesPage.qml");
                case "installed": return Qt.resolvedUrl("pages/InstalledPage.qml");
                case "sources": return Qt.resolvedUrl("pages/SourcesPage.qml");
                case "settings": return Qt.resolvedUrl("pages/SettingsPage.qml");
                case "newstuff": return Qt.resolvedUrl("pages/NewStuffPage.qml");
                }
                return "";
            }

            onLoaded: {
                item.sectionId = modelData.id;
                item.railLeft.connect(() => rail.focusCurrent());
                if (item.detailRequested) {
                    item.detailRequested.connect(root.openDetail);
                }
            }
            onVisibleChanged: {
                if (visible) {
                    item.focusInitial();
                }
            }
        }
    }

    Loader {
        id: detailLoader

        anchors {
            left: rail.right
            right: parent.right
            top: parent.top
            bottom: parent.bottom
        }
        active: root.detailData !== null
        visible: active
        z: 10
        sourceComponent: appDetailComponent
        onLoaded: {
            item.railLeft.connect(() => rail.focusCurrent());
            item.detail = root.detailData;
            item.focusInitial();
        }
    }

    Component {
        id: appDetailComponent
        Pages.AppDetailPage {}
    }
}
