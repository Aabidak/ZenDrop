import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Window {
    id: cardWin
    visible: false
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool
    width: interactiveCard ? 404 : 356
    height: cardBox.implicitHeight + 12

    property int waveMode: 0
    property string sessionId: ""
    property string headline: "Nearby Device"
    property string detailText: ""
    property string shortFingerprint: ""
    property string authStatusText: ""
    property string sasCode: ""
    property bool peerVerified: false
    property int fileCount: 0
    property string totalSizeText: ""
    property var filePreviewNames: []
    property bool interactiveCard: false
    property bool reducedMotion: false
    property real totalDurationSec: 2.05
    property real revealDelayMs: 1640
    property real freezeAtSec: -1.0
    property color accentPrimary: "#38bdf8"
    property color accentSecondary: "#7dd3fc"
    property color cardSurface: "#101923"
    property color cardText: "#eef5fa"

    readonly property bool isDarkCard: (cardSurface.r * 0.299 + cardSurface.g * 0.587 + cardSurface.b * 0.114) < 0.5

    property real revealProgress: 0.0
    property bool trustChecked: false
    property bool dismissing: false

    signal accepted(string sessionId, bool trustPeer)
    signal declined(string sessionId)
    signal finished()

    function smoother(e0, e1, x) {
        const u = Math.max(0.0, Math.min(1.0, (x - e0) / Math.max(0.0001, e1 - e0)))
        return u * u * u * (u * (u * 6.0 - 15.0) + 10.0)
    }

    function dismiss() {
        if (dismissing) return
        dismissing = true
        revealTimer.stop()
        passiveHoldTimer.stop()
        dismissAnim.start()
    }

    onVisibleChanged: {
        if (visible) {
            dismissing = false
            trustChecked = false
            if (freezeAtSec >= 0.0) {
                const dur = Math.max(0.6, totalDurationSec)
                revealProgress = smoother(dur * 0.80, dur * 0.985, freezeAtSec)
                return
            }
            if (reducedMotion || revealDelayMs <= 1) {
                revealProgress = 1.0
                if (!interactiveCard)
                    passiveHoldTimer.restart()
            } else {
                revealProgress = 0.0
                revealTimer.interval = Math.max(1, Math.round(revealDelayMs))
                revealTimer.restart()
            }
        }
    }

    Timer {
        id: revealTimer
        repeat: false
        onTriggered: {
            if (!cardWin.dismissing)
                revealAnim.start()
        }
    }

    NumberAnimation {
        id: revealAnim
        target: cardWin
        property: "revealProgress"
        from: 0.0
        to: 1.0
        duration: 340
        easing.type: Easing.OutCubic
        onFinished: {
            if (!cardWin.interactiveCard && !cardWin.dismissing)
                passiveHoldTimer.restart()
        }
    }

    Timer {
        id: passiveHoldTimer
        interval: cardWin.waveMode === 1 ? 1150 : 1000
        repeat: false
        onTriggered: cardWin.dismiss()
    }

    Timer {
        id: ttlTimer
        interval: 45000
        running: cardWin.visible && cardWin.interactiveCard && !cardWin.dismissing && cardWin.freezeAtSec < 0.0
        onTriggered: cardWin.dismiss()
    }

    NumberAnimation {
        id: dismissAnim
        target: cardWin
        property: "revealProgress"
        to: 0.0
        duration: cardWin.reducedMotion ? 1 : 220
        easing.type: Easing.InOutCubic
        onFinished: cardWin.finished()
    }

    Item {
        anchors.fill: parent
        focus: cardWin.interactiveCard

        Keys.onEscapePressed: {
            if (cardWin.interactiveCard && !cardWin.dismissing) {
                cardWin.declined(cardWin.sessionId)
                cardWin.dismiss()
            }
        }

        Keys.onReturnPressed: {
            if (cardWin.interactiveCard && !cardWin.dismissing) {
                cardWin.accepted(cardWin.sessionId, cardWin.trustChecked || cardWin.peerVerified)
                cardWin.dismiss()
            }
        }

        Rectangle {
            id: cardBox
            visible: cardWin.revealProgress > 0.005
            width: parent.width - 8
            implicitHeight: cardCol.implicitHeight + 36
            height: implicitHeight
            x: 4 + (1.0 - cardWin.revealProgress) * 18
            y: 4
            opacity: cardWin.revealProgress
            scale: 0.975 + 0.025 * cardWin.revealProgress
            transformOrigin: Item.TopRight
            radius: 16
            color: cardWin.cardSurface
            border.width: 1
            border.color: Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, cardWin.isDarkCard ? 0.44 : 0.32)

            // Subtle 1px top liquid-glass rim highlight
            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                anchors.topMargin: 1
                height: 1
                color: Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.50)
            }

            ColumnLayout {
                id: cardCol
                anchors.fill: parent
                anchors.margins: 18
                spacing: 11

                // Header: ZenDrop Icon + Sender Identity + Authentication Status
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Image {
                        width: 40
                        height: 40
                        source: cardWin.isDarkCard ? "qrc:/icons/zendrop-dark.svg" : "qrc:/icons/zendrop-light.svg"
                        sourceSize: Qt.size(80, 80)
                        smooth: true
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Text {
                                text: cardWin.headline
                                color: cardWin.cardText
                                font.pixelSize: 15
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            Rectangle {
                                visible: cardWin.interactiveCard || cardWin.authStatusText.length > 0
                                radius: 6
                                color: cardWin.peerVerified
                                       ? Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.16)
                                       : Qt.rgba(0.96, 0.62, 0.04, 0.16)
                                border.width: 1
                                border.color: cardWin.peerVerified
                                              ? Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.36)
                                              : Qt.rgba(0.96, 0.62, 0.04, 0.38)
                                implicitWidth: statusLbl.implicitWidth + 12
                                implicitHeight: 20

                                Text {
                                    id: statusLbl
                                    anchors.centerIn: parent
                                    text: cardWin.authStatusText.length > 0
                                          ? cardWin.authStatusText
                                          : (cardWin.peerVerified ? "Trusted" : "Unverified")
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    color: cardWin.peerVerified ? cardWin.accentPrimary : "#f59e0b"
                                }
                            }
                        }

                        Text {
                            text: cardWin.fileCount > 0
                                  ? (cardWin.fileCount + (cardWin.fileCount === 1 ? " file" : " files") + " · " + cardWin.totalSizeText +
                                     (cardWin.shortFingerprint.length > 0 ? (" · " + cardWin.shortFingerprint.slice(0, 9)) : ""))
                                  : cardWin.detailText
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.74)
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }
                }

                // Accessible File-List Preview (when sender staged files; metadata only, zero file bytes sent)
                Rectangle {
                    visible: cardWin.interactiveCard && cardWin.filePreviewNames && cardWin.filePreviewNames.length > 0
                    Layout.fillWidth: true
                    implicitHeight: Math.min(92, previewListCol.implicitHeight + 14)
                    radius: 9
                    color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.045)
                    border.width: 1
                    border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.09)

                    ColumnLayout {
                        id: previewListCol
                        anchors.fill: parent
                        anchors.margins: 7
                        spacing: 2

                        Repeater {
                            model: cardWin.filePreviewNames ? cardWin.filePreviewNames.slice(0, 4) : []
                            delegate: Text {
                                required property string modelData
                                text: modelData
                                font.family: "monospace"
                                font.pixelSize: 11
                                color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.88)
                                elide: Text.ElideMiddle
                                Layout.fillWidth: true
                            }
                        }

                        Text {
                            visible: cardWin.fileCount > 4
                            text: "+" + (cardWin.fileCount - 4) + " more file(s)"
                            font.pixelSize: 10
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.60)
                        }
                    }
                }

                // TLS 1.3 RFC 8446 Exporter Security Confirmation Code
                Rectangle {
                    visible: cardWin.interactiveCard && cardWin.sasCode.length > 0
                    Layout.fillWidth: true
                    implicitHeight: 36
                    radius: 9
                    color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.05)
                    border.width: 1
                    border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.11)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12

                        Text {
                            text: "Confirmation code"
                            font.pixelSize: 11
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.68)
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: cardWin.sasCode
                            font.family: "monospace"
                            font.pixelSize: 13
                            font.weight: Font.Bold
                            font.letterSpacing: 1.4
                            color: cardWin.accentPrimary
                        }
                    }
                }

                CheckBox {
                    visible: cardWin.interactiveCard && !cardWin.peerVerified
                    checked: cardWin.trustChecked
                    onToggled: cardWin.trustChecked = checked
                    text: "Remember this device"
                    padding: 0
                    contentItem: Text {
                        text: parent.text
                        leftPadding: parent.indicator.width + 8
                        font.pixelSize: 11
                        color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.78)
                        verticalAlignment: Text.AlignVCenter
                    }
                    indicator: Rectangle {
                        implicitWidth: 15
                        implicitHeight: 15
                        radius: 4
                        y: (parent.height - height) / 2
                        color: parent.checked ? cardWin.accentPrimary : "transparent"
                        border.width: 1.5
                        border.color: parent.checked ? cardWin.accentPrimary : Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.36)
                        Text {
                            anchors.centerIn: parent
                            visible: parent.parent.checked
                            text: "✓"
                            font.pixelSize: 10
                            font.weight: Font.Bold
                            color: ((cardWin.accentPrimary.r * 0.299 + cardWin.accentPrimary.g * 0.587 + cardWin.accentPrimary.b * 0.114) > 0.56) ? "#08121a" : "#ffffff"
                        }
                    }
                }

                RowLayout {
                    visible: cardWin.interactiveCard
                    Layout.fillWidth: true
                    spacing: 10

                    Button {
                        Layout.fillWidth: true
                        implicitHeight: 36
                        text: "Decline"
                        onClicked: {
                            cardWin.declined(cardWin.sessionId)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: 9
                            color: parent.hovered
                                   ? Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.13)
                                   : Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.07)
                            border.width: 1
                            border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.16)
                        }
                        contentItem: Text {
                            text: parent.text
                            font.pixelSize: 13
                            font.weight: Font.Medium
                            color: cardWin.cardText
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Button {
                        Layout.fillWidth: true
                        implicitHeight: 36
                        text: "Accept"
                        onClicked: {
                            cardWin.accepted(cardWin.sessionId, cardWin.trustChecked || cardWin.peerVerified)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: 9
                            color: parent.hovered ? Qt.lighter(cardWin.accentPrimary, 1.07) : cardWin.accentPrimary
                        }
                        contentItem: Text {
                            text: parent.text
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: ((cardWin.accentPrimary.r * 0.299 + cardWin.accentPrimary.g * 0.587 + cardWin.accentPrimary.b * 0.114) > 0.56) ? "#08121a" : "#ffffff"
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }
    }
}
