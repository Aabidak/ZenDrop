import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root
    required property var theme
    signal switchToNearbyRequested()
    signal openTransfersRequested()

    // "send" | "receive"
    property string remoteSubmode: {
        const rs = App.remoteState
        if (rs.active && !rs.isSender) return "receive"
        return "send"
    }

    readonly property var rs: App.remoteState
    readonly property string rState: rs.state || "idle"
    readonly property bool rActive: Boolean(rs.active)
    readonly property bool rPaused: Boolean(rs.paused)
    readonly property bool zendropOn: App.settings.zendropEnabled !== false
    property bool confirmRemoteReplace: false

    function formatCountdown(sec) {
        const s = Math.max(0, Math.floor(sec || 0))
        const m = Math.floor(s / 60)
        const r = s % 60
        return m + ":" + (r < 10 ? ("0" + r) : String(r))
    }

    FileDialog {
        id: remoteFilePicker
        title: "Select Files for Remote Sharing"
        fileMode: FileDialog.OpenFiles
        onAccepted: App.addLocalUrls(selectedFiles)
    }

    FolderDialog {
        id: remoteFolderPicker
        title: "Select Folder for Remote Sharing"
        onAccepted: App.addLocalUrls([selectedFolder])
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 18

        // Header + Send / Receive Segmented Switch
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Text {
                    text: "Remote Sharing"
                    font.pixelSize: 21
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    text: !root.zendropOn
                          ? "ZenDrop is turned off · Enable ZenDrop to create or join remote invitations"
                          : "One-time end-to-end encrypted connection codes via Magic Wormhole (SPAKE2)"
                    font.pixelSize: 12
                    color: theme.textSecondary
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }

            // Segmented Send / Receive selector
            Rectangle {
                implicitWidth: 184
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
                        color: root.remoteSubmode === "send" ? theme.accentSoft : "transparent"
                        Text {
                            anchors.centerIn: parent
                            text: "Send"
                            font.pixelSize: 12
                            font.weight: root.remoteSubmode === "send" ? Font.DemiBold : Font.Normal
                            color: root.remoteSubmode === "send" ? theme.accent : theme.textSecondary
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            enabled: !root.rActive || Boolean(root.rs.isSender)
                            onClicked: root.remoteSubmode = "send"
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: 6
                        color: root.remoteSubmode === "receive" ? theme.accentSoft : "transparent"
                        Text {
                            anchors.centerIn: parent
                            text: "Receive"
                            font.pixelSize: 12
                            font.weight: root.remoteSubmode === "receive" ? Font.DemiBold : Font.Normal
                            color: root.remoteSubmode === "receive" ? theme.accent : theme.textSecondary
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            enabled: !root.rActive || !Boolean(root.rs.isSender)
                            onClicked: root.remoteSubmode = "receive"
                        }
                    }
                }
            }
        }

        // Disabled state guard
        Rectangle {
            visible: !root.zendropOn
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1
            border.color: theme.border

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(380, parent.width - 40)
                spacing: 12

                Image {
                    Layout.alignment: Qt.AlignHCenter
                    width: 56
                    height: 56
                    source: theme.appLogoSource
                    sourceSize: Qt.size(112, 112)
                    opacity: 0.72
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: "ZenDrop is turned off"
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: "Turn on ZenDrop to create one-time remote invitations or receive files with a connection code."
                    font.pixelSize: 12
                    color: theme.textSecondary
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 164
                    implicitHeight: 36
                    text: "Turn on ZenDrop"
                    onClicked: App.setSetting("zendropEnabled", true)
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text {
                        text: parent.text
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        color: theme.onAccent
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        // ============================================================
        // MODE 1: REMOTE SEND (Left: Staged Payload | Right: One-Time Code & Session)
        // ============================================================
        RowLayout {
            visible: root.zendropOn && root.remoteSubmode === "send"
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            // Left panel: File & folder staging
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredWidth: 380
                Layout.fillHeight: true
                radius: theme.radiusLg
                color: sendDropArea.containsDrag ? theme.accentSoft : theme.surface
                border.width: sendDropArea.containsDrag ? 2 : 1
                border.color: sendDropArea.containsDrag ? theme.accent : theme.border

                DropArea {
                    id: sendDropArea
                    anchors.fill: parent
                    enabled: !root.rActive
                    onDropped: function(drop) {
                        if (drop.hasUrls)
                            App.addLocalUrls(drop.urls)
                    }
                }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 12

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text {
                                text: "Payload"
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                                color: theme.textPrimary
                            }
                            Text {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: App.selectedFiles.length > 0
                                      ? (App.selectedFiles.length + (App.selectedFiles.length === 1 ? " item" : " items") + " · " + App.formatBytes(App.selectedTotalBytes))
                                      : "Drop files or folders to share"
                                font.pixelSize: 12
                                color: theme.textSecondary
                            }
                        }

                        Button {
                            visible: App.selectedFiles.length > 0 && !root.rActive
                            text: "Clear"
                            leftPadding: 10
                            rightPadding: 10
                            implicitHeight: 28
                            onClicked: App.clearSelectedFiles()
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: 6

                        Button {
                            enabled: !root.rActive
                            text: "+ Files"
                            leftPadding: 11
                            rightPadding: 11
                            implicitHeight: 28
                            onClicked: remoteFilePicker.open()
                            background: Rectangle { radius: theme.radiusSm; color: parent.hovered ? theme.accentSoft : theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 12; color: parent.enabled ? theme.textPrimary : theme.textMuted; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }

                        Button {
                            enabled: !root.rActive
                            text: "+ Folder"
                            leftPadding: 11
                            rightPadding: 11
                            implicitHeight: 28
                            onClicked: remoteFolderPicker.open()
                            background: Rectangle { radius: theme.radiusSm; color: parent.hovered ? theme.accentSoft : theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 12; color: parent.enabled ? theme.textPrimary : theme.textMuted; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }

                        Button {
                            enabled: !root.rActive
                            text: "+ Clipboard"
                            leftPadding: 11
                            rightPadding: 11
                            implicitHeight: 28
                            onClicked: App.stageClipboardText()
                            background: Rectangle { radius: theme.radiusSm; color: parent.hovered ? theme.accentSoft : theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 12; color: parent.enabled ? theme.textPrimary : theme.textMuted; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

                    // Empty drop hint
                    Item {
                        visible: App.selectedFiles.length === 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ColumnLayout {
                            anchors.centerIn: parent
                            width: parent.width - 24
                            spacing: 6
                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                text: "No files selected"
                                font.pixelSize: 14
                                font.weight: Font.Medium
                                color: theme.textPrimary
                            }
                            Text {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                text: "Add files or a folder here to generate a single-use encrypted invitation code."
                                font.pixelSize: 12
                                color: theme.textSecondary
                            }
                        }
                    }

                    // Staged files list
                    ListView {
                        visible: App.selectedFiles.length > 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: App.selectedFiles

                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            width: ListView.view.width
                            height: 46
                            radius: theme.radiusSm
                            color: theme.surfaceElevated
                            border.width: 1
                            border.color: theme.borderSubtle

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 11
                                anchors.rightMargin: 8
                                spacing: 10

                                Rectangle {
                                    width: 28
                                    height: 28
                                    radius: 6
                                    color: theme.accentSoft
                                    Text {
                                        anchors.centerIn: parent
                                        text: modelData.isDir ? "DIR" : (modelData.ext ? modelData.ext.toUpperCase().slice(0, 4) : "FILE")
                                        font.pixelSize: 8
                                        font.weight: Font.Bold
                                        color: theme.accent
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: modelData.name
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                        color: theme.textPrimary
                                        elide: Text.ElideMiddle
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: modelData.isDir ? ((modelData.subCount || 0) + " files · " + modelData.sizeText) : modelData.sizeText
                                        font.pixelSize: 11
                                        color: theme.textSecondary
                                    }
                                }

                                Button {
                                    visible: !root.rActive
                                    text: "×"
                                    implicitWidth: 26
                                    implicitHeight: 26
                                    onClicked: App.removeSelectedFile(index)
                                    background: Rectangle { radius: 6; color: parent.hovered ? theme.dangerSoft : "transparent" }
                                    contentItem: Text { text: parent.text; font.pixelSize: 15; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                            }
                        }
                    }
                }
            }

            // Right panel: Invitation Code & Live Connection Lifecycle
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredWidth: 360
                Layout.fillHeight: true
                radius: theme.radiusLg
                color: theme.surface
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 20
                    spacing: 14

                    Text {
                        text: "One-Time Invitation"
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        color: theme.textPrimary
                    }

                    // 1. Idle / Ready to generate
                    ColumnLayout {
                        visible: root.rState === "idle" || (!root.rs.isSender && !root.rActive)
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 14

                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: "Creates a single-use Magic Wormhole invitation code. Both endpoints authenticate with SPAKE2 and confirm before any file data leaves your computer."
                            font.pixelSize: 12
                            color: theme.textSecondary
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: policyCol.implicitHeight + 20
                            radius: theme.radiusSm
                            color: theme.surfaceElevated
                            border.width: 1
                            border.color: theme.borderSubtle

                            ColumnLayout {
                                id: policyCol
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 4

                                RowLayout {
                                    Layout.fillWidth: true
                                    Text { text: "Transport"; font.pixelSize: 12; color: theme.textSecondary }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: (App.settings.remoteAllowDirectP2p !== false && App.settings.remoteAllowRelayFallback !== false)
                                              ? "Direct P2P + Encrypted Relay"
                                              : (App.settings.remoteAllowDirectP2p !== false ? "Direct P2P only" : "Encrypted Relay only")
                                        font.pixelSize: 12
                                        font.weight: Font.Medium
                                        color: theme.textPrimary
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text { text: "Integrity"; font.pixelSize: 12; color: theme.textSecondary }
                                    Item { Layout.fillWidth: true }
                                    Text { text: "NaCl SecretBox + SHA-256"; font.pixelSize: 12; font.weight: Font.Medium; color: theme.textPrimary }
                                }
                            }
                        }

                        Item { Layout.fillHeight: true }

                        Button {
                            Layout.fillWidth: true
                            implicitHeight: 40
                            enabled: App.selectedFiles.length > 0
                            text: "Create invitation code"
                            onClicked: App.createRemoteInvitation()
                            background: Rectangle {
                                radius: theme.radiusSm
                                color: parent.enabled ? (parent.hovered ? Qt.lighter(theme.accent, 1.06) : theme.accent) : theme.surfaceElevated
                                border.width: parent.enabled ? 0 : 1
                                border.color: theme.border
                            }
                            contentItem: Text {
                                text: parent.text
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                color: parent.enabled ? theme.onAccent : theme.textMuted
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }

                    // 2. Active or Terminal Sender States
                    ColumnLayout {
                        visible: root.rState !== "idle" && (Boolean(root.rs.isSender) || root.rActive)
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 14

                        // Invitation code well (shown while waiting for recipient to enter code)
                        Rectangle {
                            visible: root.rState === "invitation_ready" || root.rState === "connecting_mailbox"
                            Layout.fillWidth: true
                            implicitHeight: 116
                            radius: theme.radiusMd
                            color: theme.surfaceElevated
                            border.width: 1
                            border.color: theme.accentBorder

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 8

                                RowLayout {
                                    Layout.fillWidth: true
                                    Text {
                                        text: root.rState === "connecting_mailbox" ? "Allocating channel..." : "Share with recipient"
                                        font.pixelSize: 12
                                        color: theme.textSecondary
                                    }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        visible: root.rState === "invitation_ready"
                                        text: "Expires in " + root.formatCountdown(root.rs.expirySec)
                                        font.family: "monospace"
                                        font.pixelSize: 11
                                        color: (root.rs.expirySec || 0) < 30 ? theme.warning : theme.textSecondary
                                    }
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: root.rs.code || "..."
                                    font.family: "monospace"
                                    font.pixelSize: 19
                                    font.weight: Font.DemiBold
                                    color: theme.accent
                                    elide: Text.ElideRight
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    visible: (root.rs.code || "").length > 0
                                    Button {
                                        text: "Copy code"
                                        implicitHeight: 28
                                        implicitWidth: 96
                                        onClicked: App.copyToClipboard(root.rs.code)
                                        background: Rectangle { radius: 6; color: theme.accentSoft; border.width: 1; border.color: theme.accentBorder }
                                        contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                    }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: "Single-use PAKE"
                                        font.pixelSize: 11
                                        color: theme.textMuted
                                    }
                                }
                            }
                        }

                        // Peer authenticated / confirmed / transferring / terminal status box
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: liveSendCol.implicitHeight + 24
                            radius: theme.radiusMd
                            color: theme.surfaceElevated
                            border.width: 1
                            border.color: root.rState === "failed" || root.rState === "expired"
                                          ? theme.danger
                                          : (root.rState === "completed" ? theme.success : theme.border)

                            ColumnLayout {
                                id: liveSendCol
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 8

                                RowLayout {
                                    Layout.fillWidth: true
                                    Text {
                                        text: {
                                            switch (root.rState) {
                                            case "connecting_mailbox": return "Connecting to rendezvous server"
                                            case "invitation_ready": return "Waiting for recipient to enter code"
                                            case "peer_authenticated_pending": return "Authenticated · Pending recipient approval"
                                            case "establishing_transit": return "Negotiating direct P2P / relay channel"
                                            case "channel_confirmed": return "Connection confirmed · " + (root.rs.transportMode || "Encrypted")
                                            case "transferring": return "Streaming via " + (root.rs.transportMode || "Encrypted channel")
                                            case "completed": return "Transfer verified (SHA-256)"
                                            case "declined": return "Transfer declined"
                                            case "expired": return "Invitation expired"
                                            case "cancelled": return "Invitation cancelled"
                                            default: return "Connection failed"
                                            }
                                        }
                                        font.pixelSize: 13
                                        font.weight: Font.DemiBold
                                        color: (root.rState === "failed" || root.rState === "expired")
                                               ? theme.danger
                                               : (root.rState === "completed" ? theme.success : theme.textPrimary)
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }

                                Text {
                                    visible: (root.rs.statusDetail || "").length > 0
                                    text: root.rs.statusDetail || ""
                                    font.pixelSize: 12
                                    color: theme.textSecondary
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }

                                RowLayout {
                                    visible: (root.rs.verifierCode || "").length > 0
                                    Layout.fillWidth: true
                                    Text { text: "Verification code"; font.pixelSize: 11; color: theme.textSecondary }
                                    Item { Layout.fillWidth: true }
                                    Text { text: root.rs.verifierCode || ""; font.family: "monospace"; font.pixelSize: 12; font.weight: Font.Bold; color: theme.accent }
                                }

                                // Progress bar during transfer
                                ColumnLayout {
                                    visible: root.rState === "transferring" || root.rState === "completed"
                                    Layout.fillWidth: true
                                    spacing: 4

                                    Rectangle {
                                        Layout.fillWidth: true
                                        height: 6
                                        radius: 3
                                        color: theme.surface
                                        Rectangle {
                                            width: parent.width * Math.max(0, Math.min(1, root.rs.progress || 0))
                                            height: parent.height
                                            radius: 3
                                            color: root.rState === "completed" ? theme.success : theme.accent
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        Text {
                                            text: (root.rs.transferredText || "0 B") + " / " + (root.rs.totalText || "0 B")
                                            font.family: "monospace"
                                            font.pixelSize: 10
                                            color: theme.textSecondary
                                        }
                                        Item { Layout.fillWidth: true }
                                        Text {
                                            visible: (root.rs.speedText || "").length > 0
                                            text: root.rs.speedText || ""
                                            font.family: "monospace"
                                            font.pixelSize: 10
                                            color: theme.accent
                                        }
                                    }
                                }
                            }
                        }

                        Item { Layout.fillHeight: true }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10

                            Button {
                                visible: root.rState === "transferring"
                                Layout.fillWidth: true
                                implicitHeight: 38
                                text: root.rPaused ? "Resume" : "Pause"
                                onClicked: root.rPaused ? App.resumeTransfer(root.rs.sessionId) : App.pauseTransfer(root.rs.sessionId)
                                background: Rectangle { radius: theme.radiusSm; color: root.rPaused ? theme.accentSoft : theme.surfaceElevated; border.width: 1; border.color: root.rPaused ? theme.accentBorder : theme.border }
                                contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: root.rPaused ? Font.DemiBold : Font.Medium; color: root.rPaused ? theme.accent : theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                            }

                            Button {
                                visible: root.rActive
                                Layout.fillWidth: true
                                implicitHeight: 38
                                text: root.rState === "invitation_ready" ? "Cancel invitation" : "Cancel transfer"
                                onClicked: App.cancelRemoteSession()
                                background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                                contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                            }

                            Button {
                                visible: !root.rActive
                                Layout.fillWidth: true
                                implicitHeight: 38
                                text: "New invitation"
                                onClicked: App.resetRemoteState()
                                background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                                contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                            }
                        }
                    }
                }
            }
        }

        // ============================================================
        // MODE 2: REMOTE RECEIVE (Code Entry + Explicit Consent + Verification)
        // ============================================================
        Item {
            visible: root.zendropOn && root.remoteSubmode === "receive"
            Layout.fillWidth: true
            Layout.fillHeight: true

            Rectangle {
                anchors.top: parent.top
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(540, parent.width)
                implicitHeight: recvCol.implicitHeight + 44
                radius: theme.radiusLg
                color: theme.surface
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    id: recvCol
                    anchors.fill: parent
                    anchors.margins: 22
                    spacing: 14

                    Text {
                        text: "Receive with Connection Code"
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        color: theme.textPrimary
                    }

                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: "Enter the sender's one-time code to authenticate over SPAKE2. You will preview the incoming files and explicitly approve before any transfer starts."
                        font.pixelSize: 12
                        color: theme.textSecondary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        TextField {
                            id: codeInputField
                            Layout.fillWidth: true
                            implicitHeight: 40
                            enabled: !root.rActive
                            placeholderText: "e.g. 7-guitarist-revenge"
                            placeholderTextColor: theme.textMuted
                            font.family: "monospace"
                            font.pixelSize: 14
                            color: theme.textPrimary
                            leftPadding: 12
                            rightPadding: 12
                            onAccepted: {
                                if (!root.rActive && text.trim().length > 0)
                                    App.joinRemoteCode(text)
                            }
                            background: Rectangle {
                                radius: theme.radiusSm
                                color: theme.surfaceElevated
                                border.width: 1
                                border.color: codeInputField.activeFocus ? theme.accent : theme.border
                            }
                        }

                        Button {
                            implicitWidth: 118
                            implicitHeight: 40
                            enabled: !root.rActive && codeInputField.text.trim().length > 0
                            text: "Connect"
                            onClicked: App.joinRemoteCode(codeInputField.text)
                            background: Rectangle {
                                radius: theme.radiusSm
                                color: parent.enabled ? (parent.hovered ? Qt.lighter(theme.accent, 1.06) : theme.accent) : theme.surfaceElevated
                                border.width: parent.enabled ? 0 : 1
                                border.color: theme.border
                            }
                            contentItem: Text {
                                text: parent.text
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                color: parent.enabled ? theme.onAccent : theme.textMuted
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            text: "Destination: " + (App.settings.receiveDir || "")
                            font.family: "monospace"
                            font.pixelSize: 11
                            color: theme.textSecondary
                            elide: Text.ElideMiddle
                            Layout.fillWidth: true
                        }
                        Button {
                            text: "Open folder"
                            implicitHeight: 26
                            onClicked: App.openReceivedFolder()
                            background: Rectangle { radius: 6; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }

                    // Live Receiver Session Status / Inline Consent Mirror
                    Rectangle {
                        visible: root.rState !== "idle" && !Boolean(root.rs.isSender)
                        Layout.fillWidth: true
                        implicitHeight: rxLiveCol.implicitHeight + 24
                        radius: theme.radiusMd
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: (root.rState === "failed" || root.rState === "expired")
                                      ? theme.danger
                                      : (root.rState === "completed" ? theme.success : theme.accentBorder)

                        ColumnLayout {
                            id: rxLiveCol
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 10

                            Text {
                                text: {
                                    switch (root.rState) {
                                    case "joining_code": return "Authenticating connection code..."
                                    case "peer_authenticated_pending": return "Incoming files from " + (root.rs.peerName || "Remote Peer")
                                    case "establishing_transit": return "Establishing encrypted data channel..."
                                    case "channel_confirmed": return "Connected via " + (root.rs.transportMode || "Encrypted channel")
                                    case "transferring": return "Receiving via " + (root.rs.transportMode || "Encrypted channel")
                                    case "completed": return "Received and verified (SHA-256)"
                                    case "declined": return "Transfer declined"
                                    case "cancelled": return "Connection cancelled"
                                    default: return "Connection failed"
                                    }
                                }
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                                color: (root.rState === "failed" || root.rState === "expired")
                                       ? theme.danger
                                       : (root.rState === "completed" ? theme.success : theme.textPrimary)
                                Layout.fillWidth: true
                            }

                            Text {
                                visible: root.rState === "peer_authenticated_pending"
                                text: (root.rs.offerCount || 1) + ((root.rs.offerCount || 1) === 1 ? " file" : " files") +
                                      " · " + (root.rs.offerSizeText || "0 B") +
                                      ((root.rs.verifierCode || "").length > 0 ? (" · Verification " + root.rs.verifierCode) : "")
                                font.pixelSize: 12
                                color: theme.textSecondary
                                Layout.fillWidth: true
                            }

                            Text {
                                visible: root.rState !== "peer_authenticated_pending" && (root.rs.statusDetail || "").length > 0
                                text: root.rs.statusDetail || ""
                                font.pixelSize: 12
                                color: theme.textSecondary
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }

                            CheckBox {
                                visible: root.rState === "peer_authenticated_pending" &&
                                         (App.settings.conflictPolicy || "keep_both") === "replace" &&
                                         Boolean(root.rs.offerHasConflict)
                                checked: root.confirmRemoteReplace
                                onToggled: root.confirmRemoteReplace = checked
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

                            // Inline Accept / Decline controls (synced identically with the Top-Center Dropdown Panel!)
                            RowLayout {
                                visible: root.rState === "peer_authenticated_pending"
                                Layout.fillWidth: true
                                spacing: 10

                                Button {
                                    Layout.fillWidth: true
                                    implicitHeight: 35
                                    text: "Decline"
                                    onClicked: App.declineIncomingRequest(root.rs.sessionId)
                                    background: Rectangle { radius: theme.radiusSm; color: theme.surface; border.width: 1; border.color: theme.border }
                                    contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                                Button {
                                    Layout.fillWidth: true
                                    implicitHeight: 35
                                    enabled: !((App.settings.conflictPolicy || "keep_both") === "replace" && Boolean(root.rs.offerHasConflict) && !root.confirmRemoteReplace)
                                    text: "Accept transfer"
                                    onClicked: {
                                        root.confirmRemoteReplace = false
                                        App.acceptIncomingRequest(root.rs.sessionId, false)
                                    }
                                    background: Rectangle { radius: theme.radiusSm; color: parent.enabled ? theme.accent : theme.surfaceElevated }
                                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: parent.enabled ? theme.onAccent : theme.textMuted; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                            }

                            // Transfer progress bar
                            ColumnLayout {
                                visible: root.rState === "transferring" || root.rState === "completed"
                                Layout.fillWidth: true
                                spacing: 4

                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 6
                                    radius: 3
                                    color: theme.surface
                                    Rectangle {
                                        width: parent.width * Math.max(0, Math.min(1, root.rs.progress || 0))
                                        height: parent.height
                                        radius: 3
                                        color: root.rState === "completed" ? theme.success : theme.accent
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Text {
                                        text: (root.rs.transferredText || "0 B") + " / " + (root.rs.totalText || "0 B")
                                        font.family: "monospace"
                                        font.pixelSize: 10
                                        color: theme.textSecondary
                                    }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        visible: (root.rs.speedText || "").length > 0
                                        text: root.rs.speedText || ""
                                        font.family: "monospace"
                                        font.pixelSize: 10
                                        color: theme.accent
                                    }
                                }
                            }

                            RowLayout {
                                visible: root.rState !== "peer_authenticated_pending"
                                Layout.fillWidth: true
                                spacing: 10

                                Button {
                                    visible: root.rState === "transferring"
                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    text: root.rPaused ? "Resume" : "Pause"
                                    onClicked: root.rPaused ? App.resumeTransfer(root.rs.sessionId) : App.pauseTransfer(root.rs.sessionId)
                                    background: Rectangle { radius: theme.radiusSm; color: root.rPaused ? theme.accentSoft : theme.surface; border.width: 1; border.color: root.rPaused ? theme.accentBorder : theme.border }
                                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: root.rPaused ? Font.DemiBold : Font.Medium; color: root.rPaused ? theme.accent : theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: root.rActive
                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    text: "Cancel"
                                    onClicked: App.cancelRemoteSession()
                                    background: Rectangle { radius: theme.radiusSm; color: theme.surface; border.width: 1; border.color: theme.border }
                                    contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                                Button {
                                    visible: !root.rActive
                                    Layout.fillWidth: true
                                    implicitHeight: 34
                                    text: "Receive another"
                                    onClicked: {
                                        codeInputField.text = ""
                                        App.resetRemoteState()
                                    }
                                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
