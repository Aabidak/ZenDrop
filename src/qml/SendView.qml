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
    property bool showRequestFilesPopup: false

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
        spacing: 16

        // Session header bar
        SessionView {
            Layout.fillWidth: true
            theme: root.theme
            onChooseDeviceRequested: root.chooseDeviceRequested()
            onAskPeerForFilesRequested: root.showRequestFilesPopup = true
        }

        // File selection & Drag-and-Drop area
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
                    spacing: 10

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: "Selected Files & Folders"
                            font.pixelSize: 15
                            font.weight: Font.DemiBold
                            color: theme.textPrimary
                        }
                        Text {
                            text: App.selectedFiles.length > 0
                                  ? (App.selectedFiles.length + " item(s) · Total " + App.formatBytes(App.selectedTotalBytes))
                                  : "Drag and drop files or folders here, or use the native pickers."
                            font.pixelSize: 12
                            color: theme.textSecondary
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
                            text: "Images, videos, archives, documents, source code, or entire directories. Streamed over TLS 1.3 with SHA-256 verification."
                            font.pixelSize: 12
                            color: theme.textSecondary
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignHCenter
                            Layout.maximumWidth: 440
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
                                    width: 32
                                    height: 32
                                    radius: 8
                                    color: theme.accentSoft
                                    Text {
                                        anchors.centerIn: parent
                                        text: modelData.isDir ? "DIR" : (modelData.ext ? modelData.ext.toUpperCase().slice(0, 4) : "FILE")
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
                                              ? ((modelData.subCount || 0) + " file(s) · " + modelData.sizeText)
                                              : modelData.sizeText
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
                text: root.sessionConnected
                      ? ("Ready to send to " + App.activeSession.peerName + " · Receiver must confirm transfer")
                      : "Connect to a nearby device or share remotely with a one-time code."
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
                enabled: root.sessionConnected && App.selectedFiles.length > 0
                implicitHeight: 40
                implicitWidth: 168
                text: "Send Encrypted (" + App.selectedFiles.length + ")"
                onClicked: App.sendSelectedFiles()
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
