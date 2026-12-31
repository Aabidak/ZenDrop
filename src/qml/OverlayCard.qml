pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects

Window {
    id: cardWin
    visible: false
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool

    readonly property int shadowPadX: 22
    readonly property int shadowPadBottom: 30
    readonly property int settledTopMargin: 16
    readonly property int outerRadius: 26
    readonly property int innerRadius: 14
    readonly property int outerPad: 22
    readonly property string uiFont: "Inter"

    readonly property int shellWidth: (interactiveCard || senderPendingCard) ? 450 : 430
    width: shellWidth + shadowPadX * 2
    height: settledTopMargin + cardShell.height + shadowPadBottom

    property int waveMode: 0
    property string stateKind: "incoming_nearby"
    property bool cardOnly: false
    property bool nativeBlurActive: false
    property bool isDarkTheme: true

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
    property real revealDelayMs: 1640
    property real freezeAtSec: -1.0
    property color accentPrimary: "#38bdf8"
    property color accentSecondary: "#7dd3fc"
    property color cardSurface: "#121820"
    property color cardText: "#f8fafc"

    readonly property bool isDarkCard: isDarkTheme

    // State-aware refined accent resolution across all 8 notification states
    // Both "Connected to ..." (confirmed / waveMode === 1) and "Transfer complete" (completed / waveMode === 2)
    // use semantic emerald green so active connection status never renders red/pink on warm wallpapers.
    readonly property color stateAccent: {
        if (stateKind === "confirmed" || stateKind === "completed" || waveMode === 1 || waveMode === 2)
            return isDarkCard ? "#22c55e" : "#16a34a"
        if (stateKind === "failed" || waveMode === 5)
            return isDarkCard ? "#f87171" : "#dc2626"
        if (stateKind === "declined" || stateKind === "cancelled" || waveMode === 4 || waveMode === 6)
            return isDarkCard ? "#94a3b8" : "#64748b"
        return accentPrimary
    }

    readonly property real accentLuma: 0.2126 * stateAccent.r + 0.7152 * stateAccent.g + 0.0722 * stateAccent.b
    readonly property color buttonAccent: (!isDarkCard && accentLuma > 0.48) ? Qt.darker(stateAccent, 1.24) : stateAccent
    readonly property real buttonAccentLuma: 0.2126 * buttonAccent.r + 0.7152 * buttonAccent.g + 0.0722 * buttonAccent.b
    readonly property color onAccentColor: buttonAccentLuma > 0.53 ? "#08121a" : "#ffffff"
    readonly property color codeTextColor: (!isDarkCard && accentLuma > 0.36) ? Qt.darker(stateAccent, 1.72) : stateAccent

    // High-contrast crisp typography palette
    readonly property color textPrimary: isDarkCard ? "#f8fafc" : "#0b1320"
    readonly property color textSecondary: isDarkCard ? Qt.rgba(0.94, 0.96, 0.99, 0.84) : Qt.rgba(0.06, 0.09, 0.16, 0.78)
    readonly property color textMuted: isDarkCard ? Qt.rgba(0.94, 0.96, 0.99, 0.62) : Qt.rgba(0.06, 0.09, 0.16, 0.58)

    // Approved Preview A — Adaptive Frosted Glass material tokens
    // When nativeBlurActive is true (Hyprland dual-Kawase layer blur / KWin X11 blur),
    // use Thunar-matched 0.48-0.55 charcoal translucency (> ignore_alpha 0.34) so live
    // backdrop blur is unmistakably visible while preserving high foreground text contrast.
    // Where native backdrop blur is unavailable (e.g. xfwm4), use an honest translucent charcoal fallback.
    readonly property color glassTintTop: {
        if (!isDarkCard) {
            return nativeBlurActive
                   ? Qt.rgba(0.975 * 0.90 + cardSurface.r * 0.10,
                             0.982 * 0.90 + cardSurface.g * 0.10,
                             0.994 * 0.90 + cardSurface.b * 0.10,
                             0.80)
                   : Qt.rgba(0.972, 0.980, 0.992, 0.93)
        }
        if (nativeBlurActive) {
            return Qt.rgba(0.080 * 0.85 + cardSurface.r * 0.15,
                           0.092 * 0.85 + cardSurface.g * 0.15,
                           0.112 * 0.85 + cardSurface.b * 0.15,
                           0.56)
        }
        return Qt.rgba(0.084 * 0.86 + cardSurface.r * 0.14,
                       0.096 * 0.86 + cardSurface.g * 0.14,
                       0.118 * 0.86 + cardSurface.b * 0.14,
                       0.945)
    }

    readonly property color glassTintBottom: {
        if (!isDarkCard) {
            return nativeBlurActive
                   ? Qt.rgba(0.958 * 0.90 + cardSurface.r * 0.10,
                             0.968 * 0.90 + cardSurface.g * 0.10,
                             0.986 * 0.90 + cardSurface.b * 0.10,
                             0.85)
                   : Qt.rgba(0.958, 0.968, 0.986, 0.965)
        }
        if (nativeBlurActive) {
            return Qt.rgba(0.060 * 0.87 + cardSurface.r * 0.13,
                           0.070 * 0.87 + cardSurface.g * 0.13,
                           0.088 * 0.87 + cardSurface.b * 0.13,
                           0.62)
        }
        return Qt.rgba(0.066 * 0.88 + cardSurface.r * 0.12,
                       0.076 * 0.88 + cardSurface.g * 0.12,
                       0.096 * 0.88 + cardSurface.b * 0.12,
                       0.965)
    }

    readonly property color outerRimColor: isDarkCard
        ? Qt.rgba(1.0 * 0.84 + stateAccent.r * 0.16,
                  1.0 * 0.84 + stateAccent.g * 0.16,
                  1.0 * 0.84 + stateAccent.b * 0.16,
                  0.24)
        : Qt.rgba(0.08, 0.12, 0.18, 0.12)

    // 0.0 = completely hidden above top screen edge (y = -panelHeight - 28)
    // 1.0 = gently settled at top-center (y = settledTopMargin)
    property real revealProgress: 0.0
    property bool trustChecked: false
    property bool dismissing: false
    property bool revealSoundEmitted: false

    signal accepted(string sessionId, bool trustPeer)
    signal declined(string sessionId)
    signal cancelled(string sessionId)
    signal revealStarted()
    signal finished()

    function smoother(e0, e1, x) {
        const u = Math.max(0.0, Math.min(1.0, (x - e0) / Math.max(0.0001, e1 - e0)))
        return u * u * u * (u * (u * 6.0 - 15.0) + 10.0)
    }

    function classifyFileKind(fileName) {
        if (!fileName) return "doc"
        const clean = fileName.toString().trim()
        if (clean.endsWith("/")) return "folder"
        const dot = clean.lastIndexOf(".")
        if (dot < 0) return "doc"
        const ext = clean.slice(dot + 1).toLowerCase()
        if (ext === "pdf") return "pdf"
        if (ext === "svg" || ext === "png" || ext === "jpg" || ext === "jpeg" || ext === "webp" || ext === "gif")
            return "image"
        if (ext === "zip" || ext === "tar" || ext === "gz" || ext === "xz" || ext === "zst" || ext === "7z" || ext === "deb")
            return "archive"
        if (ext === "csv" || ext === "tsv" || ext === "xlsx" || ext === "ods")
            return "sheet"
        if (ext === "cpp" || ext === "h" || ext === "py" || ext === "rs" || ext === "js" || ext === "ts" || ext === "qml" || ext === "json")
            return "code"
        return "doc"
    }

    function fileIconSvg(fileName) {
        const kind = classifyFileKind(fileName)
        const baseHex = isDarkCard ? "%23dbe4f0" : "%23334155"
        const accColor = isDarkCard ? Qt.lighter(stateAccent, 1.10) : Qt.darker(stateAccent, 1.10)
        const accHex = "%23" + accColor.toString().slice(-6)
        if (kind === "folder") {
            return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='18' height='18' viewBox='0 0 24 24' fill='none' stroke='" + accHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'><path d='M22 19a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h5l2 3h9a2 2 0 0 1 2 2z'/></svg>"
        }
        if (kind === "pdf") {
            return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='18' height='18' viewBox='0 0 24 24' fill='none' stroke='" + accHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'><path d='M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z'/><polyline points='14 2 14 8 20 8'/><line x1='8' y1='13' x2='16' y2='13'/><line x1='8' y1='17' x2='13' y2='17'/></svg>"
        }
        if (kind === "image") {
            return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='18' height='18' viewBox='0 0 24 24' fill='none' stroke='" + accHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'><rect x='3' y='3' width='18' height='18' rx='3'/><circle cx='8.5' cy='8.5' r='1.5'/><polyline points='21 15 16 10 5 21'/></svg>"
        }
        if (kind === "archive") {
            return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='18' height='18' viewBox='0 0 24 24' fill='none' stroke='" + accHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'><path d='M21 8v13H3V8'/><path d='M1 3h22v5H1z'/><path d='M10 12h4'/></svg>"
        }
        if (kind === "sheet") {
            return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='18' height='18' viewBox='0 0 24 24' fill='none' stroke='" + baseHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'><rect x='3' y='3' width='18' height='18' rx='2.5'/><line x1='3' y1='9' x2='21' y2='9'/><line x1='3' y1='15' x2='21' y2='15'/><line x1='9' y1='3' x2='9' y2='21'/></svg>"
        }
        if (kind === "code") {
            return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='18' height='18' viewBox='0 0 24 24' fill='none' stroke='" + baseHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'><polyline points='16 18 22 12 16 6'/><polyline points='8 6 2 12 8 18'/></svg>"
        }
        return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='18' height='18' viewBox='0 0 24 24' fill='none' stroke='" + baseHex + "' stroke-width='1.85' stroke-linecap='round' stroke-linejoin='round'><path d='M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z'/><polyline points='14 2 14 8 20 8'/></svg>"
    }

    function formattedSubtitle() {
        if ((interactiveCard || senderPendingCard) && fileCount > 0) {
            const countLabel = fileCount + (fileCount === 1 ? " file" : " files")
            const szPart = totalSizeText.length > 0 ? (", " + totalSizeText) : ""
            const base = detailText.length > 0
                ? detailText
                : (senderPendingCard ? "Waiting for recipient approval" : "Incoming nearby transfer")
            return base + "  ·  " + countLabel + szPart
        }
        return detailText
    }

    function revealNow() {
        if (dismissing) return
        revealTimer.stop()
        if (reducedMotion) {
            revealProgress = 1.0
            if (!revealSoundEmitted) {
                revealSoundEmitted = true
                revealStarted()
            }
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
            revealSoundEmitted = false
            if (freezeAtSec >= 0.0) {
                if (cardOnly) {
                    revealProgress = smoother(0.0, 0.48, freezeAtSec)
                } else {
                    const dur = Math.max(0.6, totalDurationSec)
                    revealProgress = smoother(dur * 0.76, dur * 0.99, freezeAtSec)
                }
                return
            }
            if (reducedMotion) {
                revealProgress = 1.0
                if (!revealSoundEmitted) {
                    revealSoundEmitted = true
                    revealStarted()
                }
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

    // Smooth top-center descent from outside the top display edge with restrained spring cushion
    NumberAnimation {
        id: revealAnim
        target: cardWin
        property: "revealProgress"
        from: cardWin.revealProgress
        to: 1.0
        duration: 480
        easing.type: Easing.OutBack
        easing.overshoot: 0.32
        onStarted: {
            if (!cardWin.revealSoundEmitted && !cardWin.dismissing) {
                cardWin.revealSoundEmitted = true
                cardWin.revealStarted()
            }
        }
        onFinished: {
            if (!cardWin.interactiveCard && !cardWin.dismissing)
                passiveHoldTimer.restart()
        }
    }

    Timer {
        id: passiveHoldTimer
        // Keep top accept/connected, decline, completion, and status notifications visible for >= 4 seconds
        interval: 4200
        repeat: false
        onTriggered: cardWin.dismiss()
    }

    Timer {
        id: ttlTimer
        interval: 60000
        repeat: false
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

        Keys.onEnterPressed: {
            if (cardWin.interactiveCard && !cardWin.senderPendingCard && !cardWin.dismissing) {
                cardWin.accepted(cardWin.sessionId, cardWin.trustChecked || cardWin.peerVerified)
                cardWin.dismiss()
            }
        }

        // Soft natural exterior-only elevation shadow:
        // maskInverted cuts out the opaque shadow caster inside the 26px glass contour so
        // glassBody remains genuinely translucent over live Wayland/X11 compositor backdrop blur!
        Item {
            id: shadowSourceWrap
            anchors.fill: parent
            visible: false
            layer.enabled: true

            Rectangle {
                x: cardShell.x
                y: cardShell.y
                width: cardShell.width
                height: cardShell.height
                radius: cardWin.outerRadius
                color: "#000000"
            }
        }

        Item {
            id: shadowCutoutMask
            anchors.fill: parent
            visible: false
            layer.enabled: true

            Rectangle {
                x: cardShell.x
                y: cardShell.y
                width: cardShell.width
                height: cardShell.height
                radius: cardWin.outerRadius
                color: "#ffffff"
            }
        }

        MultiEffect {
            anchors.fill: parent
            autoPaddingEnabled: false
            visible: cardShell.visible
            opacity: cardShell.opacity
            source: shadowSourceWrap
            shadowEnabled: true
            shadowColor: cardWin.isDarkCard
                         ? Qt.rgba(0.0, 0.0, 0.0, 0.30)
                         : Qt.rgba(0.05, 0.09, 0.16, 0.20)
            shadowBlur: 0.85
            shadowVerticalOffset: 10
            shadowHorizontalOffset: 0
            maskEnabled: true
            maskSource: shadowCutoutMask
            maskInverted: true
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }

        Item {
            id: cardShell
            readonly property real hiddenTopY: -(height + 28)
            visible: cardWin.revealProgress > 0.002
            width: cardWin.shellWidth
            height: contentCol.implicitHeight + cardWin.outerPad * 2
            x: cardWin.shadowPadX
            y: hiddenTopY + (cardWin.settledTopMargin - hiddenTopY) * cardWin.revealProgress
            opacity: Math.min(1.0, cardWin.revealProgress * 4.5)

            // 26px Continuous-Curvature Adaptive Frosted-Glass Surface
            Rectangle {
                id: glassBody
                anchors.fill: parent
                radius: cardWin.outerRadius
                gradient: Gradient {
                    GradientStop { position: 0.0; color: cardWin.glassTintTop }
                    GradientStop { position: 1.0; color: cardWin.glassTintBottom }
                }
                border.width: 1
                border.color: cardWin.outerRimColor

                // Restrained full-surface optical frost sheen (no top grey strip or plastic shine)
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: cardWin.outerRadius - 1
                    gradient: Gradient {
                        GradientStop {
                            position: 0.0
                            color: cardWin.isDarkCard
                                   ? Qt.rgba(1.0, 1.0, 1.0, 0.042)
                                   : Qt.rgba(1.0, 1.0, 1.0, 0.44)
                        }
                        GradientStop { position: 0.50; color: Qt.rgba(1.0, 1.0, 1.0, 0.0) }
                        GradientStop {
                            position: 1.0
                            color: cardWin.isDarkCard
                                   ? Qt.rgba(0.0, 0.0, 0.0, 0.045)
                                   : Qt.rgba(0.0, 0.0, 0.0, 0.0)
                        }
                    }
                }

                // Delicate 1px inner specular rim highlight
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: cardWin.outerRadius - 1
                    color: "transparent"
                    border.width: 1
                    border.color: cardWin.isDarkCard
                                  ? Qt.rgba(1.0, 1.0, 1.0, 0.10)
                                  : Qt.rgba(1.0, 1.0, 1.0, 0.66)
                }
            }

            // Notification Layout: Preserved Logo + Weight-700 Title + Clean Hierarchy
            ColumnLayout {
                id: contentCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: cardWin.outerPad
                spacing: 16

                // 1. Header Row
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 14

                    Image {
                        Layout.preferredWidth: 42
                        Layout.preferredHeight: 42
                        source: cardWin.isDarkCard ? "qrc:/icons/zendrop-dark.svg" : "qrc:/icons/zendrop-light.svg"
                        sourceSize: Qt.size(84, 84)
                        cache: false
                        asynchronous: false
                        smooth: true
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10

                            Text {
                                text: cardWin.headline
                                font.family: cardWin.uiFont
                                font.pixelSize: 18
                                font.weight: Font.Bold
                                color: cardWin.textPrimary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            // Minimal 8px status dot on non-interactive status notifications (no pill badges!)
                            Rectangle {
                                visible: !cardWin.interactiveCard && !cardWin.senderPendingCard
                                Layout.preferredWidth: 8
                                Layout.preferredHeight: 8
                                implicitWidth: 8
                                implicitHeight: 8
                                radius: 4
                                color: cardWin.stateAccent
                            }
                        }

                        Text {
                            visible: text.length > 0
                            text: cardWin.formattedSubtitle()
                            font.family: cardWin.uiFont
                            font.pixelSize: 13
                            font.weight: Font.Medium
                            color: cardWin.textSecondary
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }
                }

                // 2. Compact, Refined File Preview Well (14px Inter Medium + vector file-type icons, zero monospace)
                Rectangle {
                    visible: (cardWin.interactiveCard || cardWin.senderPendingCard) &&
                             cardWin.filePreviewNames && cardWin.filePreviewNames.length > 0
                    Layout.fillWidth: true
                    implicitHeight: previewFilesCol.implicitHeight + 24
                    radius: cardWin.innerRadius
                    color: cardWin.isDarkCard
                           ? Qt.rgba(1.0, 1.0, 1.0, 0.058)
                           : Qt.rgba(0.06, 0.09, 0.16, 0.048)
                    border.width: 1
                    border.color: cardWin.isDarkCard
                                  ? Qt.rgba(1.0, 1.0, 1.0, 0.09)
                                  : Qt.rgba(0.06, 0.09, 0.16, 0.08)

                    ColumnLayout {
                        id: previewFilesCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 14
                        anchors.rightMargin: 14
                        spacing: 9

                        Repeater {
                            model: cardWin.filePreviewNames ? cardWin.filePreviewNames.slice(0, 3) : []
                            delegate: RowLayout {
                                id: fileRow
                                required property string modelData
                                Layout.fillWidth: true
                                spacing: 10

                                Image {
                                    Layout.preferredWidth: 18
                                    Layout.preferredHeight: 18
                                    source: cardWin.fileIconSvg(fileRow.modelData)
                                    sourceSize: Qt.size(36, 36)
                                    cache: false
                                    smooth: true
                                }

                                Text {
                                    text: fileRow.modelData
                                    font.family: cardWin.uiFont
                                    font.pixelSize: 14
                                    font.weight: Font.Medium
                                    color: cardWin.textPrimary
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                }
                            }
                        }

                        Text {
                            visible: cardWin.fileCount > 3
                            text: "+" + (cardWin.fileCount - 3) + (cardWin.fileCount - 3 === 1 ? " more file" : " more files")
                            font.family: cardWin.uiFont
                            font.pixelSize: 13
                            font.weight: Font.Medium
                            color: cardWin.textMuted
                            leftPadding: 28
                        }
                    }
                }

                // Subtle hairline divider before verification code
                Rectangle {
                    visible: (cardWin.interactiveCard || cardWin.senderPendingCard) && cardWin.sasCode.length > 0
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    implicitHeight: 1
                    color: cardWin.isDarkCard
                           ? Qt.rgba(1.0, 1.0, 1.0, 0.09)
                           : Qt.rgba(0.08, 0.12, 0.18, 0.08)
                }

                // 3. Inline Security Verification Code (Bold Tabular Figures in Inter)
                RowLayout {
                    visible: (cardWin.interactiveCard || cardWin.senderPendingCard) && cardWin.sasCode.length > 0
                    Layout.fillWidth: true
                    Layout.leftMargin: 2
                    Layout.rightMargin: 2

                    Text {
                        text: "Security verification code"
                        font.family: cardWin.uiFont
                        font.pixelSize: 13
                        font.weight: Font.Medium
                        color: cardWin.textSecondary
                    }

                    Item { Layout.fillWidth: true }

                    Text {
                        text: cardWin.sasCode
                        font.family: cardWin.uiFont
                        font.pixelSize: 15
                        font.weight: Font.Bold
                        font.letterSpacing: 1.5
                        font.features: ({ "tnum": 1 })
                        color: cardWin.codeTextColor
                    }
                }

                // Optional Nearby device trust pin toggle
                CheckBox {
                    id: trustBox
                    visible: cardWin.interactiveCard && !cardWin.senderPendingCard && cardWin.allowTrustPin && !cardWin.peerVerified
                    checked: cardWin.trustChecked
                    onToggled: cardWin.trustChecked = checked
                    text: "Remember this device"
                    padding: 0
                    focusPolicy: Qt.StrongFocus
                    contentItem: Text {
                        text: trustBox.text
                        leftPadding: trustBox.indicator.width + 10
                        font.family: cardWin.uiFont
                        font.pixelSize: 13
                        font.weight: Font.Medium
                        color: cardWin.textSecondary
                        verticalAlignment: Text.AlignVCenter
                    }
                    indicator: Rectangle {
                        implicitWidth: 18
                        implicitHeight: 18
                        radius: 5
                        y: (trustBox.height - height) / 2
                        color: trustBox.checked
                               ? cardWin.stateAccent
                               : (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.06) : Qt.rgba(0.06, 0.09, 0.16, 0.05))
                        border.width: trustBox.activeFocus ? 2 : 1
                        border.color: (trustBox.checked || trustBox.activeFocus)
                                      ? cardWin.stateAccent
                                      : (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.28) : Qt.rgba(0.08, 0.12, 0.18, 0.26))

                        Text {
                            anchors.centerIn: parent
                            visible: trustBox.checked
                            text: "✓"
                            font.family: cardWin.uiFont
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            color: cardWin.onAccentColor
                        }
                    }
                }

                // 4. Receiver Decline & Accept Action Buttons (42px height, 14px Semibold, zero excessive gradients)
                RowLayout {
                    visible: cardWin.interactiveCard && !cardWin.senderPendingCard
                    Layout.fillWidth: true
                    spacing: 12

                    Button {
                        id: declineBtn
                        Layout.fillWidth: true
                        implicitHeight: 42
                        text: "Decline"
                        focusPolicy: Qt.StrongFocus
                        KeyNavigation.tab: acceptBtn
                        onClicked: {
                            cardWin.declined(cardWin.sessionId)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: cardWin.innerRadius
                            color: declineBtn.down
                                   ? (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.17) : Qt.rgba(0.06, 0.09, 0.16, 0.14))
                                   : (declineBtn.hovered
                                      ? (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.13) : Qt.rgba(0.06, 0.09, 0.16, 0.10))
                                      : (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.085) : Qt.rgba(0.06, 0.09, 0.16, 0.06)))
                            border.width: declineBtn.activeFocus ? 2 : 1
                            border.color: declineBtn.activeFocus
                                          ? cardWin.stateAccent
                                          : (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.16) : Qt.rgba(0.08, 0.12, 0.18, 0.15))
                        }
                        contentItem: Text {
                            text: declineBtn.text
                            font.family: cardWin.uiFont
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            color: cardWin.textPrimary
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Button {
                        id: acceptBtn
                        Layout.fillWidth: true
                        implicitHeight: 42
                        text: "Accept"
                        focusPolicy: Qt.StrongFocus
                        KeyNavigation.tab: trustBox.visible ? trustBox : declineBtn
                        onClicked: {
                            cardWin.accepted(cardWin.sessionId, cardWin.trustChecked || cardWin.peerVerified)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: cardWin.innerRadius
                            color: acceptBtn.down
                                   ? Qt.darker(cardWin.buttonAccent, 1.09)
                                   : (acceptBtn.hovered ? Qt.lighter(cardWin.buttonAccent, 1.06) : cardWin.buttonAccent)
                            border.width: acceptBtn.activeFocus ? 2 : 1
                            border.color: acceptBtn.activeFocus
                                          ? cardWin.textPrimary
                                          : (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.22) : Qt.rgba(0.0, 0.0, 0.0, 0.10))
                        }
                        contentItem: Text {
                            text: acceptBtn.text
                            font.family: cardWin.uiFont
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            color: cardWin.onAccentColor
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }

                // 5. Sender Waiting Action Button (42px height, 14px Semibold)
                RowLayout {
                    visible: cardWin.interactiveCard && cardWin.senderPendingCard
                    Layout.fillWidth: true

                    Button {
                        id: cancelBtn
                        Layout.fillWidth: true
                        implicitHeight: 42
                        text: "Cancel transfer"
                        focusPolicy: Qt.StrongFocus
                        onClicked: {
                            cardWin.cancelled(cardWin.sessionId)
                            cardWin.dismiss()
                        }
                        background: Rectangle {
                            radius: cardWin.innerRadius
                            color: cancelBtn.down
                                   ? (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.17) : Qt.rgba(0.06, 0.09, 0.16, 0.14))
                                   : (cancelBtn.hovered
                                      ? (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.13) : Qt.rgba(0.06, 0.09, 0.16, 0.10))
                                      : (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.085) : Qt.rgba(0.06, 0.09, 0.16, 0.06)))
                            border.width: cancelBtn.activeFocus ? 2 : 1
                            border.color: cancelBtn.activeFocus
                                          ? cardWin.stateAccent
                                          : (cardWin.isDarkCard ? Qt.rgba(1.0, 1.0, 1.0, 0.16) : Qt.rgba(0.08, 0.12, 0.18, 0.15))
                        }
                        contentItem: Text {
                            text: cancelBtn.text
                            font.family: cardWin.uiFont
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            color: cardWin.textPrimary
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
            }
        }
    }
}
