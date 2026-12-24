import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var theme

    property string searchQuery: ""
    property string activeFilter: "all" // all | send | receive | nearby | remote | completed | failed

    readonly property var filteredHistory: {
        const raw = App.history || []
        const q = (root.searchQuery || "").trim().toLowerCase()
        const f = root.activeFilter
        const out = []
        for (let i = 0; i < raw.length; ++i) {
            const h = raw[i]
            if (f === "send" && h.direction !== "send") continue
            if (f === "receive" && h.direction !== "receive") continue
            if (f === "nearby" && h.transport !== "nearby") continue
            if (f === "remote" && h.transport !== "remote") continue
            if (f === "completed" && h.status !== "completed") continue
            if (f === "failed" && h.status !== "failed" && h.status !== "cancelled" && h.status !== "rejected") continue
            if (q.length > 0) {
                const hay = ((h.fileSummary || "") + " " + (h.peerName || "") + " " +
                             (h.transport || "") + " " + (h.routeMode || "") + " " + (h.status || "")).toLowerCase()
                if (hay.indexOf(q) < 0) continue
            }
            out.push(h)
        }
        return out
    }

    readonly property bool hasTerminalActiveRows: {
        const t = App.transfers || []
        for (let i = 0; i < t.length; ++i) {
            const st = t[i].status
            if (st === "completed" || st === "cancelled" || st === "failed" || st === "rejected")
                return true
        }
        return false
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 16

        // Header
        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    text: "Transfers"
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: "Live queue, pause/resume controls, and SHA-256 verified Nearby & Remote transfer history."
                    font.pixelSize: 12
                    color: theme.textSecondary
                }
            }
            Button {
                text: "Open Receive Folder"
                leftPadding: 12
                rightPadding: 12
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
                leftPadding: 12
                rightPadding: 12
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

        // Active / Paused / Queued transfers section
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Math.min(272, Math.max(92, activeCol.implicitHeight + 28))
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
                    spacing: 10
                    Text {
                        text: "Active & Queued Transfers (" + App.transfers.length + ")"
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        color: theme.textPrimary
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: "Max concurrent: " + (App.settings.maxConcurrentTransfers || 2) + " · 64 KiB streaming · SHA-256"
                        font.pixelSize: 11
                        color: theme.textSecondary
                    }
                    Button {
                        visible: root.hasTerminalActiveRows
                        text: "Clear Finished"
                        implicitHeight: 24
                        onClicked: App.clearFinishedTransfers()
                        background: Rectangle { radius: 6; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                        contentItem: Text { text: parent.text; font.pixelSize: 10; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                    }
                }

                Text {
                    visible: App.transfers.length === 0
                    text: "No active or queued transfers right now."
                    font.pixelSize: 12
                    color: theme.textSecondary
                }

                ListView {
                    visible: App.transfers.length > 0
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    implicitHeight: Math.min(212, contentHeight)
                    spacing: 8
                    clip: true
                    model: App.transfers

                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: (modelData.fileCount || 1) > 1 ? 98 : 78
                        radius: theme.radiusSm
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: modelData.status === "paused" ? theme.warning : theme.borderSubtle

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 5

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Rectangle {
                                    radius: 6
                                    color: theme.accentSoft
                                    implicitWidth: dirLbl.implicitWidth + 10
                                    implicitHeight: 20
                                    Text {
                                        id: dirLbl
                                        anchors.centerIn: parent
                                        text: (modelData.direction === "receive" ? "↙ " : "↗ ") +
                                              (modelData.transport === "remote" ? "Remote" : "Nearby")
                                        font.pixelSize: 10
                                        font.weight: Font.DemiBold
                                        color: theme.accent
                                    }
                                }

                                Rectangle {
                                    radius: 6
                                    color: modelData.status === "paused"
                                           ? Qt.rgba(theme.warning.r, theme.warning.g, theme.warning.b, 0.16)
                                           : (modelData.status === "failed" ? theme.dangerSoft : theme.surface)
                                    border.width: 1
                                    border.color: theme.border
                                    implicitWidth: stLbl.implicitWidth + 10
                                    implicitHeight: 20
                                    Text {
                                        id: stLbl
                                        anchors.centerIn: parent
                                        text: (modelData.status || "active").toUpperCase()
                                        font.pixelSize: 9
                                        font.weight: Font.Bold
                                        color: modelData.status === "paused"
                                               ? theme.warning
                                               : (modelData.status === "failed"
                                                  ? theme.danger
                                                  : (modelData.status === "completed" ? theme.success : theme.textSecondary))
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
                                    text: Math.round((modelData.progress || 0) * 100) + "% · " +
                                          modelData.transferredSizeText + " / " + modelData.totalSizeText + " · " +
                                          modelData.speedText + (modelData.etaText && modelData.etaText !== "—" ? (" · " + modelData.etaText) : "")
                                    font.family: "monospace"
                                    font.pixelSize: 11
                                    color: theme.textSecondary
                                }

                                Button {
                                    visible: Boolean(modelData.canPromote)
                                    text: "Start Now"
                                    implicitHeight: 24
                                    onClicked: App.promoteQueuedTransfer(modelData.transferId)
                                    background: Rectangle { radius: 6; color: theme.accentSoft; border.width: 1; border.color: theme.accentBorder }
                                    contentItem: Text { text: parent.text; font.pixelSize: 10; font.weight: Font.DemiBold; color: theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: Boolean(modelData.canPause)
                                    text: "Pause"
                                    implicitHeight: 24
                                    onClicked: App.pauseTransfer(modelData.transferId)
                                    background: Rectangle { radius: 6; color: theme.surface; border.width: 1; border.color: theme.border }
                                    contentItem: Text { text: parent.text; font.pixelSize: 10; font.weight: Font.Medium; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: Boolean(modelData.canResume)
                                    text: "Resume"
                                    implicitHeight: 24
                                    onClicked: App.resumeTransfer(modelData.transferId)
                                    background: Rectangle { radius: 6; color: theme.accentSoft; border.width: 1; border.color: theme.accentBorder }
                                    contentItem: Text { text: parent.text; font.pixelSize: 10; font.weight: Font.DemiBold; color: theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: Boolean(modelData.canRetry)
                                    text: modelData.retryLabel || "Retry"
                                    implicitHeight: 24
                                    onClicked: App.retryTransfer(modelData.transferId)
                                    background: Rectangle { radius: 6; color: theme.accentSoft; border.width: 1; border.color: theme.accentBorder }
                                    contentItem: Text { text: parent.text; font.pixelSize: 10; font.weight: Font.DemiBold; color: theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: Boolean(modelData.canCancel)
                                    text: "Cancel"
                                    implicitHeight: 24
                                    onClicked: App.cancelTransfer(modelData.transferId)
                                    background: Rectangle { radius: 6; color: theme.dangerSoft }
                                    contentItem: Text { text: parent.text; font.pixelSize: 10; font.weight: Font.Medium; color: theme.danger; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }
                            }

                            // Overall transfer progress bar
                            Rectangle {
                                Layout.fillWidth: true
                                height: 6
                                radius: 3
                                color: theme.bg
                                Rectangle {
                                    height: parent.height
                                    width: parent.width * Math.max(0.0, Math.min(1.0, modelData.progress || 0.0))
                                    radius: 3
                                    color: modelData.status === "failed"
                                           ? theme.danger
                                           : (modelData.status === "paused"
                                              ? theme.warning
                                              : (modelData.status === "completed" ? theme.success : theme.accent))
                                    Behavior on width {
                                        enabled: !theme.reducedMotion
                                        NumberAnimation { duration: 110; easing.type: Easing.OutQuad }
                                    }
                                }
                            }

                            // Individual current-file progress row when transferring multiple files
                            RowLayout {
                                visible: (modelData.fileCount || 1) > 1
                                Layout.fillWidth: true
                                spacing: 8

                                Text {
                                    text: "File " + (modelData.currentFileIndexText || "1") + ": " + (modelData.currentFileName || "")
                                    font.family: "monospace"
                                    font.pixelSize: 10
                                    color: theme.textSecondary
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                }

                                Text {
                                    text: modelData.currentFileSizeText || ""
                                    font.family: "monospace"
                                    font.pixelSize: 10
                                    color: theme.textMuted
                                }

                                Rectangle {
                                    implicitWidth: 96
                                    height: 4
                                    radius: 2
                                    color: theme.bg
                                    Rectangle {
                                        height: parent.height
                                        width: parent.width * Math.max(0.0, Math.min(1.0, modelData.currentFileProgress || 0.0))
                                        radius: 2
                                        color: theme.accentSecondary
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Searchable & Filterable Transfer History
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

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Text {
                        text: "History (" + root.filteredHistory.length +
                              (root.filteredHistory.length !== App.history.length ? (" / " + App.history.length) : "") + ")"
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        color: theme.textPrimary
                    }

                    Item { Layout.fillWidth: true }

                    TextField {
                        id: historySearchField
                        Layout.preferredWidth: 230
                        implicitHeight: 28
                        placeholderText: "Search file, peer, or transport..."
                        placeholderTextColor: theme.textMuted
                        color: theme.textPrimary
                        font.pixelSize: 12
                        leftPadding: 10
                        rightPadding: 10
                        text: root.searchQuery
                        onTextEdited: root.searchQuery = text
                        background: Rectangle {
                            radius: theme.radiusSm
                            color: theme.surfaceElevated
                            border.width: 1
                            border.color: historySearchField.activeFocus ? theme.accent : theme.border
                        }
                    }
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: 6

                    Repeater {
                        model: [
                            { id: "all", label: "All" },
                            { id: "send", label: "Sent" },
                            { id: "receive", label: "Received" },
                            { id: "nearby", label: "Nearby" },
                            { id: "remote", label: "Remote" },
                            { id: "completed", label: "Completed" },
                            { id: "failed", label: "Failed" }
                        ]
                        delegate: Button {
                            required property var modelData
                            readonly property bool active: root.activeFilter === modelData.id
                            text: modelData.label
                            leftPadding: 11
                            rightPadding: 11
                            implicitHeight: 25
                            onClicked: root.activeFilter = modelData.id
                            background: Rectangle {
                                radius: 99
                                color: active ? theme.accentSoft : theme.surfaceElevated
                                border.width: 1
                                border.color: active ? theme.accent : theme.border
                            }
                            contentItem: Text {
                                text: parent.text
                                font.pixelSize: 11
                                font.weight: active ? Font.DemiBold : Font.Normal
                                color: active ? theme.accent : theme.textSecondary
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    Text {
                        visible: root.filteredHistory.length === 0
                        anchors.centerIn: parent
                        text: App.history.length === 0
                              ? "Completed, declined, cancelled, and failed transfers appear here."
                              : "No transfer history entries match the current search or filter."
                        font.pixelSize: 12
                        color: theme.textSecondary
                    }

                    ListView {
                        visible: root.filteredHistory.length > 0
                        anchors.fill: parent
                        spacing: 6
                        clip: true
                        model: root.filteredHistory

                        delegate: Rectangle {
                            required property var modelData
                            width: ListView.view.width
                            height: 62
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
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Text {
                                            text: modelData.fileSummary
                                            font.pixelSize: 13
                                            font.weight: Font.Medium
                                            color: theme.textPrimary
                                            elide: Text.ElideMiddle
                                            Layout.fillWidth: true
                                        }
                                        Rectangle {
                                            radius: 6
                                            color: theme.surface
                                            border.width: 1
                                            border.color: theme.border
                                            implicitWidth: trBadge.implicitWidth + 10
                                            implicitHeight: 18
                                            Text {
                                                id: trBadge
                                                anchors.centerIn: parent
                                                text: (modelData.transport === "remote" ? "Remote · " : "Nearby · ") +
                                                      (modelData.routeMode || "Direct TLS 1.3")
                                                font.pixelSize: 10
                                                color: theme.textSecondary
                                            }
                                        }
                                        Rectangle {
                                            visible: Boolean(modelData.verified)
                                            radius: 6
                                            color: Qt.rgba(theme.success.r, theme.success.g, theme.success.b, 0.14)
                                            implicitWidth: verBadge.implicitWidth + 10
                                            implicitHeight: 18
                                            Text {
                                                id: verBadge
                                                anchors.centerIn: parent
                                                text: "✓ SHA-256"
                                                font.pixelSize: 10
                                                font.weight: Font.DemiBold
                                                color: theme.success
                                            }
                                        }
                                    }
                                    Text {
                                        text: modelData.peerName + " · " + modelData.totalSizeText + " · " + modelData.status +
                                              (modelData.sha256Short ? (" · " + modelData.sha256Short) : "") +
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
                                    visible: Boolean(modelData.canCopyText)
                                    text: "Copy Text"
                                    implicitHeight: 28
                                    onClicked: App.copyTextFileContent(modelData.destPath)
                                    background: Rectangle { radius: 6; color: parent.hovered ? theme.accentSoft : theme.surface; border.width: 1; border.color: theme.accentBorder }
                                    contentItem: Text { text: parent.text; font.pixelSize: 11; font.weight: Font.Medium; color: theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: Boolean(modelData.canRetry)
                                    text: modelData.retryLabel || "Retry"
                                    implicitHeight: 28
                                    onClicked: App.retryTransfer(modelData.transferId)
                                    background: Rectangle { radius: 6; color: parent.hovered ? theme.accentSoft : theme.surface; border.width: 1; border.color: theme.accentBorder }
                                    contentItem: Text { text: parent.text; font.pixelSize: 11; font.weight: Font.Medium; color: theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: modelData.status === "completed" && Boolean(modelData.destIsFile)
                                    text: "Open File"
                                    implicitHeight: 28
                                    onClicked: App.openLocalPath(modelData.destPath)
                                    background: Rectangle { radius: 6; color: parent.hovered ? theme.accentSoft : theme.surface; border.width: 1; border.color: theme.border }
                                    contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                                }

                                Button {
                                    visible: modelData.status === "completed" && Boolean(modelData.destExists)
                                    text: "Open Folder"
                                    implicitHeight: 28
                                    onClicked: App.openContainingFolder(modelData.destPath)
                                    background: Rectangle { radius: 6; color: parent.hovered ? theme.accentSoft : theme.surface; border.width: 1; border.color: theme.border }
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
