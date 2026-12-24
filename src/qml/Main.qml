import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

ApplicationWindow {
    id: win
    visible: typeof StartHidden !== "undefined" ? !StartHidden : true
    width: Math.min(980, Math.max(600, (Screen.desktopAvailableWidth > 0 ? Screen.desktopAvailableWidth : 1280) - 24))
    height: Math.min(660, Math.max(340, (Screen.desktopAvailableHeight > 0 ? Screen.desktopAvailableHeight : 720) - 24))
    minimumWidth: 560
    minimumHeight: 340
    title: "ZenDrop"
    color: theme.bg

    property int currentTab: 0
    property string initialRemoteSubmode: "send"
    property string selectedConflictPolicy: App.settings.conflictPolicy || "keep_both"
    property bool confirmReplaceOverwrite: false
    readonly property bool zendropOn: App.settings.zendropEnabled !== false
    readonly property bool compactRail: win.width < 780 || win.height < 480
    property bool shuttingDown: false

    Component.onDestruction: shuttingDown = true

    onClosing: function(close) {
        if (App.requestCloseMainWindowToBackground()) {
            close.accepted = false
        }
    }

    property Theme theme: Theme {}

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
        function onPendingOfferChanged() {
            win.selectedConflictPolicy = App.settings.conflictPolicy || "keep_both"
            win.confirmReplaceOverwrite = false
        }
    }

    // Accessible keyboard navigation shortcuts (Ctrl+1..6, Ctrl+R refresh, Ctrl+Q quit, Escape dismiss)
    Shortcut { sequence: "Ctrl+1"; onActivated: win.currentTab = 0 }
    Shortcut { sequence: "Ctrl+2"; onActivated: win.currentTab = 1 }
    Shortcut { sequence: "Ctrl+3"; onActivated: win.currentTab = 2 }
    Shortcut { sequence: "Ctrl+4"; onActivated: win.currentTab = 3 }
    Shortcut { sequence: "Ctrl+5"; onActivated: win.currentTab = 4 }
    Shortcut { sequence: "Ctrl+6"; onActivated: win.currentTab = 5 }
    Shortcut { sequence: "Ctrl+R"; onActivated: App.refreshDiscovery() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: App.quitZenDrop() }
    Shortcut { sequence: "Escape"; onActivated: App.dismissActiveOverlay() }

    // First-launch onboarding gate (loaded lazily only prior to onboarding completion)
    Loader {
        anchors.fill: parent
        active: !win.shuttingDown && !App.onboardingCompleted
        visible: active
        sourceComponent: OnboardingView {
            theme: win.theme
        }
    }

    // Main coherent application shell
    RowLayout {
        anchors.fill: parent
        spacing: 0
        visible: App.onboardingCompleted

        // Left navigation rail (automatically compacts to 70px icon-only rail on small/200%-scaled viewports)
        Rectangle {
            Layout.preferredWidth: win.compactRail ? 70 : 222
            Layout.fillHeight: true
            color: theme.sidebarBg

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: win.compactRail ? 10 : 14
                spacing: win.compactRail ? 4 : 6

                // Brand lockup with Negative-Space Z logo
                RowLayout {
                    Layout.fillWidth: true
                    Layout.bottomMargin: win.compactRail ? 6 : 12
                    spacing: 11

                    Image {
                        Layout.alignment: win.compactRail ? Qt.AlignHCenter : Qt.AlignVCenter
                        width: win.compactRail ? 32 : 36
                        height: win.compactRail ? 32 : 36
                        source: theme.appLogoSource
                        sourceSize: Qt.size(72, 72)
                        smooth: true
                    }

                    ColumnLayout {
                        visible: !win.compactRail
                        spacing: 0
                        Text {
                            text: "ZenDrop"
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            color: theme.textPrimary
                        }
                        Text {
                            text: "Share seamlessly"
                            font.pixelSize: 11
                            color: theme.textSecondary
                        }
                    }
                }

                // Navigation items (focusable for keyboard Tab navigation; indices 0..4 preserved for CLI compatibility, 5 = Remote)
                Repeater {
                    model: [
                        { idx: 0, glyph: "◎", label: "Nearby", badge: App.peers.length > 0 ? String(App.peers.length) : "" },
                        { idx: 5, glyph: "⇄", label: "Remote", badge: App.remoteState.active ? "1" : "" },
                        { idx: 1, glyph: "↗", label: "Send Files", badge: App.selectedFiles.length > 0 ? String(App.selectedFiles.length) : "" },
                        { idx: 2, glyph: "⇅", label: "Transfers", badge: App.transfers.length > 0 ? String(App.transfers.length) : "" },
                        { idx: 3, glyph: "◈", label: "Trusted Devices", badge: App.trustedPeers.length > 0 ? String(App.trustedPeers.length) : "" },
                        { idx: 4, glyph: "⚙", label: "Settings", badge: "" }
                    ]
                    delegate: AbstractButton {
                        id: navBtn
                        required property var modelData
                        readonly property bool active: win.currentTab === modelData.idx
                        Layout.fillWidth: true
                        implicitHeight: win.compactRail ? 34 : 38
                        focusPolicy: Qt.TabFocus
                        Accessible.role: Accessible.Button
                        Accessible.name: navBtn.modelData.label + (navBtn.modelData.badge.length > 0 ? (" (" + navBtn.modelData.badge + ")") : "")
                        ToolTip.visible: win.compactRail && hovered
                        ToolTip.text: navBtn.modelData.label
                        onClicked: win.currentTab = modelData.idx

                        background: Rectangle {
                            radius: theme.radiusSm
                            color: navBtn.active ? theme.accentSoft : (navBtn.hovered ? theme.surface : "transparent")
                            border.width: (navBtn.active || navBtn.activeFocus) ? 1 : 0
                            border.color: navBtn.activeFocus ? theme.accent : theme.accentBorder
                        }

                        contentItem: RowLayout {
                            spacing: win.compactRail ? 0 : 10
                            Item { visible: !win.compactRail; width: 2 }
                            Text {
                                Layout.fillWidth: win.compactRail
                                horizontalAlignment: win.compactRail ? Text.AlignHCenter : Text.AlignLeft
                                text: navBtn.modelData.glyph
                                font.pixelSize: 14
                                color: navBtn.active ? theme.accent : theme.textSecondary
                            }
                            Text {
                                visible: !win.compactRail
                                text: navBtn.modelData.label
                                font.pixelSize: 13
                                font.weight: navBtn.active ? Font.DemiBold : Font.Normal
                                color: navBtn.active ? theme.textPrimary : theme.textSecondary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Rectangle {
                                visible: !win.compactRail && navBtn.modelData.badge.length > 0
                                radius: 99
                                color: navBtn.active ? theme.accent : theme.surfaceElevated
                                implicitWidth: Math.max(20, badgeLbl.implicitWidth + 10)
                                implicitHeight: 18
                                Text {
                                    id: badgeLbl
                                    anchors.centerIn: parent
                                    text: navBtn.modelData.badge
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    color: navBtn.active ? theme.onAccent : theme.textSecondary
                                }
                            }
                            Item { visible: !win.compactRail; width: 2 }
                        }
                    }
                }

                Item { Layout.fillHeight: true }

                // Compact local node status card with direct ZenDrop On / Off master switch + trayless parity controls
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: win.compactRail ? 62 : 98
                    radius: theme.radiusMd
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: win.compactRail ? 6 : 10
                        spacing: 3

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Rectangle {
                                visible: !win.compactRail
                                width: 8
                                height: 8
                                radius: 4
                                color: !win.zendropOn
                                       ? theme.textMuted
                                       : (App.activeSession.state === "connected"
                                          ? theme.success
                                          : (App.settings.discoverable ? theme.accent : theme.textSecondary))
                            }
                            Text {
                                visible: !win.compactRail
                                text: App.settings.deviceName || "Linux Device"
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                                color: theme.textPrimary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            ZenSwitch {
                                Layout.alignment: win.compactRail ? Qt.AlignHCenter : Qt.AlignVCenter
                                theme: theme
                                accessibleLabel: "ZenDrop network master toggle"
                                checked: win.zendropOn
                                onToggled: function(v) { App.setSetting("zendropEnabled", v) }
                            }
                        }
                        Text {
                            visible: !win.compactRail
                            text: !win.zendropOn
                                  ? "ZenDrop Off · Network halted"
                                  : ((App.localAddress || "Local LAN") + ":" + App.listenPort)
                            font.family: "monospace"
                            font.pixelSize: 10
                            color: theme.textSecondary
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Button {
                                visible: !win.compactRail
                                Layout.fillWidth: true
                                implicitHeight: 22
                                text: "Downloads"
                                Accessible.name: "Open received folder"
                                onClicked: App.openReceivedFolder()
                                background: Rectangle { radius: 6; color: parent.hovered ? theme.surfaceElevated : "transparent"; border.width: 1; border.color: theme.borderSubtle }
                                contentItem: Text { text: parent.text; font.pixelSize: 10; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                            }
                            Button {
                                Layout.fillWidth: true
                                implicitHeight: 22
                                text: win.compactRail ? "⏻" : "Quit"
                                Accessible.name: "Quit ZenDrop completely"
                                ToolTip.visible: win.compactRail && hovered
                                ToolTip.text: "Quit ZenDrop"
                                onClicked: App.quitZenDrop()
                                background: Rectangle { radius: 6; color: parent.hovered ? theme.dangerSoft : "transparent"; border.width: 1; border.color: parent.hovered ? theme.danger : theme.borderSubtle }
                                contentItem: Text { text: parent.text; font.pixelSize: 10; font.weight: Font.Medium; color: parent.hovered ? theme.danger : theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                            }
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
                    anchors.leftMargin: 18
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
                        contentItem: Text {
                            text: parent.text
                            font.pixelSize: 15
                            color: theme.textSecondary
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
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

            // Memory-optimized lazy view loader: only the active tab's QML tree is instantiated!
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                Loader {
                    anchors.fill: parent
                    active: !win.shuttingDown && win.currentTab === 0
                    visible: active
                    sourceComponent: NearbyView {
                        theme: win.theme
                        pageActive: win.currentTab === 0 && win.visible
                        onOpenSendRequested: win.currentTab = 1
                    }
                }
                Loader {
                    anchors.fill: parent
                    active: !win.shuttingDown && win.currentTab === 1
                    visible: active
                    sourceComponent: SendView {
                        theme: win.theme
                        onChooseDeviceRequested: win.currentTab = 0
                        onShareRemotelyRequested: {
                            win.initialRemoteSubmode = "send"
                            win.currentTab = 5
                        }
                    }
                }
                Loader {
                    anchors.fill: parent
                    active: !win.shuttingDown && win.currentTab === 5
                    visible: active
                    sourceComponent: RemoteView {
                        theme: win.theme
                        remoteSubmode: win.initialRemoteSubmode
                        onSwitchToNearbyRequested: win.currentTab = 0
                        onOpenTransfersRequested: win.currentTab = 2
                    }
                }
                Loader {
                    anchors.fill: parent
                    active: !win.shuttingDown && win.currentTab === 2
                    visible: active
                    sourceComponent: TransfersView {
                        theme: win.theme
                    }
                }
                Loader {
                    anchors.fill: parent
                    active: !win.shuttingDown && win.currentTab === 3
                    visible: active
                    sourceComponent: TrustedView {
                        theme: win.theme
                    }
                }
                Loader {
                    anchors.fill: parent
                    active: !win.shuttingDown && win.currentTab === 4
                    visible: active
                    sourceComponent: SettingsView {
                        theme: win.theme
                    }
                }
            }
        }
    }

    // Tier C / Fallback Accessible Incoming Connection Request Dialog
    // Shown automatically whenever external floating overlay is unavailable or suppressed (Tier C, animations Off, reducedMotion On, fullscreen, or DND)
    Popup {
        id: inAppRequestPopup
        visible: Boolean(App.pendingRequest.sessionId) && Boolean(App.pendingRequest.showInAppDialog)
        anchors.centerIn: parent
        width: Math.min(432, win.width - 28)
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        padding: 20
        property bool trustCheck: false
        enter: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 0.0; to: 1.0; duration: theme.reducedMotion ? 1 : 180; easing.type: Easing.OutCubic }
                NumberAnimation { property: "scale"; from: theme.reducedMotion ? 1.0 : 0.97; to: 1.0; duration: theme.reducedMotion ? 1 : 180; easing.type: Easing.OutCubic }
            }
        }
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1.0; to: 0.0; duration: theme.reducedMotion ? 1 : 130; easing.type: Easing.InQuad }
        }
        background: Rectangle {
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1
            border.color: theme.accentBorder
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Image {
                    width: 34
                    height: 34
                    source: theme.appLogoSource
                    sourceSize: Qt.size(68, 68)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Text {
                        text: App.pendingRequest.peerName || "Nearby Device"
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        color: theme.textPrimary
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                    Text {
                        text: (Boolean(App.pendingRequest.isRemote) ? "Remote · Magic Wormhole PAKE" : (App.pendingRequest.trusted ? "Trusted device" : (App.pendingRequest.qrVerified ? "QR-verified device" : "Unverified nearby peer"))) +
                              ((App.pendingRequest.fileCount || 0) > 0
                               ? (" · " + App.pendingRequest.fileCount + " file(s) · " + App.pendingRequest.totalSizeText)
                               : " · Encrypted session request")
                        font.pixelSize: 12
                        color: theme.textSecondary
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }

            Rectangle {
                visible: Boolean(App.pendingRequest.fileNames) && App.pendingRequest.fileNames.length > 0
                Layout.fillWidth: true
                implicitHeight: Math.min(96, reqPreviewCol.implicitHeight + 16)
                radius: theme.radiusSm
                color: theme.surfaceElevated
                border.width: 1
                border.color: theme.border
                ColumnLayout {
                    id: reqPreviewCol
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 2
                    Repeater {
                        model: App.pendingRequest.fileNames || []
                        delegate: Text {
                            required property string modelData
                            text: modelData
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            color: theme.textPrimary
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }
                    }
                }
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
                    Text { text: "Confirmation code"; font.pixelSize: 11; color: theme.textSecondary }
                    Item { Layout.fillWidth: true }
                    Text { text: App.pendingRequest.sasCode || ""; font.family: "monospace"; font.pixelSize: 14; font.weight: Font.Bold; color: theme.accent }
                }
            }

            CheckBox {
                visible: !Boolean(App.pendingRequest.trusted) && !Boolean(App.pendingRequest.isRemote)
                checked: inAppRequestPopup.trustCheck
                onToggled: inAppRequestPopup.trustCheck = checked
                text: "Remember this device"
                padding: 0
                spacing: 8
                indicator: Rectangle {
                    implicitWidth: 16
                    implicitHeight: 16
                    radius: 4
                    y: (parent.height - height) / 2
                    color: parent.checked ? theme.accent : "transparent"
                    border.width: 1.5
                    border.color: parent.checked ? theme.accent : theme.borderStrong
                    Text {
                        anchors.centerIn: parent
                        visible: parent.parent.checked
                        text: "✓"
                        font.pixelSize: 10
                        font.weight: Font.Bold
                        color: theme.onAccent
                    }
                }
                contentItem: Text {
                    text: parent.text
                    leftPadding: parent.indicator.width + 10
                    font.pixelSize: 12
                    color: theme.textSecondary
                    verticalAlignment: Text.AlignVCenter
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Button {
                    Layout.fillWidth: true
                    implicitHeight: 38
                    text: "Decline"
                    Accessible.role: Accessible.Button
                    Accessible.name: "Decline incoming transfer request"
                    onClicked: App.declineIncomingRequest(App.pendingRequest.sessionId)
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: parent.activeFocus ? theme.accent : theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; font.weight: Font.DemiBold; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Button {
                    Layout.fillWidth: true
                    implicitHeight: 38
                    text: "Accept"
                    Accessible.role: Accessible.Button
                    Accessible.name: "Accept incoming transfer request"
                    onClicked: App.acceptIncomingRequest(App.pendingRequest.sessionId, inAppRequestPopup.trustCheck || Boolean(App.pendingRequest.trusted))
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent; border.width: parent.activeFocus ? 1.5 : 0; border.color: theme.textPrimary }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; font.weight: Font.Bold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }

    // Incoming file transfer consent dialog (always shows file names, count, size + conflict resolution)
    Popup {
        id: transferConsentPopup
        visible: Boolean(App.pendingTransferOffer.transferId)
        anchors.centerIn: parent
        width: Math.min(452, win.width - 28)
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        padding: 20
        background: Rectangle {
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1
            border.color: theme.accentBorder
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            Text {
                text: "Incoming Files"
                font.pixelSize: 16
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: (App.pendingTransferOffer.peerName || "Connected peer") + " wants to share " +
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
                            text: modelData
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
                        onClicked: {
                            win.selectedConflictPolicy = modelData.id
                            if (modelData.id !== "replace")
                                win.confirmReplaceOverwrite = false
                        }
                        background: Rectangle { radius: 6; color: active ? theme.accentSoft : theme.surfaceElevated; border.width: 1; border.color: active ? theme.accent : theme.border }
                        contentItem: Text { text: parent.text; font.pixelSize: 11; color: active ? theme.accent : theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }
                }
            }

            CheckBox {
                visible: win.selectedConflictPolicy === "replace" && Boolean(App.pendingTransferOffer.hasConflict)
                checked: win.confirmReplaceOverwrite
                onToggled: win.confirmReplaceOverwrite = checked
                text: "Confirm Replace: overwrite existing file(s) in Receive folder"
                padding: 0
                spacing: 8
                indicator: Rectangle {
                    implicitWidth: 16
                    implicitHeight: 16
                    radius: 4
                    y: (parent.height - height) / 2
                    color: parent.checked ? theme.warning : "transparent"
                    border.width: 1.5
                    border.color: parent.checked ? theme.warning : theme.borderStrong
                    Text {
                        anchors.centerIn: parent
                        visible: parent.parent.checked
                        text: "✓"
                        font.pixelSize: 10
                        font.weight: Font.Bold
                        color: theme.onAccent
                    }
                }
                contentItem: Text {
                    text: parent.text
                    leftPadding: parent.indicator.width + 10
                    font.pixelSize: 12
                    color: theme.warning
                    verticalAlignment: Text.AlignVCenter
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
                    enabled: !(win.selectedConflictPolicy === "replace" && Boolean(App.pendingTransferOffer.hasConflict) && !win.confirmReplaceOverwrite)
                    text: "Save Files"
                    onClicked: {
                        App.acceptTransferOffer(App.pendingTransferOffer.transferId, win.selectedConflictPolicy)
                        win.currentTab = 2
                    }
                    background: Rectangle { radius: theme.radiusSm; color: parent.enabled ? theme.accent : theme.surfaceElevated }
                    contentItem: Text { text: parent.text; font.pixelSize: 13; font.weight: Font.DemiBold; color: parent.enabled ? theme.onAccent : theme.textMuted; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }
}
