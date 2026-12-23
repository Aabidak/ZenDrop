import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Window {
    id: cardWin
    visible: false
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool
    width: interactiveCard ? 392 : 352
    height: cardBox.implicitHeight + 12

    property int waveMode: 0
    property string sessionId: ""
    property string headline: "Nearby Device"
    property string detailText: ""
    property string sasCode: ""
    property bool peerVerified: false
    property bool interactiveCard: false
    property bool reducedMotion: false
    property real totalDurationSec: 2.05
    property real revealDelayMs: 1640
    property real freezeAtSec: -1.0
    property color accentPrimary: "#2ed8a3"
    property color accentSecondary: "#6ee7b7"
    property color cardSurface: "#151d23"
    property color cardText: "#eef4f6"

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
        duration: 360
        easing.type: Easing.OutCubic
        onFinished: {
            if (!cardWin.interactiveCard && !cardWin.dismissing)
                passiveHoldTimer.restart()
        }
    }

    Timer {
        id: passiveHoldTimer
        interval: cardWin.waveMode === 1 ? 1050 : 900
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
        duration: cardWin.reducedMotion ? 1 : 240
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

        // Minimal reduced-motion accent bar on right edge of card
        Rectangle {
            id: cardBox
            visible: cardWin.revealProgress > 0.005
            width: parent.width - 8
            implicitHeight: cardCol.implicitHeight + 36
            height: implicitHeight
            x: 4 + (1.0 - cardWin.revealProgress) * 22
            y: 4
            opacity: cardWin.revealProgress
            scale: 0.97 + 0.03 * cardWin.revealProgress
            transformOrigin: Item.TopRight
            radius: 18
            color: cardWin.cardSurface
            border.width: 1.5
            border.color: Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.62)

            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 1
                height: 2
                radius: 1
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: "transparent" }
                    GradientStop { position: 0.35; color: Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.85) }
                    GradientStop { position: 0.72; color: Qt.rgba(cardWin.accentSecondary.r, cardWin.accentSecondary.g, cardWin.accentSecondary.b, 0.70) }
                    GradientStop { position: 1.0; color: "transparent" }
                }
            }

            ColumnLayout {
                id: cardCol
                anchors.fill: parent
                anchors.margins: 18
                spacing: 12

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Rectangle {
                        width: 40
                        height: 40
                        radius: 12
                        color: Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.18)
                        border.width: 1
                        border.color: Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.45)

                        Image {
                            anchors.centerIn: parent
                            width: 22
                            height: 22
                            source: "qrc:/icons/zendrop.svg"
                            sourceSize: Qt.size(44, 44)
                            smooth: true
                        }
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
                                visible: cardWin.interactiveCard
                                radius: 99
                                color: cardWin.peerVerified
                                       ? Qt.rgba(cardWin.accentPrimary.r, cardWin.accentPrimary.g, cardWin.accentPrimary.b, 0.22)
                                       : Qt.rgba(0.96, 0.62, 0.04, 0.20)
                                implicitWidth: statusLbl.implicitWidth + 14
                                implicitHeight: 20

                                Text {
                                    id: statusLbl
                                    anchors.centerIn: parent
                                    text: cardWin.peerVerified ? "Verified" : "Unverified"
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    color: cardWin.peerVerified ? cardWin.accentPrimary : "#fbbf24"
                                }
                            }
                        }

                        Text {
                            text: cardWin.detailText
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.76)
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }
                }

                Rectangle {
                    visible: cardWin.interactiveCard && cardWin.sasCode.length > 0
                    Layout.fillWidth: true
                    implicitHeight: 38
                    radius: 10
                    color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.06)
                    border.width: 1
                    border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.12)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12

                        Text {
                            text: "Security code"
                            font.pixelSize: 11
                            color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.68)
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: cardWin.sasCode
                            font.family: "monospace"
                            font.pixelSize: 14
                            font.weight: Font.Bold
                            font.letterSpacing: 1.5
                            color: cardWin.accentPrimary
                        }
                    }
                }

                CheckBox {
                    visible: cardWin.interactiveCard && !cardWin.peerVerified
                    checked: cardWin.trustChecked
                    onToggled: cardWin.trustChecked = checked
                    text: "Trust this device for future connections"
                    padding: 0
                    contentItem: Text {
                        text: parent.text
                        leftPadding: parent.indicator.width + 8
                        font.pixelSize: 11
                        color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.80)
                        verticalAlignment: Text.AlignVCenter
                    }
                    indicator: Rectangle {
                        implicitWidth: 16
                        implicitHeight: 16
                        radius: 4
                        y: (parent.height - height) / 2
                        color: parent.checked ? cardWin.accentPrimary : "transparent"
                        border.width: 1.5
                        border.color: parent.checked ? cardWin.accentPrimary : Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.4)
                        Text {
                            anchors.centerIn: parent
                            visible: parent.parent.checked
                            text: "✓"
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            color: "#091216"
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
                            radius: 10
                            color: parent.hovered
                                   ? Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.14)
                                   : Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.08)
                            border.width: 1
                            border.color: Qt.rgba(cardWin.cardText.r, cardWin.cardText.g, cardWin.cardText.b, 0.18)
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
                            radius: 10
                            color: parent.hovered ? Qt.lighter(cardWin.accentPrimary, 1.08) : cardWin.accentPrimary
                        }
                        contentItem: Text {
                            text: parent.text
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: "#081216"
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }
    }
}
