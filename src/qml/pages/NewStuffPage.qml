// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

/*
    Gamepad-first KNewStuff browser. It uses KDE's Engine and ItemsModel for
    discovery and installation, but owns the focus graph instead of using the
    mouse-oriented NewStuff.Page delegates.
*/

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2
import org.kde.bigscreen as Bigscreen
import org.kde.kirigami as Kirigami
import org.kde.newstuff as NewStuff
import org.kde.softwarecenter.knewstuff 1.0

import "../components"

PageBase {
    id: page
    objectName: "page.newstuff"

    property int selectedConfigIndex: 0
    property int focusedResultIndex: 0
    property var focusedEntry: null
    property string focusOwner: "config"
    property var selectedEntry: null
    property var selectedLinks: []
    readonly property bool hasDownloadOptions: selectedEntry
            && (selectedEntry.status === NewStuff.Entry.Downloadable
                || selectedEntry.status === NewStuff.Entry.Deleted)
            && selectedLinks.length > 1
    property int selectedLinkIndex: 0
    property string actionMessage: ""
    property bool detailsOpen: false
    property bool hasBrowsed: false

    function focusInitial() {
        if (detailsOpen) {
            if (hasDownloadOptions)
                focusDownloadLink(selectedLinkIndex);
            else
                installButton.forceActiveFocus();
        } else if (configModel.count > 0) {
            configPicker.currentIndex = selectedConfigIndex;
            configPicker.focusCurrent();
        } else {
            page.railLeft();
        }
    }

    function backStep() {
        if (detailsOpen) {
            detailsOpen = false;
            focusResult(focusedResultIndex);
            return true;
        }
        return false;
    }

    function focusSearch() {
        focusOwner = "search";
        searchField.forceActiveFocus();
    }

    function focusConfig() {
        focusOwner = "config";
        configPicker.focusCurrent();
    }

    function focusDownloadLink(index) {
        selectedLinkIndex = Math.max(0, Math.min(index, selectedLinks.length - 1));
        Qt.callLater(() => {
            const item = downloadLinkList.itemAtIndex(selectedLinkIndex);
            if (item)
                item.forceActiveFocus();
        });
    }

    function focusResult(index) {
        if (resultList.count > 0) {
            focusedResultIndex = Math.max(0, Math.min(index, resultList.count - 1));
            resultList.currentIndex = focusedResultIndex;
            focusOwner = "result";
            Qt.callLater(() => {
                const row = resultList.itemAtIndex(focusedResultIndex);
                if (row) {
                    focusedEntry = row.entry;
                    row.forceActiveFocus();
                }
            });
        } else {
            focusSearch();
        }
    }

    function openDetails(entry, links, index) {
        selectedEntry = entry;
        selectedLinks = links || [];
        selectedLinkIndex = 0;
        focusedResultIndex = index;
        actionMessage = "";
        detailsOpen = true;
        focusOwner = "details";
        Qt.callLater(() => {
            if (hasDownloadOptions)
                focusDownloadLink(0);
            else
                installButton.forceActiveFocus();
        });
    }

    function browseSelectedConfig() {
        if (!configModel || configModel.count === 0)
            return;
        selectedConfigIndex = configPicker.currentIndex;
        const config = configModel.configAt(selectedConfigIndex);
        if (!config)
            return;
        searchField.text = "";
        hasBrowsed = true;
        if (knsEngine.configFile !== config.configFile) {
            resultList.currentIndex = 0;
            focusedResultIndex = 0;
            knsEngine.configFile = config.configFile;
        }
        Qt.callLater(page.focusSearch);
    }

    Connections {
        target: resultModel
        function onModelReset() {
            if (focusOwner !== "result" || detailsOpen || !page.containsPageFocus())
                return;
            const anchoredIndex = focusedEntry ? resultModel.indexOfEntry(focusedEntry) : -1;
            const retainedIndex = Math.max(0, Math.min(focusedResultIndex, resultList.count - 1));
            Qt.callLater(() => {
                if (focusOwner !== "result" || detailsOpen || !page.containsPageFocus())
                    return;
                if (resultList.count > 0)
                    page.focusResult(anchoredIndex >= 0 ? anchoredIndex : retainedIndex);
                else
                    page.focusSearch();
            });
        }
    }

    Connections {
        target: knsEngine
        function onErrorCode(errorCode, message, metadata) {
            actionMessage = message;
        }
    }

    KNewStuffConfigModel {
        id: configModel
        objectName: "newstuff.configModel"
    }

    NewStuff.Engine {
        id: knsEngine
        objectName: "newstuff.engine"
    }

    NewStuff.ItemsModel {
        id: resultModel
        objectName: "newstuff.itemsModel"
        engine: knsEngine
    }

    Bigscreen.ScrollablePage {
        id: pageScroll
        anchors.fill: parent
        background: Item {}

        Column {
            id: content
            width: parent.width
            spacing: Kirigami.Units.gridUnit * 0.6

            SectionHeader {
                title: "Community Content"
                subtitle: "KDE community downloads"
            }

            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                color: Kirigami.Theme.disabledTextColor
                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                text: "Community-made content is user submitted. Review details before installing."
            }

            Row {
                id: configPicker
                objectName: "newstuff.configPicker"
                spacing: Kirigami.Units.smallSpacing * 2
                property int currentIndex: 0

                function itemAt(index) {
                    return configRepeater.itemAt(index);
                }
                function focusCurrent() {
                    const item = itemAt(currentIndex);
                    if (item)
                        item.forceActiveFocus();
                }

                Repeater {
                    id: configRepeater
                    model: configModel

                    delegate: FocusScope {
                        id: configChip
                        required property int index
                        required property string title
                        required property string summary

                        objectName: "newstuff.config"
                        width: chipBackground.implicitWidth
                        height: chipBackground.implicitHeight

                        Keys.onPressed: (event) => {
                            if (event.key === Qt.Key_Left) {
                                if (index === 0)
                                    page.railLeft();
                                else
                                    configPicker.itemAt(index - 1).forceActiveFocus();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Right) {
                                if (index + 1 < configRepeater.count)
                                    configPicker.itemAt(index + 1).forceActiveFocus();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Up) {
                                if (hasBrowsed)
                                    page.focusSearch();
                                else
                                    page.railLeft();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Down) {
                                if (hasBrowsed)
                                    page.focusSearch();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                configPicker.currentIndex = index;
                                page.browseSelectedConfig();
                                event.accepted = true;
                            }
                        }

                        Rectangle {
                            id: chipBackground
                            implicitWidth: chipLabel.implicitWidth + Kirigami.Units.gridUnit * 1.4
                            implicitHeight: chipLabel.implicitHeight + Kirigami.Units.gridUnit
                            radius: height / 2
                            color: configChip.activeFocus ? Kirigami.Theme.highlightColor
                                                           : configPicker.currentIndex === configChip.index
                                                                 ? Qt.rgba(1, 1, 1, 0.24)
                                                                 : Qt.rgba(1, 1, 1, 0.08)
                            border.width: configChip.activeFocus ? 3 : 0
                            border.color: Kirigami.Theme.textColor

                            Text {
                                id: chipLabel
                                anchors.centerIn: parent
                                text: configChip.title
                                color: Kirigami.Theme.textColor
                                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                            }
                        }
                    }
                }
            }

            Bigscreen.TextField {
                id: searchField
                objectName: "newstuff.search"
                width: parent.width
                enabled: hasBrowsed
                placeholderText: "Search community content…"
                onActiveFocusChanged: if (activeFocus) page.noteNonRowFocus()

                Keys.onPressed: (event) => {
                    if (event.key === Qt.Key_Left) {
                        page.railLeft();
                        event.accepted = true;
                    } else if (event.key === Qt.Key_Down) {
                        if (resultList.count > 0)
                            page.focusResult(Math.min(focusedResultIndex, resultList.count - 1));
                        event.accepted = true;
                    } else if (event.key === Qt.Key_Up) {
                        page.focusConfig();
                        event.accepted = true;
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        knsEngine.searchTerm = text.trim();
                        if (resultList.count > 0)
                            page.focusResult(0);
                        event.accepted = true;
                    }
                }
            }

            Text {
                width: parent.width
                visible: knsEngine.contentWarningType === NewStuff.Engine.Executables
                wrapMode: Text.WordWrap
                color: Kirigami.Theme.negativeTextColor
                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                text: "This category may include executable code. Install only content you trust."
            }

            Text {
                width: parent.width
                visible: !hasBrowsed
                color: Kirigami.Theme.disabledTextColor
                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                text: configModel.count > 0
                      ? "Choose a category and press Enter to browse."
                      : "No supported KDE content categories are installed."
            }

            Text {
                width: parent.width
                visible: hasBrowsed && knsEngine.isLoading
                color: Kirigami.Theme.disabledTextColor
                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                text: knsEngine.busyMessage.length > 0 ? knsEngine.busyMessage : "Loading community content…"
            }
            Text {
                width: parent.width
                visible: hasBrowsed && !knsEngine.isLoading && resultList.count === 0
                         && actionMessage.length === 0
                color: Kirigami.Theme.disabledTextColor
                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                text: searchField.text.length > 0 ? "No matching content found." : "No content found in this category."
            }

            // Engine/provider failures were previously only visible inside the
            // details overlay; show them on the main page (user report:
            // Community content never appeared to load)
            SectionState {
                width: parent.width
                visible: hasBrowsed && actionMessage.length > 0
                state: "error"
                message: actionMessage
            }

            ListView {
                id: resultList
                objectName: "newstuff.results"
                width: parent.width
                height: Math.max(0, pageScroll.height - y - Kirigami.Units.gridUnit * 3)
                clip: true
                model: resultModel
                currentIndex: 0
                spacing: Kirigami.Units.smallSpacing
                boundsBehavior: Flickable.StopAtBounds
                visible: hasBrowsed && resultList.count > 0 && !detailsOpen

                delegate: FocusScope {
                    id: resultRow
                    required property int index
                    required property string name
                    required property string shortSummary
                    required property string summary
                    required property var author
                    required property var downloadLinks
                    required property int downloadCount
                    required property int rating
                    required property var entry

                    objectName: "newstuff.result"
                    width: resultList.width
                    height: resultButton.implicitHeight + Kirigami.Units.smallSpacing * 2

                    Keys.onPressed: (event) => {
                        if (event.key === Qt.Key_Left) {
                            page.railLeft();
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Right || event.key === Qt.Key_Return
                                   || event.key === Qt.Key_Enter) {
                            page.openDetails(entry, downloadLinks, index);
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Up) {
                            if (index > 0)
                                page.focusResult(index - 1);
                            else
                                page.focusSearch();
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Down) {
                            if (index + 1 < resultList.count)
                                page.focusResult(index + 1);
                            event.accepted = true;
                        }
                    }

                    QQC2.AbstractButton {
                        id: resultButton
                        anchors.left: parent.left
                        anchors.right: parent.right
                        implicitHeight: rowContent.implicitHeight + Kirigami.Units.gridUnit
                        focusPolicy: Qt.NoFocus

                        background: Rectangle {
                            radius: Kirigami.Units.cornerRadius * 2
                            color: resultRow.activeFocus ? Qt.alpha(Kirigami.Theme.highlightColor, 0.18)
                                                        : Qt.alpha(Kirigami.Theme.textColor, 0.04)
                            border.width: resultRow.activeFocus ? 4 : 0
                            border.color: Kirigami.Theme.highlightColor
                        }

                        contentItem: Row {
                            id: rowContent
                            spacing: Kirigami.Units.gridUnit
                            leftPadding: Kirigami.Units.gridUnit
                            rightPadding: Kirigami.Units.gridUnit
                            topPadding: Kirigami.Units.smallSpacing
                            bottomPadding: Kirigami.Units.smallSpacing

                            Column {
                                width: parent.width - ratingText.implicitWidth - parent.spacing
                                spacing: Kirigami.Units.smallSpacing
                                Text {
                                    width: parent.width
                                    text: resultRow.name
                                    color: Kirigami.Theme.textColor
                                    font.pixelSize: Bigscreen.Units.headingFontPixelSize
                                    elide: Text.ElideRight
                                }
                                Text {
                                    width: parent.width
                                    text: resultRow.shortSummary.length > 0
                                          ? resultRow.shortSummary : resultRow.summary
                                    color: Kirigami.Theme.disabledTextColor
                                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                                    elide: Text.ElideRight
                                }
                                Text {
                                    width: parent.width
                                    text: (resultRow.author && resultRow.author.name
                                           ? "By " + resultRow.author.name + "  ·  " : "")
                                          + resultRow.downloadCount + " downloads"
                                    color: Kirigami.Theme.disabledTextColor
                                    font.pixelSize: Bigscreen.Units.defaultFontPixelSize - 3
                                }
                            }
                            Text {
                                id: ratingText
                                anchors.verticalCenter: parent.verticalCenter
                                text: "★ " + Math.round(resultRow.rating / 10) + "/10"
                                color: Kirigami.Theme.textColor
                                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                            }
                        }
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: detailsOpen
        color: Kirigami.Theme.backgroundColor
        z: 5

        Column {
            anchors.fill: parent
            anchors.margins: Kirigami.Units.gridUnit * 2
            spacing: Kirigami.Units.gridUnit

            SectionHeader {
                width: parent.width
                title: selectedEntry ? selectedEntry.name : "Content Details"
                subtitle: selectedEntry ? "Community content" : ""
            }

            Text {
                width: parent.width
                height: Math.min(page.height * 0.32,
                                 Math.max(0, parent.height - installButton.height
                                          - downloadLinkOptions.height - Kirigami.Units.gridUnit * 4))
                text: {
                    const summary = selectedEntry
                            ? (selectedEntry.summary || selectedEntry.shortSummary || "") : "";
                    return actionMessage.length > 0 ? summary + "\n\n" + actionMessage : summary;
                }
                color: Kirigami.Theme.textColor
                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                wrapMode: Text.WordWrap
                elide: Text.ElideRight
                clip: true
            }

            Column {
                id: downloadLinkOptions
                width: parent.width
                spacing: Kirigami.Units.smallSpacing
                visible: detailsOpen && hasDownloadOptions

                ListView {
                    id: downloadLinkList
                    width: parent.width
                    height: Math.min(contentHeight, page.height * 0.22)
                    clip: true
                    model: selectedLinks
                    spacing: Kirigami.Units.smallSpacing
                    boundsBehavior: Flickable.StopAtBounds

                    delegate: FocusScope {
                        id: downloadLinkOption
                        required property var modelData
                        required property int index
                        objectName: "newstuff.downloadLink"
                        width: downloadLinkOptions.width
                        height: optionBackground.implicitHeight

                        Keys.onPressed: (event) => {
                            if (event.key === Qt.Key_Left) {
                                page.railLeft();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Up) {
                                if (index > 0)
                                    page.focusDownloadLink(index - 1);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Down) {
                                if (index + 1 < selectedLinks.length)
                                    page.focusDownloadLink(index + 1);
                                else
                                    installButton.forceActiveFocus();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                if (selectedEntry)
                                    knsEngine.installLinkId(selectedEntry, modelData.id);
                                event.accepted = true;
                            }
                        }

                        Rectangle {
                            id: optionBackground
                            width: downloadLinkOption.width
                            implicitHeight: optionLabel.implicitHeight + Kirigami.Units.gridUnit
                            radius: Kirigami.Units.cornerRadius * 2
                            color: downloadLinkOption.activeFocus ? Kirigami.Theme.highlightColor
                                                                 : Qt.alpha(Kirigami.Theme.textColor, 0.08)
                            border.width: downloadLinkOption.activeFocus ? 4 : 0
                            border.color: Kirigami.Theme.highlightColor

                            Text {
                                id: optionLabel
                                anchors.centerIn: parent
                                width: parent.width - Kirigami.Units.gridUnit * 2
                                text: downloadLinkOption.modelData.name
                                      + (downloadLinkOption.modelData.formattedSize
                                         ? " · " + downloadLinkOption.modelData.formattedSize : "")
                                color: downloadLinkOption.activeFocus ? Kirigami.Theme.highlightedTextColor
                                                                     : Kirigami.Theme.textColor
                                font.pixelSize: Bigscreen.Units.defaultFontPixelSize
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }

            FocusScope {
                id: installButton
                objectName: "newstuff.install"
                width: Math.min(parent.width, Kirigami.Units.gridUnit * 32)
                height: installLabel.implicitHeight + Kirigami.Units.gridUnit * 1.5

                function focusInitial() { forceActiveFocus(); }

                Keys.onPressed: (event) => {
                    if (event.key === Qt.Key_Left) {
                        page.railLeft();
                        event.accepted = true;
                    } else if (event.key === Qt.Key_Up) {
                        if (page.hasDownloadOptions)
                            page.focusDownloadLink(selectedLinks.length - 1);
                        event.accepted = true;
                    } else if (event.key === Qt.Key_Down) {
                        event.accepted = true;
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        if (!selectedEntry || selectedEntry.status === NewStuff.Entry.Installed) {
                            page.backStep();
                        } else if (selectedEntry.status === NewStuff.Entry.Updateable) {
                            knsEngine.installLatest(selectedEntry);
                        } else if (selectedLinks.length === 0) {
                            page.backStep();
                        } else if (selectedLinks.length === 1) {
                            knsEngine.installLinkId(selectedEntry, NewStuff.ItemsModel.FirstLinkId);
                        } else if (page.hasDownloadOptions) {
                            page.focusDownloadLink(0);
                        }
                        event.accepted = true;
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    radius: Kirigami.Units.cornerRadius * 2
                    color: installButton.activeFocus ? Kirigami.Theme.highlightColor
                                                     : Qt.alpha(Kirigami.Theme.textColor, 0.08)
                    border.width: installButton.activeFocus ? 4 : 0
                    border.color: Kirigami.Theme.highlightColor

                    Text {
                        id: installLabel
                        anchors.centerIn: parent
                        width: parent.width - Kirigami.Units.gridUnit
                        horizontalAlignment: Text.AlignHCenter
                        text: {
                            if (!selectedEntry)
                                return "Back to results"
                            if (knsEngine.isLoading)
                                return knsEngine.busyMessage.length > 0
                                       ? knsEngine.busyMessage : "Working…"
                            if (selectedEntry.status === NewStuff.Entry.Installed)
                                return "Installed · Return to results"
                            if (selectedEntry.status === NewStuff.Entry.Updateable)
                                return "Update"
                            if (selectedLinks.length === 0)
                                return "No download available · Return to results"
                            if (selectedLinks.length > 1)
                                return "Back to results · choose an option above"
                            return "Install"
                        }
                        color: installButton.activeFocus ? Kirigami.Theme.highlightedTextColor
                                                         : Kirigami.Theme.textColor
                        font.pixelSize: Bigscreen.Units.headingFontPixelSize
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
}
