import QtQuick
import QtQuick.Effects

Window {
    id: waveWin
    visible: false
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput

    // Populated by OverlayController before show()
    property int waveMode: 0 // 0 = incoming request, 1 = confirmed session (both devices), 2 = verified completion
    property int screenIndex: 0
    property int snapshotEpoch: 0
    property bool hasSnapshot: false
    property bool reducedMotion: false
    property real intensity: 0.85
    property real totalDurationSec: 2.05
    property real freezeAtSec: -1.0

    property real elapsedSec: 0.0
    property bool waveActive: false
    property bool dismissing: false

    signal waveCompleted()

    function dismiss() {
        if (dismissing) return
        dismissing = true
        frameClock.running = false
        fadeOutAnim.start()
    }

    onVisibleChanged: {
        if (visible) {
            dismissing = false
            rootItem.opacity = 1.0
            if (freezeAtSec >= 0.0) {
                elapsedSec = Math.min(totalDurationSec, freezeAtSec)
                waveActive = (elapsedSec < totalDurationSec)
                return
            }
            if (reducedMotion) {
                elapsedSec = totalDurationSec
                waveActive = false
                waveCompleted()
            } else {
                elapsedSec = 0.0
                waveActive = true
                frameClock.reset()
                frameClock.running = true
            }
        } else {
            frameClock.running = false
            waveActive = false
        }
    }

    onSnapshotEpochChanged: {
        sharpSnapTex.scheduleUpdate()
        frostedSnapTex.scheduleUpdate()
    }

    // Monotonic compositor-synchronized vsync clock (60 / 120 / 144 Hz display-aligned)
    FrameAnimation {
        id: frameClock
        running: false
        onTriggered: {
            waveWin.elapsedSec = Math.min(waveWin.totalDurationSec, elapsedTime)
            if (elapsedTime >= waveWin.totalDurationSec) {
                running = false
                waveWin.waveActive = false
                waveWin.waveCompleted()
            }
        }
    }

    NumberAnimation {
        id: fadeOutAnim
        target: rootItem
        property: "opacity"
        to: 0.0
        duration: waveWin.reducedMotion ? 1 : 200
        easing.type: Easing.InOutCubic
        onFinished: waveWin.waveCompleted()
    }

    // 1. Single event-scoped t=0ms desktop snapshot (uploaded ONCE, zero continuous capture!)
    Image {
        id: rawSnapImg
        width: waveWin.width
        height: waveWin.height
        source: waveWin.hasSnapshot
                ? ("image://zendrop-backdrop/scr_" + waveWin.screenIndex + "_epoch_" + waveWin.snapshotEpoch)
                : ""
        cache: false
        smooth: true
        visible: false
    }

    ShaderEffectSource {
        id: sharpSnapTex
        width: waveWin.width
        height: waveWin.height
        sourceItem: rawSnapImg
        live: false
        hideSource: true
        visible: false
        smooth: true
    }

    // 2. Gentle satin frosted-glass texture pre-rendered ONCE on GPU (live: false => 0.0 ms per-frame blur!)
    Item {
        id: frostGenerator
        width: waveWin.width
        height: waveWin.height
        visible: false

        MultiEffect {
            anchors.fill: parent
            source: rawSnapImg
            blurEnabled: true
            blurMax: 10
            blur: 0.48
            autoPaddingEnabled: false
        }
    }

    ShaderEffectSource {
        id: frostedSnapTex
        width: waveWin.width
        height: waveWin.height
        sourceItem: frostGenerator
        live: false
        hideSource: true
        visible: false
        smooth: true
    }

    Item {
        id: rootItem
        anchors.fill: parent

        ShaderEffect {
            id: waterShader
            anchors.fill: parent
            visible: !waveWin.reducedMotion && (waveWin.waveActive || (waveWin.freezeAtSec >= 0.0 && waveWin.elapsedSec < waveWin.totalDurationSec))
            blending: true

            readonly property variant sharpBackdrop: sharpSnapTex
            readonly property variant frostedBackdrop: frostedSnapTex
            readonly property real elapsedSec: waveWin.elapsedSec
            readonly property real totalSec: waveWin.totalDurationSec
            readonly property real aspect: width / Math.max(1.0, height)
            // Scale approved Signature amplitude (0.0165 @ default 0.85 intensity)
            readonly property real refractAmp: (0.0165 / 0.85) * Math.max(0.30, Math.min(1.0, waveWin.intensity)) * (waveWin.waveMode === 2 ? 0.82 : 1.0)
            readonly property real waveHalfWidth: 0.175
            readonly property real frostStrength: 0.38 * (waveWin.waveMode === 2 ? 0.80 : 1.0)
            readonly property real highlightSubtle: 0.020
            readonly property real hasSnapshot: waveWin.hasSnapshot ? 1.0 : 0.0

            fragmentShader: "qrc:/shaders/fluid_wave.frag.qsb"
        }
    }
}
