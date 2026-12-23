import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var theme

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 18

        // Header
        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: "Transfers & History"
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    text: "Live encrypted streaming transfers and SHA-256 verified transfer log."
                    font.pixelSize: 12
                    color: theme.textSecondary
                }
            }
            Button {
                text: "Open Received Folder"
                implicitHeight: 34
                onClicked: App.openReceivedFolder()
                background: Rectangle {
                    radius: theme.radiusSm
                    color: parent.hovered ? theme.accentSoft : theme.surface
                    border.width: 1
                    border.color: theme.border
                }
                contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
            }
            Button {
                visible: App.history.length > 0
                text: "Clear History"
                implicitHeight: 34
                onClicked: App.clearHistory()
                background: Rectangle {
                    radius: theme.radiusSm
                    color: parent.hovered ? theme.dangerSoft : theme.surface
                    border.width: 1
                    border.color: theme.border
                }
                contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
            }
        }

        // Active / Live transfers section
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Math.min(240, Math.max(96, activeCol.implicitHeight + 28))
            radius: theme.radiusMd
            color: theme.surface
            border.width: 1
            border.color: theme.border

            ColumnLayout {
                id: activeCol
                anchors.fill: parent
                anchors.margins: 14
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        text: "Active Transfers (" + App.transfers.length + ")"
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        color: theme.textPrimary
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: "64 KiB streaming · Live SHA-256"
                        font.pixelSize: 11
                        color: theme.textSecondary
                    }
                }

                Text {
                    visible: App.transfers.length === 0
                    text: "No active transfers right now."
                    font.pixelSize: 12
                    color: theme.textSecondary
                }

                ListView {
                    visible: App.transfers.length > 0
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    implicitHeight: Math.min(180, contentHeight)
                    spacing: 8
                    clip: true
                    model: App.transfers

                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 68
                        radius: theme.radiusSm
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: theme.borderSubtle

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 6

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Rectangle {
                                    radius: 6
                                    color: theme.accentSoft
                                    implicitWidth: dirLbl.implicitWidth + 12
                                    implicitHeight: 20
                                    Text {
                                        id: dirLbl
                                        anchors.centerIn: parent
                                        text: modelData.direction === "receive" ? "↙ Receive" : "↗ Send"
                                        font.pixelSize: 10
                                        font.weight: Font.DemiBold
                                        color: theme.accent
                                    }
                                }

                                Text {
                                    text: modelData.fileSummary + " · " + modelData.peerName
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                    color: theme.textPrimary
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                }

                                Text {
                                    text: modelData.transferredSizeText + " / " + modelData.totalSizeText + " · " + modelData.speedText + " · " + modelData.etaText
                                    font.family: "monospace"
                                    font.pixelSize: 11
                                    color: theme.textSecondary
                                }

                                Button {
                                    visible: modelData.status === "active" || modelData.status === "offered" || modelData.status === "queued"
                                    text: "Cancel"
                                    implicitHeight: 24
                                    onClicked: App.cancelTransfer(modelData.transferId)
                                    background: Rectangle { radius: 6; color: theme.dangerSoft }
                                    contentItem: Text { text: parent.text; font.pixelSize: 10; font.weight: Font.Medium; color: theme.danger; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                            }

                            // Smooth genuine progress bar
                            Rectangle {
                                Layout.fillWidth: true
                                height: 6
                                radius: 3
                                color: theme.bg
                                Rectangle {
                                    height: parent.height
                                    width: parent.width * Math.max(0.0, Math.min(1.0, modelData.progress || 0.0))
                                    radius: 3
                                    color: modelData.status === "failed" ? theme.danger : theme.accent
                                    Behavior on width {
                                        enabled: !theme.reducedMotion
                                        NumberAnimation { duration: 120; easing.type: Easing.OutQuad }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Completed / Failed Transfer History
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: theme.radiusMd
            color: theme.surface
            border.width: 1
            border.color: theme.border

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 14
                spacing: 10

                Text {
                    text: "Transfer History (" + App.history.length + ")"
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    Text {
                        visible: App.history.length === 0
                        anchors.centerIn: parent
                        text: "Completed and cancelled transfers will appear here."
                        font.pixelSize: 12
                        color: theme.textSecondary
                    }

                    ListView {
                        visible: App.history.length > 0
                        anchors.fill: parent
                        spacing: 6
                        clip: true
                        model: App.history

                        delegate: Rectangle {
                            required property var modelData
                            width: ListView.view.width
                            height: 58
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
                                    color: modelData.status === "completed" ? theme.accentSoft : theme.dangerSoft
                                    Text {
                                        anchors.centerIn: parent
                                        text: modelData.direction === "receive" ? "↙" : "↗"
                                        font.pixelSize: 15
                                        font.weight: Font.Bold
                                        color: modelData.status === "completed" ? theme.accent : theme.danger
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: modelData.fileSummary
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: theme.textPrimary
                                        elide: Text.ElideMiddle
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: modelData.peerName + " · " + modelData.totalSizeText + " · " + modelData.status +
                                              (modelData.sha256Short ? (" · sha256:" + modelData.sha256Short) : "") +
                                              (modelData.errorMessage ? (" · " + modelData.errorMessage) : "")
                                        font.pixelSize: 11
                                        color: theme.textSecondary
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                }

                                Text {
                                    text: modelData.timeText
                                    font.pixelSize: 11
                                    color: theme.textMuted
                                }

                                Button {
                                    visible: modelData.status === "completed" && modelData.destPath.length > 0
                                    text: "Open"
                                    implicitHeight: 28
                                    onClicked: App.openLocalPath(modelData.destPath)
                                    background: Rectangle { radius: 6; color: theme.surface; border.width: 1; border.color: theme.border }
                                    contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    text: "×"
                                    implicitWidth: 26
                                    implicitHeight: 26
                                    onClicked: App.removeHistoryItem(modelData.transferId)
                                    background: Rectangle { radius: 6; color: parent.hovered ? theme.dangerSoft : "transparent" }
                                    contentItem: Text { text: parent.text; font.pixelSize: 15; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
