import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: win
    visible: typeof StartHidden !== "undefined" ? !StartHidden : true
    width: 980
    height: 660
    minimumWidth: 760
    minimumHeight: 520
    title: "ZenDrop"
    color: theme.bg

    property int currentTab: 0
    property string selectedConflictPolicy: App.settings.conflictPolicy || "keep_both"

    Theme { id: theme }

    Connections {
        target: App
        function onNavigateToTab(tabIndex) {
            win.currentTab = tabIndex
        }
        function onRequestShowWindow() {
            win.show()
            win.raise()
            win.requestActivate()
        }
    }

    // Keyboard navigation shortcuts (Ctrl+1..5, Ctrl+R refresh)
    Shortcut { sequence: "Ctrl+1"; onActivated: win.currentTab = 0 }
    Shortcut { sequence: "Ctrl+2"; onActivated: win.currentTab = 1 }
    Shortcut { sequence: "Ctrl+3"; onActivated: win.currentTab = 2 }
    Shortcut { sequence: "Ctrl+4"; onActivated: win.currentTab = 3 }
    Shortcut { sequence: "Ctrl+5"; onActivated: win.currentTab = 4 }
    Shortcut { sequence: "Ctrl+R"; onActivated: App.refreshDiscovery() }
    Shortcut { sequence: "Escape"; onActivated: App.dismissActiveOverlay() }

    // First-launch onboarding gate
    OnboardingView {
        anchors.fill: parent
        visible: !App.onboardingCompleted
        theme: theme
    }

    // Main coherent application shell
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: App.onboardingCompleted

        // Left navigation rail
        Rectangle {
            Layout.preferredWidth: 218
            Layout.fillHeight: true
            color: theme.sidebarBg

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: 6

                // Brand lockup
                RowLayout {
                    Layout.fillWidth: true
                    Layout.bottomMargin: 12
                    spacing: 10

                    Rectangle {
                        width: 34
                        height: 34
                        radius: 10
                        color: theme.accentSoft
                        border.width: 1
                        border.color: theme.accentBorder

                        Image {
                            anchors.centerIn: parent
                            width: 20
                            height: 20
                            source: "qrc:/icons/zendrop.svg"
                            sourceSize: Qt.size(40, 40)
                            smooth: true
                        }
                    }

                    ColumnLayout {
                        spacing: 0
                        Text {
                            text: "ZenDrop"
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            color: theme.textPrimary
                        }
                        Text {
                            text: "Share seamlessly"
                            font.pixelSize: 10
                            color: theme.textSecondary
                        }
                    }
                }

                // Navigation items
                Repeater {
                    model: [
                        { idx: 0, glyph: "◎", label: "Nearby", badge: App.peers.length > 0 ? String(App.peers.length) : "" },
                        { idx: 1, glyph: "↗", label: "Send & Session", badge: App.selectedFiles.length > 0 ? String(App.selectedFiles.length) : "" },
                        { idx: 2, glyph: "⇅", label: "Transfers", badge: App.transfers.length > 0 ? String(App.transfers.length) : "" },
                        { idx: 3, glyph: "◈", label: "Trusted Devices", badge: App.trustedPeers.length > 0 ? String(App.trustedPeers.length) : "" },
                        { idx: 4, glyph: "⚙", label: "Settings", badge: "" }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool active: win.currentTab === modelData.idx
                        Layout.fillWidth: true
                        implicitHeight: 38
                        radius: theme.radiusSm
                        color: active ? theme.accentSoft : (navMouse.containsMouse ? theme.surface : "transparent")
                        border.width: active ? 1 : 0
                        border.color: theme.accentBorder

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 10
                            spacing: 10

                            Text {
                                text: modelData.glyph
                                font.pixelSize: 14
                                color: active ? theme.accent : theme.textSecondary
                            }
                            Text {
                                text: modelData.label
                                font.pixelSize: 13
                                font.weight: active ? Font.DemiBold : Font.Normal
                                color: active ? theme.textPrimary : theme.textSecondary
                                Layout.fillWidth: true
                            }
                            Rectangle {
                                visible: modelData.badge.length > 0
                                radius: 99
                                color: active ? theme.accent : theme.surfaceElevated
                                implicitWidth: Math.max(20, badgeLbl.implicitWidth + 10)
                                implicitHeight: 18
                                Text {
                                    id: badgeLbl
                                    anchors.centerIn: parent
                                    text: modelData.badge
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    color: active ? theme.onAccent : theme.textSecondary
                                }
                            }
                        }

                        MouseArea {
                            id: navMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: win.currentTab = modelData.idx
                        }
                    }
                }

                Item { Layout.fillHeight: true }

                // Compact live local node status card
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 68
                    radius: theme.radiusMd
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 3

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Rectangle {
                                width: 8
                                height: 8
                                radius: 4
                                color: App.activeSession.state === "connected"
                                       ? theme.success
                                       : (App.settings.discoverable ? theme.accent : theme.textMuted)
                            }
                            Text {
                                text: App.settings.deviceName || "Linux Device"
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                                color: theme.textPrimary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                        Text {
                            text: (App.localAddress || "Local LAN") + ":" + App.listenPort
                            font.family: "monospace"
                            font.pixelSize: 10
                            color: theme.textSecondary
                        }
                        Text {
                            text: "v" + App.version + " · TLS 1.3 mTLS"
                            font.pixelSize: 10
                            color: theme.textMuted
                        }
                    }
                }
            }

            // Hairline right divider
            Rectangle {
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: 1
                color: theme.border
            }
        }

        // Right main content area
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Subtle non-blocking status banner
            Rectangle {
                visible: App.bannerMessage.length > 0
                Layout.fillWidth: true
                implicitHeight: 38
                color: App.bannerIsError ? theme.dangerSoft : theme.accentSoft

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    spacing: 10

                    Text {
                        text: App.bannerMessage
                        font.pixelSize: 12
                        font.weight: Font.Medium
                        color: App.bannerIsError ? theme.danger : theme.textPrimary
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    Button {
                        text: "×"
                        implicitWidth: 24
                        implicitHeight: 24
                        onClicked: App.clearBanner()
                        background: Rectangle { color: "transparent" }
                        contentItem: Text { text: parent.text; font.pixelSize: 15; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: App.bannerIsError ? theme.danger : theme.accentBorder
                }
            }

            // Active view stack
            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: win.currentTab

                NearbyView {
                    theme: theme
                    pageActive: win.currentTab === 0 && win.visible
                    onOpenSendRequested: win.currentTab = 1
                }
                SendView {
                    theme: theme
                    onChooseDeviceRequested: win.currentTab = 0
                }
                TransfersView {
                    theme: theme
                }
                TrustedView {
                    theme: theme
                }
                SettingsView {
                    theme: theme
                }
            }
        }
    }

    // In-window incoming connection request fallback dialog (accessible even when animations are disabled or DND/fullscreen suppressed overlay)
    Popup {
        id: inAppRequestPopup
        visible: Boolean(App.pendingRequest.sessionId) && (!App.settings.animationsEnabled || App.settings.reducedMotion)
        anchors.centerIn: parent
        width: 420
        modal: true
        closePolicy: Popup.NoAutoClose
        padding: 22
        property bool trustCheck: false
        background: Rectangle {
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1.5
            border.color: theme.accent
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12
            Text {
                text: "Incoming Connection Request"
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: (App.pendingRequest.peerName || "Nearby device") + " (" + (App.pendingRequest.trusted ? "Trusted" : "Unverified") + ") wants to establish an encrypted session."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 38
                radius: theme.radiusSm
                color: theme.surfaceElevated
                border.width: 1
                border.color: theme.border
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    Text { text: "TLS 1.3 Security Code"; font.pixelSize: 11; color: theme.textSecondary }
                    Item { Layout.fillWidth: true }
                    Text { text: App.pendingRequest.sasCode || ""; font.family: "monospace"; font.pixelSize: 14; font.weight: Font.Bold; color: theme.accent }
                }
            }
            CheckBox {
                visible: !Boolean(App.pendingRequest.trusted)
                checked: inAppRequestPopup.trustCheck
                onToggled: inAppRequestPopup.trustCheck = checked
                text: "Trust this device's identity"
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Button {
                    Layout.fillWidth: true
                    implicitHeight: 36
                    text: "Decline"
                    onClicked: App.declineIncomingRequest(App.pendingRequest.sessionId)
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Button {
                    Layout.fillWidth: true
                    implicitHeight: 36
                    text: "Accept"
                    onClicked: App.acceptIncomingRequest(App.pendingRequest.sessionId, inAppRequestPopup.trustCheck || Boolean(App.pendingRequest.trusted))
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }

    // Incoming file transfer consent dialog (always shows file metadata + conflict action)
    Popup {
        id: transferConsentPopup
        visible: Boolean(App.pendingTransferOffer.transferId)
        anchors.centerIn: parent
        width: 450
        modal: true
        closePolicy: Popup.NoAutoClose
        padding: 22
        background: Rectangle {
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1.5
            border.color: theme.accent
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            Text {
                text: "Incoming File Transfer"
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: (App.pendingTransferOffer.peerName || "Connected peer") + " wants to send " +
                      (App.pendingTransferOffer.fileCount || 0) + " file(s) (" + (App.pendingTransferOffer.totalSizeText || "0 B") + ")."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Math.min(120, filePreviewCol.implicitHeight + 16)
                radius: theme.radiusSm
                color: theme.surfaceElevated
                border.width: 1
                border.color: theme.border
                ColumnLayout {
                    id: filePreviewCol
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 3
                    Repeater {
                        model: App.pendingTransferOffer.fileNames || []
                        delegate: Text {
                            required property string modelData
                            text: "• " + modelData
                            font.family: "monospace"
                            font.pixelSize: 11
                            color: theme.textPrimary
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Text { text: "If file exists:"; font.pixelSize: 12; color: theme.textSecondary }
                Repeater {
                    model: [
                        { id: "keep_both", label: "Keep both" },
                        { id: "skip", label: "Skip" },
                        { id: "replace", label: "Replace" }
                    ]
                    delegate: Button {
                        required property var modelData
                        readonly property bool active: win.selectedConflictPolicy === modelData.id
                        text: modelData.label
                        implicitHeight: 28
                        onClicked: win.selectedConflictPolicy = modelData.id
                        background: Rectangle { radius: 6; color: active ? theme.accentSoft : theme.surfaceElevated; border.width: 1; border.color: active ? theme.accent : theme.border }
                        contentItem: Text { text: parent.text; font.pixelSize: 11; color: active ? theme.accent : theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Button {
                    Layout.fillWidth: true
                    implicitHeight: 36
                    text: "Decline"
                    onClicked: App.declineTransferOffer(App.pendingTransferOffer.transferId)
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Button {
                    Layout.fillWidth: true
                    implicitHeight: 36
                    text: "Accept & Save"
                    onClicked: {
                        App.acceptTransferOffer(App.pendingTransferOffer.transferId, win.selectedConflictPolicy)
                        win.currentTab = 2
                    }
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }
}
