import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var theme
    property bool pageActive: true
    signal openSendRequested()

    readonly property bool zendropOn: App.settings.zendropEnabled !== false
    readonly property bool isRadar: (App.settings.discoveryViewMode || "radar") === "radar"
    readonly property bool discoverable: zendropOn && Boolean(App.settings.discoverable) && !Boolean(App.settings.hiddenTrustedOnly) && (App.settings.allowIncomingRequests !== false)
    property bool showManualSheet: false
    property bool showQrSheet: false
    property int sweepEpoch: 0

    Connections {
        target: App
        function onNetworkChanged() {
            if (root.zendropOn && root.pageActive && !theme.reducedMotion)
                sweepAnim.restart()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 18

        // Header + Primary Send / Receive actions
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Text {
                    text: "Nearby Devices"
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    text: !root.zendropOn
                          ? "ZenDrop is turned off · Local discovery and incoming connections are paused"
                          : (discoverable
                             ? ("Visible as " + App.settings.deviceName + " · " + (App.localAddress || "Local LAN") + ":" + App.listenPort)
                             : ("Hidden on network · Listening on port " + App.listenPort + " · Enable Receive to appear nearby"))
                    font.pixelSize: 12
                    color: theme.textSecondary
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }

            // Segmented Radar / List view toggle
            Rectangle {
                implicitWidth: 138
                implicitHeight: 34
                radius: theme.radiusSm
                color: theme.surface
                border.width: 1
                border.color: theme.border

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 3
                    spacing: 2

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 6
                        color: root.isRadar ? theme.accentSoft : "transparent"
                        Text {
                            anchors.centerIn: parent
                            text: "Radar"
                            font.pixelSize: 12
                            font.weight: root.isRadar ? Font.DemiBold : Font.Normal
                            color: root.isRadar ? theme.accent : theme.textSecondary
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: App.setSetting("discoveryViewMode", "radar")
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 6
                        color: !root.isRadar ? theme.accentSoft : "transparent"
                        Text {
                            anchors.centerIn: parent
                            text: "List"
                            font.pixelSize: 12
                            font.weight: !root.isRadar ? Font.DemiBold : Font.Normal
                            color: !root.isRadar ? theme.accent : theme.textSecondary
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: App.setSetting("discoveryViewMode", "list")
                        }
                    }
                }
            }

            Button {
                implicitHeight: 34
                text: "Refresh"
                onClicked: App.refreshDiscovery()
                background: Rectangle {
                    radius: theme.radiusSm
                    color: parent.hovered ? theme.accentSoft : theme.surface
                    border.width: 1
                    border.color: theme.border
                }
                contentItem: Text {
                    text: parent.text
                    font.pixelSize: 12
                    color: theme.textPrimary
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        // Large, unmistakable Send and Receive action cards
        RowLayout {
            Layout.fillWidth: true
            spacing: 14

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 82
                radius: theme.radiusMd
                color: sendMouse.containsMouse ? theme.accentSoft : theme.surface
                border.width: 1
                border.color: sendMouse.containsMouse ? theme.accent : theme.border

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 14

                    Rectangle {
                        width: 44
                        height: 44
                        radius: 12
                        color: theme.accent
                        Text {
                            anchors.centerIn: parent
                            text: "↗"
                            font.pixelSize: 20
                            font.weight: Font.Bold
                            color: theme.onAccent
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: "Send Files"
                            font.pixelSize: 15
                            font.weight: Font.DemiBold
                            color: theme.textPrimary
                        }
                        Text {
                            text: App.selectedFiles.length > 0
                                  ? (App.selectedFiles.length + " item(s) staged · " + App.formatBytes(App.selectedTotalBytes))
                                  : "Choose files or folders to share over TLS 1.3"
                            font.pixelSize: 12
                            color: theme.textSecondary
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                }

                MouseArea {
                    id: sendMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.openSendRequested()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 82
                radius: theme.radiusMd
                color: root.discoverable ? theme.accentSoft : theme.surface
                border.width: 1
                border.color: root.discoverable ? theme.accent : theme.border

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 14

                    Rectangle {
                        width: 44
                        height: 44
                        radius: 12
                        color: root.discoverable ? theme.accent : theme.surfaceElevated
                        border.width: root.discoverable ? 0 : 1
                        border.color: theme.border
                        Text {
                            anchors.centerIn: parent
                            text: "↙"
                            font.pixelSize: 20
                            font.weight: Font.Bold
                            color: root.discoverable ? theme.onAccent : theme.textPrimary
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: root.discoverable ? "Receiving · Discoverable" : "Receive Files"
                            font.pixelSize: 15
                            font.weight: Font.DemiBold
                            color: theme.textPrimary
                        }
                        Text {
                            text: root.discoverable
                                  ? "Nearby Linux devices can request a connection"
                                  : "Tap to become visible on your local network"
                            font.pixelSize: 12
                            color: theme.textSecondary
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    ZenSwitch {
                        theme: root.theme
                        checked: root.discoverable
                        onToggled: function(v) {
                            if (v && !root.zendropOn)
                                App.setSetting("zendropEnabled", true)
                            if (v && App.settings.allowIncomingRequests === false)
                                App.setSetting("allowIncomingRequests", true)
                            App.setSetting("hiddenTrustedOnly", false)
                            App.setSetting("discoverable", v)
                        }
                    }
                }
            }
        }

        // Main discovery viewport: Animated Device Radar OR Compact Accessible List
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1
            border.color: theme.border
            clip: true

            // DISABLED STATE
            ColumnLayout {
                visible: !root.zendropOn
                anchors.centerIn: parent
                spacing: 10

                Image {
                    Layout.alignment: Qt.AlignHCenter
                    width: 52
                    height: 52
                    opacity: 0.72
                    source: theme.appLogoSource
                    sourceSize: Qt.size(104, 104)
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: "ZenDrop is turned off"
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: "Advertising, network discovery, and incoming connection listeners are halted."
                    font.pixelSize: 12
                    color: theme.textSecondary
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    text: "Turn On ZenDrop"
                    implicitHeight: 36
                    implicitWidth: 156
                    onClicked: App.setSetting("zendropEnabled", true)
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }

            // RADAR MODE
            Item {
                anchors.fill: parent
                visible: root.zendropOn && root.isRadar

                // Concentric ambient rings (active ONLY when visible + window active + not reduced motion)
                Item {
                    id: radarCenter
                    anchors.centerIn: parent
                    width: Math.min(parent.width, parent.height) - 36
                    height: width

                    Repeater {
                        model: 3
                        delegate: Rectangle {
                            required property int index
                            anchors.centerIn: parent
                            width: radarCenter.width * (0.34 + index * 0.28)
                            height: width
                            radius: width / 2
                            color: "transparent"
                            border.width: 1
                            border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.18 - index * 0.04)
                        }
                    }

                    // Bounded entrance/refresh discovery sweep (2 sweeps then settles to 0% CPU / 0 FPS idle!)
                    Rectangle {
                        id: pulseRing
                        anchors.centerIn: parent
                        width: radarCenter.width * 0.25
                        height: width
                        radius: width / 2
                        color: "transparent"
                        border.width: 1.5
                        border.color: theme.accent
                        opacity: 0.0
                        visible: root.zendropOn && root.pageActive && !theme.reducedMotion && sweepAnim.running

                        ParallelAnimation {
                            id: sweepAnim
                            running: false
                            loops: 2
                            NumberAnimation {
                                target: pulseRing
                                property: "width"
                                from: Math.max(60, radarCenter.width * 0.22)
                                to: Math.max(180, radarCenter.width * 0.94)
                                duration: 1800
                                easing.type: Easing.OutCubic
                            }
                            SequentialAnimation {
                                NumberAnimation { target: pulseRing; property: "opacity"; from: 0.0; to: 0.34; duration: 320 }
                                NumberAnimation { target: pulseRing; property: "opacity"; from: 0.34; to: 0.0; duration: 1480 }
                            }
                        }

                        Component.onCompleted: {
                            if (root.zendropOn && root.pageActive && !theme.reducedMotion)
                                sweepAnim.start()
                        }
                    }

                    // Local device hub center
                    Rectangle {
                        anchors.centerIn: parent
                        width: 72
                        height: 72
                        radius: 36
                        color: theme.surfaceElevated
                        border.width: 2
                        border.color: root.discoverable ? theme.accent : theme.border

                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 1
                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                text: theme.avatarGlyph(App.settings.avatarId || "wave")
                                font.pixelSize: 20
                                font.weight: Font.Bold
                                color: root.discoverable ? theme.accent : theme.textSecondary
                            }
                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                text: "This PC"
                                font.pixelSize: 9
                                font.weight: Font.Medium
                                color: theme.textSecondary
                            }
                        }
                    }

                    // Genuine discovered peers placed radially (never implying physical direction/distance)
                    Repeater {
                        model: App.peers
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            readonly property int totalCount: Math.max(1, App.peers.length)
                            readonly property real angle: (index / totalCount) * Math.PI * 2.0 - Math.PI / 2.0
                            readonly property real orbitR: Math.max(92, Math.min(radarCenter.width * 0.36, 155))

                            width: 170
                            height: 62
                            radius: theme.radiusMd
                            x: radarCenter.width / 2 + Math.cos(angle) * orbitR - width / 2
                            y: radarCenter.height / 2 + Math.sin(angle) * orbitR - height / 2
                            color: peerHover.containsMouse ? theme.surfaceElevated : theme.bg
                            border.width: modelData.connected ? 1.5 : 1
                            border.color: modelData.connected ? theme.accent : (peerHover.containsMouse ? theme.accentBorder : theme.border)

                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 10

                                Rectangle {
                                    width: 36
                                    height: 36
                                    radius: 10
                                    color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                                    Text {
                                        anchors.centerIn: parent
                                        text: theme.avatarGlyph(modelData.avatarId)
                                        font.pixelSize: 15
                                        font.weight: Font.Bold
                                        color: theme.avatarTint(modelData.avatarId)
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: modelData.displayName
                                        font.pixelSize: 12
                                        font.weight: Font.DemiBold
                                        color: theme.textPrimary
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: modelData.connected ? "Connected" : (!modelData.compatible ? "Incompatible" : (modelData.trusted ? "Trusted · Ready" : "Nearby · Tap to connect"))
                                        font.pixelSize: 10
                                        color: modelData.connected ? theme.accent : (!modelData.compatible ? theme.danger : theme.textSecondary)
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                }
                            }

                            MouseArea {
                                id: peerHover
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: App.connectToDevice(modelData.deviceId)
                            }
                        }
                    }
                }

                // Helpful empty state at bottom of radar when no devices are found yet
                Text {
                    visible: App.peers.length === 0
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 20
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: "Listening for ZenDrop devices on your local network… Use Manual IP or QR pairing if multicast is restricted."
                    font.pixelSize: 12
                    color: theme.textSecondary
                }
            }

            // ACCESSIBLE COMPACT LIST MODE
            Item {
                anchors.fill: parent
                visible: root.zendropOn && !root.isRadar

                ListView {
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 8
                    clip: true
                    model: App.peers

                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 64
                        radius: theme.radiusMd
                        color: theme.surfaceElevated
                        border.width: modelData.connected ? 1.5 : 1
                        border.color: modelData.connected ? theme.accent : theme.border

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            spacing: 12

                            Rectangle {
                                width: 38
                                height: 38
                                radius: 10
                                color: theme.accentSoft
                                Text {
                                    anchors.centerIn: parent
                                    text: theme.avatarGlyph(modelData.avatarId)
                                    font.pixelSize: 16
                                    font.weight: Font.Bold
                                    color: theme.avatarTint(modelData.avatarId)
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                RowLayout {
                                    spacing: 6
                                    Text {
                                        text: modelData.displayName
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                        color: theme.textPrimary
                                    }
                                    Rectangle {
                                        visible: modelData.trusted
                                        radius: 99
                                        color: theme.accentSoft
                                        implicitWidth: 56
                                        implicitHeight: 18
                                        Text {
                                            anchors.centerIn: parent
                                            text: "Trusted"
                                            font.pixelSize: 10
                                            font.weight: Font.DemiBold
                                            color: theme.accent
                                        }
                                    }
                                    Rectangle {
                                        visible: !modelData.compatible
                                        radius: 99
                                        color: theme.dangerSoft
                                        implicitWidth: 82
                                        implicitHeight: 18
                                        Text {
                                            anchors.centerIn: parent
                                            text: "Incompatible"
                                            font.pixelSize: 10
                                            font.weight: Font.DemiBold
                                            color: theme.danger
                                        }
                                    }
                                }
                                Text {
                                    text: modelData.host + ":" + modelData.port + " · via " + modelData.source
                                    font.family: "monospace"
                                    font.pixelSize: 11
                                    color: theme.textSecondary
                                }
                            }

                            Button {
                                enabled: modelData.compatible && !modelData.connected
                                text: modelData.connected ? "Connected" : "Connect"
                                implicitHeight: 34
                                implicitWidth: 96
                                onClicked: App.connectToDevice(modelData.deviceId)
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: parent.enabled ? (parent.hovered ? Qt.lighter(theme.accent, 1.07) : theme.accent) : theme.surface
                                    border.width: parent.enabled ? 0 : 1
                                    border.color: theme.border
                                }
                                contentItem: Text {
                                    text: parent.text
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                    color: parent.enabled ? theme.onAccent : theme.textSecondary
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                    }
                }

                ColumnLayout {
                    visible: App.peers.length === 0
                    anchors.centerIn: parent
                    spacing: 6
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: "No nearby ZenDrop devices detected yet"
                        font.pixelSize: 15
                        font.weight: Font.Medium
                        color: theme.textPrimary
                    }
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: "Open ZenDrop on another Kali or Linux computer on the same LAN, or connect manually below."
                        font.pixelSize: 12
                        color: theme.textSecondary
                    }
                }
            }
        }

        // Bottom fallback controls: Manual IP:Port & QR Pairing
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Button {
                implicitHeight: 36
                text: "Connect via Local IP"
                onClicked: root.showManualSheet = true
                background: Rectangle {
                    radius: theme.radiusSm
                    color: parent.hovered ? theme.accentSoft : theme.surface
                    border.width: 1
                    border.color: theme.border
                }
                contentItem: Text {
                    text: parent.text
                    font.pixelSize: 12
                    color: theme.textPrimary
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }

            Button {
                implicitHeight: 36
                text: "QR Pairing Code"
                onClicked: root.showQrSheet = true
                background: Rectangle {
                    radius: theme.radiusSm
                    color: parent.hovered ? theme.accentSoft : theme.surface
                    border.width: 1
                    border.color: theme.border
                }
                contentItem: Text {
                    text: parent.text
                    font.pixelSize: 12
                    color: theme.textPrimary
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }

            Item { Layout.fillWidth: true }

            Text {
                text: App.peers.length + (App.peers.length === 1 ? " device nearby" : " devices nearby")
                font.pixelSize: 12
                color: theme.textSecondary
            }
        }
    }

    // Manual local IP connection modal
    Popup {
        id: manualPopup
        visible: root.showManualSheet
        onClosed: root.showManualSheet = false
        anchors.centerIn: parent
        width: 400
        modal: true
        padding: 22
        background: Rectangle {
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1
            border.color: theme.border
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            Text {
                text: "Connect by Local IP"
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: "Use this when local multicast or mDNS discovery is blocked on your network."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: manualHostInput
                    Layout.fillWidth: true
                    implicitHeight: 36
                    placeholderText: "192.168.1.25"
                    color: theme.textPrimary
                    placeholderTextColor: theme.textMuted
                    background: Rectangle {
                        radius: theme.radiusSm
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: parent.activeFocus ? theme.accent : theme.border
                    }
                }
                TextField {
                    id: manualPortInput
                    implicitWidth: 96
                    implicitHeight: 36
                    placeholderText: "Port"
                    color: theme.textPrimary
                    placeholderTextColor: theme.textMuted
                    validator: IntValidator { bottom: 1; top: 65535 }
                    background: Rectangle {
                        radius: theme.radiusSm
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: parent.activeFocus ? theme.accent : theme.border
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: "Cancel"
                    implicitHeight: 34
                    onClicked: root.showManualSheet = false
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Button {
                    text: "Connect"
                    implicitHeight: 34
                    onClicked: {
                        App.connectManual(manualHostInput.text, parseInt(manualPortInput.text || "0"))
                        root.showManualSheet = false
                    }
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }

    // Authenticated QR-assisted pairing modal
    Popup {
        id: qrPopup
        visible: root.showQrSheet
        onClosed: root.showQrSheet = false
        anchors.centerIn: parent
        width: 440
        modal: true
        padding: 22
        background: Rectangle {
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1
            border.color: theme.border
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            Text {
                text: "Authenticated QR Pairing"
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: "Encodes your local IP, port, ephemeral pairing token, and pinned SPKI fingerprint."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                width: 196
                height: 196
                radius: theme.radiusMd
                color: "#ffffff"
                border.width: 1
                border.color: theme.border

                Image {
                    anchors.fill: parent
                    anchors.margins: 10
                    source: App.pairQrSvg
                    fillMode: Image.PreserveAspectFit
                    smooth: false
                }
            }

            TextField {
                id: qrUriReadonly
                Layout.fillWidth: true
                implicitHeight: 34
                readOnly: true
                selectByMouse: true
                text: App.pairUri
                font.family: "monospace"
                font.pixelSize: 10
                color: theme.textSecondary
                background: Rectangle {
                    radius: theme.radiusSm
                    color: theme.surfaceElevated
                    border.width: 1
                    border.color: theme.border
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

            Text {
                text: "Or paste another device's zendrop://pair URI:"
                font.pixelSize: 12
                font.weight: Font.Medium
                color: theme.textPrimary
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: pasteQrInput
                    Layout.fillWidth: true
                    implicitHeight: 36
                    placeholderText: "zendrop://pair?..."
                    font.family: "monospace"
                    font.pixelSize: 11
                    color: theme.textPrimary
                    placeholderTextColor: theme.textMuted
                    background: Rectangle {
                        radius: theme.radiusSm
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: parent.activeFocus ? theme.accent : theme.border
                    }
                }
                Button {
                    text: "Pair"
                    implicitHeight: 36
                    onClicked: {
                        App.connectPairQr(pasteQrInput.text)
                        pasteQrInput.text = ""
                        root.showQrSheet = false
                    }
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }
}
