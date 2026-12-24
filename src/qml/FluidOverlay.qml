import QtQuick

Window {
    id: waveWin
    visible: false
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool | Qt.WindowDoesNotAcceptFocus

    // Populated by OverlayController before show()
    property int waveMode: 0 // 0 = incoming request, 1 = confirmed session (both devices), 2 = verified completion
    property int screenIndex: 0
    property int snapshotEpoch: 0
    property bool hasSnapshot: false
    property bool reducedMotion: false
    property real intensity: 0.85
    property real frostedBlur: 1.0
    property real totalDurationSec: 2.05
    property real freezeAtSec: -1.0
    property color glassAccent: "#38bdf8"

    property real elapsedSec: 0.0
    property int warmupFrames: 0
    property bool waveActive: false
    property bool dismissing: false

    readonly property real clampedFrost: Math.max(0.0, Math.min(1.5, frostedBlur))
    readonly property bool frostEnabled: hasSnapshot && clampedFrost > 0.01
    // Keep hardware-bilinear 13-tap Gaussian offsets <= 1.0 texel step to prevent comb aliasing;
    // for >100% frost (1.0..1.5), smoothly downsample the offscreen pyramid (wider optical sigma + fewer shaded pixels!).
    readonly property real frostStepScale: Math.min(1.0, clampedFrost)
    readonly property real frostResScale: clampedFrost > 1.0 ? (1.0 / (1.0 + (clampedFrost - 1.0) * 1.35)) : 1.0
    readonly property int halfW: Math.max(64, Math.round(width * 0.58 * frostResScale))
    readonly property int halfH: Math.max(64, Math.round(height * 0.58 * frostResScale))
    readonly property int thirdW: Math.max(48, Math.round(width * 0.44 * frostResScale))
    readonly property int thirdH: Math.max(48, Math.round(height * 0.44 * frostResScale))
    readonly property bool keepBlurPyramidLive: warmupFrames < 6 || freezeAtSec >= 0.0

    signal waveCompleted()

    function dismiss() {
        if (dismissing) return
        dismissing = true
        frameClock.running = false
        fadeOutAnim.start()
    }

    function dismissImmediatelyForSafety() {
        if (dismissing) return
        dismissing = true
        frameClock.running = false
        waveActive = false
        waveCompleted()
    }

    onVisibleChanged: {
        if (visible) {
            dismissing = false
            warmupFrames = 0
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
        warmupFrames = 0
        sharpSnapTex.scheduleUpdate()
        midBlurHTex.scheduleUpdate()
        frostMidTex.scheduleUpdate()
        deepBlurHTex.scheduleUpdate()
        frostDeepTex.scheduleUpdate()
    }

    // Monotonic compositor-synchronized vsync clock (60 / 120 / 144 Hz display-aligned)
    FrameAnimation {
        id: frameClock
        running: false
        onTriggered: {
            if (waveWin.warmupFrames < 8)
                waveWin.warmupFrames += 1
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
        duration: waveWin.reducedMotion ? 1 : 160
        easing.type: Easing.InOutCubic
        onFinished: waveWin.waveCompleted()
    }

    // =========================================================================
    // 1. EVENT-SCOPED t=0ms DESKTOP SNAPSHOT + PRECOMPILED QSB GAUSSIAN PYRAMID
    //    NOTE: sourceItems MUST keep `visible: true` with `hideSource: true` on
    //    their consuming ShaderEffectSource so Qt 6 Scene Graph builds and uploads
    //    the offscreen FBO pyramid deterministically without painting raw items!
    // =========================================================================
    Image {
        id: rawSnapImg
        width: waveWin.width
        height: waveWin.height
        source: waveWin.hasSnapshot
                ? ("image://zendrop-backdrop/scr_" + waveWin.screenIndex + "_epoch_" + waveWin.snapshotEpoch)
                : ""
        asynchronous: false
        cache: false
        smooth: true
        visible: waveWin.hasSnapshot
    }

    ShaderEffectSource {
        id: sharpSnapTex
        width: waveWin.width
        height: waveWin.height
        sourceItem: rawSnapImg
        live: waveWin.keepBlurPyramidLive
        hideSource: true
        visible: false
        smooth: true
    }

    // Stage 1: Mid-frost separable Gaussian (0.58x res -> effective sigma ~ 3.8 px @ 100%, scaled by frostedBlur)
    ShaderEffect {
        id: midBlurHNode
        width: waveWin.halfW
        height: waveWin.halfH
        visible: waveWin.frostEnabled
        blending: false
        readonly property variant srcTex: sharpSnapTex
        readonly property real stepX: (0.72 * waveWin.frostStepScale) / Math.max(1.0, width)
        readonly property real stepY: 0.0
        fragmentShader: "qrc:/shaders/gaussian_blur.frag.qsb"
    }

    ShaderEffectSource {
        id: midBlurHTex
        width: waveWin.halfW
        height: waveWin.halfH
        sourceItem: midBlurHNode
        live: waveWin.frostEnabled && waveWin.keepBlurPyramidLive
        hideSource: true
        visible: false
        smooth: true
    }

    ShaderEffect {
        id: midBlurVNode
        width: waveWin.halfW
        height: waveWin.halfH
        visible: waveWin.frostEnabled
        blending: false
        readonly property variant srcTex: midBlurHTex
        readonly property real stepX: 0.0
        readonly property real stepY: (0.72 * waveWin.frostStepScale) / Math.max(1.0, height)
        fragmentShader: "qrc:/shaders/gaussian_blur.frag.qsb"
    }

    ShaderEffectSource {
        id: frostMidTex
        width: waveWin.halfW
        height: waveWin.halfH
        sourceItem: midBlurVNode
        live: waveWin.frostEnabled && waveWin.keepBlurPyramidLive
        hideSource: true
        visible: false
        smooth: true
    }

    // Stage 2: Satin frosted-glass separable Gaussian (0.44x cascaded -> sigma ~ 7.4 px @ 100%, scaled by frostedBlur)
    ShaderEffect {
        id: deepBlurHNode
        width: waveWin.thirdW
        height: waveWin.thirdH
        visible: waveWin.frostEnabled
        blending: false
        readonly property variant srcTex: frostMidTex
        readonly property real stepX: (0.88 * waveWin.frostStepScale) / Math.max(1.0, width)
        readonly property real stepY: 0.0
        fragmentShader: "qrc:/shaders/gaussian_blur.frag.qsb"
    }

    ShaderEffectSource {
        id: deepBlurHTex
        width: waveWin.thirdW
        height: waveWin.thirdH
        sourceItem: deepBlurHNode
        live: waveWin.frostEnabled && waveWin.keepBlurPyramidLive
        hideSource: true
        visible: false
        smooth: true
    }

    ShaderEffect {
        id: deepBlurVNode
        width: waveWin.thirdW
        height: waveWin.thirdH
        visible: waveWin.frostEnabled
        blending: false
        readonly property variant srcTex: deepBlurHTex
        readonly property real stepX: 0.0
        readonly property real stepY: (0.88 * waveWin.frostStepScale) / Math.max(1.0, height)
        fragmentShader: "qrc:/shaders/gaussian_blur.frag.qsb"
    }

    ShaderEffectSource {
        id: frostDeepTex
        width: waveWin.thirdW
        height: waveWin.thirdH
        sourceItem: deepBlurVNode
        live: waveWin.frostEnabled && waveWin.keepBlurPyramidLive
        hideSource: true
        visible: false
        smooth: true
    }

    // =========================================================================
    // 2. SINGLE TOP-CENTER (0.50, 0.00) LIQUID-GLASS WATER-DROPLET REFRACTION
    // =========================================================================
    Item {
        id: rootItem
        anchors.fill: parent

        ShaderEffect {
            id: waterShader
            anchors.fill: parent
            visible: !waveWin.reducedMotion && (waveWin.waveActive || (waveWin.freezeAtSec >= 0.0 && waveWin.elapsedSec < waveWin.totalDurationSec))
            blending: true

            readonly property variant sharpBackdrop: sharpSnapTex
            readonly property variant midFrostBackdrop: frostMidTex
            readonly property variant deepFrostBackdrop: frostDeepTex
            readonly property real elapsedSec: waveWin.elapsedSec
            readonly property real totalSec: waveWin.totalDurationSec
            readonly property real aspect: width / Math.max(1.0, height)
            // Scale approved Signature amplitude (0.0165 @ default 0.85 intensity)
            readonly property real refractAmp: (0.0165 / 0.85) * Math.max(0.30, Math.min(1.0, waveWin.intensity)) * (waveWin.waveMode === 2 ? 0.82 : 1.0)
            readonly property real waveHalfWidth: 0.175
            readonly property real frostStrength: Math.min(1.0, waveWin.clampedFrost) * (waveWin.waveMode === 2 ? 0.82 : 1.0)
            readonly property real highlightSubtle: 0.020
            readonly property real hasSnapshot: waveWin.hasSnapshot ? 1.0 : 0.0
            readonly property real tintR: waveWin.glassAccent.r
            readonly property real tintG: waveWin.glassAccent.g
            readonly property real tintB: waveWin.glassAccent.b

            fragmentShader: "qrc:/shaders/fluid_wave.frag.qsb"
        }

        // Section 2 Safety Guard: If the user clicks or scrolls while a frozen snapshot
        // is refracting desktop coordinates, immediately dismiss the frozen visual effect
        // rather than forwarding a potentially misleading click to shifted pixels!
        MouseArea {
            anchors.fill: parent
            enabled: waveWin.hasSnapshot && waveWin.waveActive && waveWin.freezeAtSec < 0.0
            acceptedButtons: Qt.AllButtons
            onPressed: function(mouse) {
                mouse.accepted = true
                waveWin.dismissImmediatelyForSafety()
            }
            onWheel: function(wheel) {
                wheel.accepted = true
                waveWin.dismissImmediatelyForSafety()
            }
        }
    }
}
