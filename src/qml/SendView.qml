import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root
    required property var theme
    signal chooseDeviceRequested()
    signal shareRemotelyRequested()

    readonly property bool hasSession: Boolean(App.activeSession.sessionId)
    readonly property bool sessionConnected: App.activeSession.state === "connected"
    readonly property bool sessionPending: App.activeSession.state === "pending"
    readonly property int recipientCount: (App.selectedRecipients || []).length
    property bool showRequestFilesPopup: false
    property bool showTextSharePopup: false

    FileDialog {
        id: filePicker
        title: "Select Files to Share"
        fileMode: FileDialog.OpenFiles
        onAccepted: App.addLocalUrls(selectedFiles)
    }

    FolderDialog {
        id: folderPicker
        title: "Select Folder to Share"
        onAccepted: App.addLocalUrls([selectedFolder])
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 14

        // Session header bar
        SessionView {
            Layout.fillWidth: true
            theme: root.theme
            onChooseDeviceRequested: root.chooseDeviceRequested()
            onAskPeerForFilesRequested: root.showRequestFilesPopup = true
        }

        // Multi-recipient Nearby selector bar (shown whenever 1+ nearby peers are discovered)
        Rectangle {
            visible: App.peers.length > 0
            Layout.fillWidth: true
            implicitHeight: 46
            radius: theme.radiusMd
            color: theme.surface
            border.width: 1
            border.color: root.recipientCount > 0 ? theme.accentBorder : theme.border

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 12
                spacing: 10

                Text {
                    text: "Recipients:"
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                    color: theme.textSecondary
                }

                Flickable {
                    Layout.fillWidth: true
                    implicitHeight: 30
                    contentWidth: recipRow.implicitWidth
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    RowLayout {
                        id: recipRow
                        height: parent.height
                        spacing: 6

                        Repeater {
                            model: App.peers
                            delegate: Button {
                                required property var modelData
                                readonly property bool picked: (App.selectedRecipients || []).indexOf(modelData.deviceId) >= 0
                                enabled: Boolean(modelData.compatible)
                                implicitHeight: 28
                                onClicked: App.toggleRecipientSelection(modelData.deviceId)
                                background: Rectangle {
                                    radius: 99
                                    color: parent.picked ? theme.accentSoft : theme.surfaceElevated
                                    border.width: 1
                                    border.color: parent.picked ? theme.accent : theme.border
                                }
                                contentItem: RowLayout {
                                    spacing: 6
                                    Item { width: 4 }
                                    Text {
                                        text: parent.parent.picked ? "✓" : (modelData.connected ? "●" : "○")
                                        font.pixelSize: 10
                                        font.weight: Font.Bold
                                        color: parent.parent.picked ? theme.accent : (modelData.connected ? theme.success : theme.textMuted)
                                    }
                                    Text {
                                        text: modelData.displayName
                                        font.pixelSize: 11
                                        font.weight: parent.parent.picked ? Font.DemiBold : Font.Medium
                                        color: parent.parent.picked ? theme.accent : theme.textPrimary
                                    }
                                    Item { width: 4 }
                                }
                            }
                        }
                    }
                }

                Button {
                    visible: root.recipientCount > 0
                    text: "Clear (" + root.recipientCount + ")"
                    implicitHeight: 26
                    onClicked: App.clearRecipientSelection()
                    background: Rectangle { radius: 6; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }

        // File, Folder, Text & Explicit Clipboard selection + Drag-and-Drop area
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: theme.radiusLg
            color: dropZone.containsDrag ? theme.accentSoft : theme.surface
            border.width: dropZone.containsDrag ? 2 : 1
            border.color: dropZone.containsDrag ? theme.accent : theme.border

            DropArea {
                id: dropZone
                anchors.fill: parent
                onDropped: function(drop) {
                    if (drop.hasUrls) {
                        App.addLocalUrls(drop.urls)
                    }
                }
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 18
                spacing: 14

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: "Selected Payload"
                            font.pixelSize: 15
                            font.weight: Font.DemiBold
                            color: theme.textPrimary
                        }
                        Text {
                            text: App.selectedFiles.length > 0
                                  ? (App.selectedFiles.length + " item(s) · Total " + App.formatBytes(App.selectedTotalBytes))
                                  : "Drag and drop files or folders, or add files, text notes, or current clipboard."
                            font.pixelSize: 12
                            color: theme.textSecondary
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    Button {
                        text: "+ Files"
                        implicitHeight: 34
                        onClicked: filePicker.open()
                        background: Rectangle {
                            radius: theme.radiusSm
                            color: parent.hovered ? theme.accentSoft : theme.surfaceElevated
                            border.width: 1
                            border.color: theme.border
                        }
                        contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }

                    Button {
                        text: "+ Folder"
                        implicitHeight: 34
                        onClicked: folderPicker.open()
                        background: Rectangle {
                            radius: theme.radiusSm
                            color: parent.hovered ? theme.accentSoft : theme.surfaceElevated
                            border.width: 1
                            border.color: theme.border
                        }
                        contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }

                    Button {
                        text: "+ Text"
                        implicitHeight: 34
                        onClicked: root.showTextSharePopup = true
                        background: Rectangle {
                            radius: theme.radiusSm
                            color: parent.hovered ? theme.accentSoft : theme.surfaceElevated
                            border.width: 1
                            border.color: theme.border
                        }
                        contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }

                    Button {
                        text: "+ Clipboard"
                        implicitHeight: 34
                        onClicked: App.stageClipboardText()
                        background: Rectangle {
                            radius: theme.radiusSm
                            color: parent.hovered ? theme.accentSoft : theme.surfaceElevated
                            border.width: 1
                            border.color: theme.border
                        }
                        contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }

                    Button {
                        visible: App.selectedFiles.length > 0
                        text: "Clear"
                        implicitHeight: 34
                        onClicked: App.clearSelectedFiles()
                        background: Rectangle {
                            radius: theme.radiusSm
                            color: parent.hovered ? theme.dangerSoft : theme.surfaceElevated
                            border.width: 1
                            border.color: theme.border
                        }
                        contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

                // Empty drop prompt OR staged file list
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    ColumnLayout {
                        visible: App.selectedFiles.length === 0
                        anchors.centerIn: parent
                        spacing: 8

                        Rectangle {
                            Layout.alignment: Qt.AlignHCenter
                            width: 52
                            height: 52
                            radius: 14
                            color: theme.accentSoft
                            Text {
                                anchors.centerIn: parent
                                text: "⇧"
                                font.pixelSize: 22
                                font.weight: Font.Bold
                                color: theme.accent
                            }
                        }
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: "Drop any files or folders to share"
                            font.pixelSize: 14
                            font.weight: Font.Medium
                            color: theme.textPrimary
                        }
                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: "Files, nested directories, text notes, or explicit one-shot clipboard snapshots. Streamed over TLS 1.3 with SHA-256 verification."
                            font.pixelSize: 12
                            color: theme.textSecondary
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignHCenter
                            Layout.maximumWidth: 460
                        }
                    }

                    ListView {
                        visible: App.selectedFiles.length > 0
                        anchors.fill: parent
                        spacing: 6
                        clip: true
                        model: App.selectedFiles

                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            width: ListView.view.width
                            height: 50
                            radius: theme.radiusSm
                            color: theme.surfaceElevated
                            border.width: 1
                            border.color: theme.borderSubtle

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 10
                                spacing: 10

                                Rectangle {
                                    width: 34
                                    height: 32
                                    radius: 8
                                    color: theme.accentSoft
                                    Text {
                                        anchors.centerIn: parent
                                        text: modelData.isDir
                                              ? "DIR"
                                              : (modelData.ext === "clip"
                                                 ? "CLIP"
                                                 : (modelData.ext === "text"
                                                    ? "TEXT"
                                                    : (modelData.ext ? modelData.ext.toUpperCase().slice(0, 4) : "FILE")))
                                        font.pixelSize: 9
                                        font.weight: Font.Bold
                                        color: theme.accent
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: modelData.name
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: theme.textPrimary
                                        elide: Text.ElideMiddle
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: modelData.isDir
                                              ? ((modelData.subCount || 0) + " entry(s) · " + modelData.sizeText)
                                              : (Boolean(modelData.isTextNote)
                                                 ? ("UTF-8 snippet · " + modelData.sizeText + " · Never auto-executed")
                                                 : modelData.sizeText)
                                        font.pixelSize: 11
                                        color: theme.textSecondary
                                    }
                                }

                                Button {
                                    text: "×"
                                    implicitWidth: 28
                                    implicitHeight: 28
                                    onClicked: App.removeSelectedFile(index)
                                    background: Rectangle {
                                        radius: 6
                                        color: parent.hovered ? theme.dangerSoft : "transparent"
                                    }
                                    contentItem: Text {
                                        text: parent.text
                                        font.pixelSize: 16
                                        color: theme.textSecondary
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Primary Send Footer
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Text {
                Layout.fillWidth: true
                text: root.recipientCount > 1
                      ? ("Ready to send to " + root.recipientCount + " selected nearby devices (bounded queue)")
                      : (root.recipientCount === 1
                         ? "Ready to connect and send to selected nearby recipient"
                         : (root.sessionConnected
                            ? ("Ready to send to " + App.activeSession.peerName + " · Receiver must confirm transfer")
                            : "Select one or more nearby devices or share remotely with a one-time code."))
                font.pixelSize: 12
                color: theme.textSecondary
                elide: Text.ElideRight
            }

            Button {
                enabled: App.selectedFiles.length > 0
                implicitHeight: 40
                implicitWidth: 148
                text: "Share remotely"
                onClicked: root.shareRemotelyRequested()
                background: Rectangle {
                    radius: theme.radiusMd
                    color: parent.enabled ? (parent.hovered ? theme.accentSoft : theme.surface) : theme.surfaceElevated
                    border.width: 1
                    border.color: parent.enabled ? theme.accentBorder : theme.border
                }
                contentItem: Text {
                    text: parent.text
                    font.pixelSize: 12
                    font.weight: Font.Medium
                    color: parent.enabled ? theme.accent : theme.textMuted
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }

            Button {
                enabled: (root.sessionConnected || root.recipientCount > 0) && App.selectedFiles.length > 0
                implicitHeight: 40
                implicitWidth: 184
                text: root.recipientCount > 1
                      ? ("Send to " + root.recipientCount + " Devices")
                      : ("Send Encrypted (" + App.selectedFiles.length + ")")
                onClicked: root.recipientCount > 0 ? App.sendToSelectedRecipients() : App.sendSelectedFiles()
                background: Rectangle {
                    radius: theme.radiusMd
                    color: parent.enabled ? (parent.hovered ? Qt.lighter(theme.accent, 1.07) : theme.accent) : theme.surfaceElevated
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
    }

    // Explicit Text Snippet Share Modal
    Popup {
        id: textSharePopup
        visible: root.showTextSharePopup
        onClosed: root.showTextSharePopup = false
        anchors.centerIn: parent
        width: 448
        modal: true
        padding: 20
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
                text: "Share Text Note"
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: "Sent as an end-to-end encrypted UTF-8 text note (.txt, max 1 MiB). Receiver approves explicitly and can copy or view safely."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            ScrollView {
                Layout.fillWidth: true
                implicitHeight: 132
                TextArea {
                    id: textNoteInput
                    placeholderText: "Type or paste text, URL, code snippet, or note..."
                    placeholderTextColor: theme.textMuted
                    color: theme.textPrimary
                    wrapMode: TextEdit.Wrap
                    font.pixelSize: 13
                    background: Rectangle {
                        radius: theme.radiusSm
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: textNoteInput.activeFocus ? theme.accent : theme.border
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: textNoteInput.text.length + " chars"
                    font.pixelSize: 11
                    color: theme.textMuted
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: "Cancel"
                    implicitHeight: 34
                    onClicked: root.showTextSharePopup = false
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Button {
                    text: "Stage Text"
                    enabled: textNoteInput.text.trim().length > 0
                    implicitHeight: 34
                    onClicked: {
                        if (App.stageTextNote(textNoteInput.text)) {
                            textNoteInput.text = ""
                            root.showTextSharePopup = false
                        }
                    }
                    background: Rectangle { radius: theme.radiusSm; color: parent.enabled ? theme.accent : theme.surfaceElevated }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: parent.enabled ? theme.onAccent : theme.textMuted; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }

    // Request files from peer modal (never exposes remote browsing)
    Popup {
        visible: root.showRequestFilesPopup
        onClosed: root.showRequestFilesPopup = false
        anchors.centerIn: parent
        width: 400
        modal: true
        padding: 20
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
                text: "Request Files from " + (App.activeSession.peerName || "Peer")
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: "Sends a polite prompt asking the connected user to choose local files to share. Remote filesystems are never browsed."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            TextField {
                id: reqNoteInput
                Layout.fillWidth: true
                implicitHeight: 36
                placeholderText: "Optional note (e.g. Please send the report PDF)"
                color: theme.textPrimary
                placeholderTextColor: theme.textMuted
                background: Rectangle {
                    radius: theme.radiusSm
                    color: theme.surfaceElevated
                    border.width: 1
                    border.color: parent.activeFocus ? theme.accent : theme.border
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: "Cancel"
                    implicitHeight: 34
                    onClicked: root.showRequestFilesPopup = false
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Button {
                    text: "Send Request"
                    implicitHeight: 34
                    onClicked: {
                        App.requestFilesFromPeer(reqNoteInput.text)
                        reqNoteInput.text = ""
                        root.showRequestFilesPopup = false
                    }
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }
}
