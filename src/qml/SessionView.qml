import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    required property var theme
    signal chooseDeviceRequested()
    signal askPeerForFilesRequested()

    readonly property bool hasSession: Boolean(App.activeSession.sessionId)
    readonly property bool isConnected: App.activeSession.state === "connected"
    readonly property bool isPending: App.activeSession.state === "pending"

    implicitHeight: 74
    radius: theme.radiusMd
    color: isConnected ? theme.accentSoft : theme.surface
    border.width: 1
    border.color: isConnected ? theme.accentBorder : theme.border

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 12

        Rectangle {
            width: 42
            height: 42
            radius: 12
            color: root.isConnected ? theme.accent : theme.surfaceElevated
            border.width: root.isConnected ? 0 : 1
            border.color: theme.border

            Text {
                anchors.centerIn: parent
                text: root.hasSession ? theme.avatarGlyph(App.activeSession.peerAvatarId || "wave") : "○"
                font.pixelSize: 17
                font.weight: Font.Bold
                color: root.isConnected ? theme.onAccent : theme.textSecondary
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            RowLayout {
                spacing: 8
                Text {
                    text: root.isConnected
                          ? App.activeSession.peerName
                          : (root.isPending ? ("Connecting to " + App.activeSession.peerName + "…") : "No Active Peer Connection")
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                    elide: Text.ElideRight
                }
                Rectangle {
                    visible: root.isConnected
                    radius: 99
                    color: theme.surface
                    border.width: 1
                    border.color: theme.accentBorder
                    implicitWidth: sasLbl.implicitWidth + 14
                    implicitHeight: 20
                    Text {
                        id: sasLbl
                        anchors.centerIn: parent
                        text: "TLS 1.3 · " + (App.activeSession.sasCode || "")
                        font.family: "monospace"
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        color: theme.accent
                    }
                }
            }

            Text {
                text: root.isConnected
                      ? ((App.activeSession.trusted ? "Trusted pinned peer" : "Session-verified peer") + " · Bidirectional encrypted channel")
                      : (root.isPending ? "Waiting for the receiving device to approve your connection request" : "Choose a nearby device or pair via Local IP / QR code")
                font.pixelSize: 11
                color: theme.textSecondary
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }

        Button {
            visible: !root.hasSession
            text: "Choose Device"
            implicitHeight: 34
            onClicked: root.chooseDeviceRequested()
            background: Rectangle { radius: theme.radiusSm; color: theme.accent }
            contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        }

        Button {
            visible: root.isPending
            text: "Cancel Request"
            implicitHeight: 34
            onClicked: App.cancelOutgoingConnection()
            background: Rectangle { radius: theme.radiusSm; color: theme.dangerSoft; border.width: 1; border.color: theme.danger }
            contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.danger; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        }

        Button {
            visible: root.isConnected
            text: "Request Files"
            implicitHeight: 34
            onClicked: root.askPeerForFilesRequested()
            background: Rectangle {
                radius: theme.radiusSm
                color: parent.hovered ? theme.surfaceElevated : theme.surface
                border.width: 1
                border.color: theme.border
            }
            contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        }

        Button {
            visible: root.isConnected
            text: "Disconnect"
            implicitHeight: 34
            onClicked: App.disconnectSession()
            background: Rectangle {
                radius: theme.radiusSm
                color: parent.hovered ? theme.dangerSoft : theme.surface
                border.width: 1
                border.color: theme.border
            }
            contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: theme.danger; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        }
    }
}
