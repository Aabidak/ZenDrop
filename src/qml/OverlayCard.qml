import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Window {
    id: cardWin
    visible: false
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool

    readonly property int settledTopMargin: 14
    width: (interactiveCard || senderPendingCard) ? 444 : 436
    height: settledTopMargin + cardBox.implicitHeight + 18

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
    property bool senderPendingCard: false
    property bool allowTrustPin: true
    property bool reducedMotion: false
    property real totalDurationSec: 2.05
    property real revealDelayMs: 1580
    property real freezeAtSec: -1.0
    property color accentPrimary: "#38bdf8"
    property color accentSecondary: "#7dd3fc"
    property color cardSurface: "#101823"
    property color cardText: "#eef5fa"

    readonly property bool isDarkCard: (cardSurface.r * 0.299 + cardSurface.g * 0.587 + cardSurface.b * 0.114) < 0.5

    // 0.0 = completely hidden above top screen edge (y = -panelHeight - 20)
    // 1.0 = gently settled at top-center (y = settledTopMargin)
    property real revealProgress: 0.0
    property bool trustChecked: false
    property bool dismissing: false

    signal accepted(string sessionId, bool trustPeer)
    signal declined(string sessionId)
    signal cancelled(string sessionId)
    signal finished()

    function smoother(e0, e1, x) {
        const u = Math.max(0.0, Math.min(1.0, (x - e0) / Math.max(0.0001, e1 - e0)))
        return u * u * u * (u * (u * 6.0 - 15.0) + 10.0)
    }

    function revealNow() {
        if (dismissing) return
        revealTimer.stop()
        if (reducedMotion) {
            revealProgress = 1.0
            if (!interactiveCard)
                passiveHoldTimer.restart()
        } else if (!revealAnim.running && revealProgress < 0.99) {
            revealAnim.start()
        }
    }

    function dismiss() {
        if (dismissing) return
        dismissing = true
        revealTimer.stop()
        revealAnim.stop()
        passiveHoldTimer.stop()
        retractAnim.start()
    }

    onVisibleChanged: {
        if (visible) {
            dismissing = false
            trustChecked = false
            if (freezeAtSec >= 0.0) {
                const dur = Math.max(0.6, totalDurationSec)
                revealProgress = smoother(dur * 0.76, dur * 0.99, freezeAtSec)
                return
            }
            if (reducedMotion) {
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

    // Smooth top-center descent from completely above y = 0 with restrained spring settle (~1.4 px soft cushion)
    NumberAnimation {
        id: revealAnim
        target: cardWin
        property: "revealProgress"
        from: cardWin.revealProgress
        to: 1.0
        duration: 480
        easing.type: Easing.OutBack
        easing.overshoot: 0.34
        onFinished: {
            if (!cardWin.interactiveCard && !cardWin.dismissing)
                passiveHoldTimer.restart()
        }
    }

    Timer {
        id: passiveHoldTimer
        interval: cardWin.waveMode === 1 ? 1200 : 1050
        repeat: false
        onTriggered: cardWin.dismiss()
    }

    Timer {
        id: ttlTimer
        interval: 60000
        running: cardWin.visible && cardWin.interactiveCard && !cardWin.senderPendingCard && !cardWin.dismissing && cardWin.freezeAtSec < 0.0
        onTriggered: cardWin.dismiss()
    }

    // Smooth continuous upward retraction back into the hidden top-center position above y = 0
    NumberAnimation {
        id: retractAnim
        target: cardWin
        property: "revealProgress"
        to: 0.0
        duration: cardWin.reducedMotion ? 1 : 340
        easing.type: Easing.InCubic
        onFinished: cardWin.finished()
    }

    Item {
        anchors.fill: parent
        clip: true
        focus: cardWin.interactiveCard

        Keys.onEscapePressed: {
            if (cardWin.interactiveCard && !cardWin.dismissing) {
                if (cardWin.senderPendingCard)
                    cardWin.cancelled(cardWin.sessionId)
                else
                    cardWin.declined(cardWin.sessionId)
                cardWin.dismiss()
            }
        }

        Keys.onReturnPressed: {
            if (cardWin.interactiveCard && !cardWin.senderPendingCard && !cardWin.dismissing) {
                cardWin.accepted(cardWin.sessionId, cardWin.trustChecked || cardWin.peerVerified)
                cardWin.dismiss()
            }
        }

        Rectangle {
            id: cardBox
            readonly property real hiddenTopY: -(implicitHeight + 20)
            visible: cardWin.revealProgress > 0.002
            width: parent.width - 12
            implicitHeight: cardCol.implicitHeight + 34
            height: implicitHeight
            x: 6
            y: hiddenTopY + (cardWin.settledTopMargin - hiddenTopY) * cardWin.revealProgress
            opacity: Math.min(1.0, cardWin.revealProgress * 4.5)
            radius: 16
            color: cardWin.cardSurface
            border.width: 1
            border.color: Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, cardWin.isDarkCard ? 0.36 : 0.28)

            // Subtle top-center dock indicator bar
            Rectangle {
                anchors.top: parent.top
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.topMargin: 6
                width: 34
                height: 3
                radius: 1.5
                color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.16)
            }

            ColumnLayout {
                id: cardCol
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 18
                anchors.topMargin: 18
                anchors.bottomMargin: 16
                spacing: 11

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Image {
                        Layout.preferredWidth: 38
                        Layout.preferredHeight: 38
                        width: 38
                        height: 38
                        source: cardWin.isDarkCard ? "qrc:/icons/zendrop-dark.svg" : "qrc:/icons/zendrop-light.svg"
                        sourceSize: Qt.size(76, 76)
                        cache: false
                        asynchronous: false
                        smooth: true
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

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
                                       ? Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.14)
                                       : Qt.rgba(0.96, 0.62, 0.04, 0.15)
                                border.width: 1
                                border.color: cardWin.peerVerified
                                              ? Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.34)
                                              : Qt.rgba(0.96, 0.62, 0.04, 0.36)
                                implicitWidth: statusLbl.implicitWidth + 12
                                implicitHeight: 20

                                Text {
                                    id: statusLbl
                                    anchors.centerIn: parent
                                    text: cardWin.authStatusText.length > 0
                                          ? cardWin.authStatusText
                                          : (cardWin.peerVerified ? "Trusted" : "Verify code")
                                    font.pixelSize: 10
                                    font.weight: Font.Medium
                                    color: cardWin.peerVerified ? cardWin.accentPrimary : "#f59e0b"
                                }
                            }
                        }

                        Text {
                            text: cardWin.senderPendingCard
                                  ? (cardWin.detailText + (cardWin.fileCount > 0
                                     ? (" · " + cardWin.fileCount + (cardWin.fileCount === 1 ? " file" : " files") + " (" + cardWin.totalSizeText + ")")
                                     : ""))
                                  : (cardWin.fileCount > 0
                                     ? (cardWin.fileCount + (cardWin.fileCount === 1 ? " file" : " files") + " · " + cardWin.totalSizeText +
                                        (cardWin.detailText.length > 0 ? (" · " + cardWin.detailText) : ""))
                                     : cardWin.detailText)
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.72)
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }
                }

                // Incoming / Staged File Preview
                Rectangle {
                    visible: cardWin.interactiveCard && cardWin.filePreviewNames && cardWin.filePreviewNames.length > 0
                    Layout.fillWidth: true
                    implicitHeight: Math.min(88, previewListCol.implicitHeight + 14)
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
                            text: "+" + (cardWin.fileCount - 4) + " additional files"
                            font.pixelSize: 10
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.60)
                        }
                    }
                }

                // Cryptographic Verification Code (TLS 1.3 SAS or SPAKE2 PAKE Verifier)
                Rectangle {
                    visible: cardWin.interactiveCard && cardWin.sasCode.length > 0
                    Layout.fillWidth: true
                    implicitHeight: 34
                    radius: 8
                    color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.045)
                    border.width: 1
                    border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.10)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12

                        Text {
                            text: "Verification code"
                            font.pixelSize: 11
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.66)
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: cardWin.sasCode
                            font.family: "monospace"
                            font.pixelSize: 12
                            font.weight: Font.Bold
                            font.letterSpacing: 1.2
                            color: cardWin.accentPrimary
                        }
                    }
                }

                CheckBox {
                    visible: cardWin.interactiveCard && !cardWin.senderPendingCard && cardWin.allowTrustPin && !cardWin.peerVerified
                    checked: cardWin.trustChecked
                    onToggled: cardWin.trustChecked = checked
                    text: "Remember this device"
                    padding: 0
                    contentItem: Text {
                        text: parent.text
                        leftPadding: parent.indicator.width + 9
                        font.pixelSize: 12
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

                // Receiver Accept / Decline controls
                RowLayout {
                    visible: cardWin.interactiveCard && !cardWin.senderPendingCard
                    Layout.fillWidth: true
                    spacing: 10

                    Button {
                        Layout.fillWidth: true
                        implicitHeight: 35
                        text: "Decline"
                        onClicked: {
                            cardWin.declined(cardWin.sessionId)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: 8
                            color: parent.hovered
                                   ? Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.12)
                                   : Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.06)
                            border.width: 1
                            border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.15)
                        }
                        contentItem: Text {
                            text: parent.text
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            color: cardWin.cardText
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Button {
                        Layout.fillWidth: true
                        implicitHeight: 35
                        text: "Accept"
                        onClicked: {
                            cardWin.accepted(cardWin.sessionId, cardWin.trustChecked || cardWin.peerVerified)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: 8
                            color: parent.hovered ? Qt.lighter(cardWin.accentPrimary, 1.07) : cardWin.accentPrimary
                        }
                        contentItem: Text {
                            text: parent.text
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            color: ((cardWin.accentPrimary.r * 0.299 + cardWin.accentPrimary.g * 0.587 + cardWin.accentPrimary.b * 0.114) > 0.56) ? "#08121a" : "#ffffff"
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }

                // Sender Pending Approval control
                RowLayout {
                    visible: cardWin.interactiveCard && cardWin.senderPendingCard
                    Layout.fillWidth: true
                    spacing: 10

                    Button {
                        Layout.fillWidth: true
                        implicitHeight: 34
                        text: "Cancel request"
                        onClicked: {
                            cardWin.cancelled(cardWin.sessionId)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: 8
                            color: parent.hovered
                                   ? Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.12)
                                   : Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.06)
                            border.width: 1
                            border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.15)
                        }
                        contentItem: Text {
                            text: parent.text
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            color: cardWin.cardText
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }
    }
}
