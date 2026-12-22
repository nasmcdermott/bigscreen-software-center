// SPDX-FileCopyrightText: 2026 Plasma Bigscreen Software Center contributors
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import org.kde.kirigami as Kirigami

Window {
    id: root

    width: 1600
    height: 900
    visible: true
    title: "Bigscreen Discover"
    color: Kirigami.Theme.backgroundColor

    // Frameless fullscreen look only when running inside the Bigscreen shell;
    // plain desktop keeps decorations. (KWin rules handle sizing on Bigscreen;
    // we start windowed for desktop development.)
    flags: inBigscreenSession ? Qt.FramelessWindowHint : Qt.Window

    Item {
        id: scaledSurface

        width: root.width / uiSettings.scale
        height: root.height / uiSettings.scale
        anchors.centerIn: parent
        scale: uiSettings.scale

        AppShell {
            id: shell
            anchors.fill: parent

            Component.onCompleted: shell.start()
        }
    }

    onClosing: (close) => {
        close.accepted = shell.canClose()
    }
}
