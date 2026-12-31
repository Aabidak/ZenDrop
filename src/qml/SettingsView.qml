import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root
    required property var theme

    readonly property var cfg: App.settings
    readonly property var accentSwatches: ["#38bdf8", "#0ea5e9", "#2ed8a3", "#818cf8", "#67e8f9", "#34d399"]
    readonly property var themeModes: [
        { id: "system", label: "System" },
        { id: "dark", label: "Dark" },
        { id: "light", label: "Light" },
        { id: "adaptive", label: "Wallpaper" }
    ]

    FolderDialog {
        id: receiveDirDialog
        title: "Choose Receive Folder"
        onAccepted: {
            const p = selectedFolder.toString().replace(/^file:\/\//, "")
            if (p.length > 0) App.setSetting("receiveDir", decodeURIComponent(p))
        }
    }

    ScrollView {
        id: scrollRoot
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: scrollRoot.availableWidth
            spacing: 16

            Item { height: 8 }

            // Title
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                spacing: 2
                Text {
                    text: "Settings"
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    text: (App.envInfo.distroPretty || "Linux") + " · " + (App.envInfo.desktopEnvironment || "") +
                          " (" + (App.envInfo.displayServer || "") + ") · " + (App.envInfo.visualTier || "TIER_C") +
                          " (" + (App.envInfo.overlayMode || "") + ")"
                    font.pixelSize: 12
                    color: theme.textSecondary
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }

            // 1. General, Visibility & Privacy
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                implicitHeight: sec1.implicitHeight + 32
                radius: theme.radiusMd
                color: theme.surface
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    id: sec1
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 12

                    Text { text: "General & Privacy"; font.pixelSize: 14; font.weight: Font.DemiBold; color: theme.textPrimary }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "ZenDrop On"; font.pixelSize: 13; font.weight: Font.Medium; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Turning ZenDrop off stops network discovery, closes the TLS listener, and halts incoming requests."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: cfg.zendropEnabled !== false; onToggled: function(v) { App.setSetting("zendropEnabled", v) } }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Device display name"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        TextField {
                            id: devNameField
                            Layout.fillWidth: true
                            implicitHeight: 34
                            text: cfg.deviceName || ""
                            maximumLength: 48
                            color: theme.textPrimary
                            onEditingFinished: App.setSetting("deviceName", text)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: parent.activeFocus ? theme.accent : theme.border }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Receive folder"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        Text { text: cfg.receiveDir || ""; font.family: "monospace"; font.pixelSize: 11; color: theme.textSecondary; elide: Text.ElideMiddle; Layout.fillWidth: true }
                        Button {
                            text: "Change"
                            implicitHeight: 30
                            onClicked: receiveDirDialog.open()
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Nearby device visibility"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Advertise this device on your local network over mDNS (_zendrop._tcp) and LAN multicast."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.discoverable); onToggled: function(v) { App.setSetting("discoverable", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Allow incoming requests"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Accept incoming connection and file-sharing requests from nearby devices."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: cfg.allowIncomingRequests !== false; onToggled: function(v) { App.setSetting("allowIncomingRequests", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Trusted devices only (hidden mode)"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Hide public discovery beacons while allowing connections from pinned trusted devices."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.hiddenTrustedOnly); onToggled: function(v) { App.setSetting("hiddenTrustedOnly", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Background receiving"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text {
                                text: Boolean(cfg.backgroundReceiving)
                                      ? "Always-on ultralight receiver (~21 MiB): stays discoverable and lets you accept files without opening ZenDrop."
                                      : "Closing the window quits ZenDrop completely and stops listening."
                                font.pixelSize: 11
                                color: theme.textSecondary
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.backgroundReceiving); onToggled: function(v) { App.setSetting("backgroundReceiving", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Launch at login"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Creates a standard XDG autostart entry in ~/.config/autostart/."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.autoStart); onToggled: function(v) { App.setSetting("autoStart", v) } }
                    }
                }
            }

            // 2. Liquid-Glass Animation & Appearance
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                implicitHeight: sec2.implicitHeight + 32
                radius: theme.radiusMd
                color: theme.surface
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    id: sec2
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 12

                    Text { text: "Liquid-Glass Animation & Appearance"; font.pixelSize: 14; font.weight: Font.DemiBold; color: theme.textPrimary }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text { text: "Appearance"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 128 }
                        Repeater {
                            model: root.themeModes
                            delegate: Button {
                                required property var modelData
                                readonly property string curMode: (cfg.themeMode || "system")
                                readonly property bool active: modelData.id === "adaptive"
                                    ? (curMode === "adaptive" || curMode === "caelestia" || curMode === "wallpaper")
                                    : (curMode === modelData.id)
                                text: modelData.label
                                implicitHeight: 30
                                leftPadding: 8
                                rightPadding: 8
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                onClicked: App.setSetting("themeMode", modelData.id)
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: active ? theme.accentSoft : theme.surfaceElevated
                                    border.width: 1
                                    border.color: active ? theme.accent : theme.border
                                }
                                contentItem: Text { text: parent.text; elide: Text.ElideRight; font.pixelSize: 11; font.weight: active ? Font.DemiBold : Font.Normal; color: active ? theme.accent : theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "High-contrast accessibility theme"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Boosts text, border, and focus-ring contrast while preserving semantic green/amber/red status indicators."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; accessibleLabel: "High contrast accessibility theme"; checked: Boolean(cfg.highContrast); onToggled: function(v) { App.setSetting("highContrast", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: "Standalone accent"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        Repeater {
                            model: root.accentSwatches
                            delegate: Rectangle {
                                required property string modelData
                                width: 24
                                height: 24
                                radius: 12
                                color: modelData
                                border.width: (cfg.accentColor === modelData) ? 2.5 : 1
                                border.color: (cfg.accentColor === modelData) ? theme.textPrimary : theme.border
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: App.setSetting("accentColor", modelData)
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            Text { text: "Liquid-glass animation"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Event-scoped frosted-glass diffusion and single top-center water-droplet refraction."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.animationsEnabled); onToggled: function(v) { App.setSetting("animationsEnabled", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text { text: "Timing preset"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 128 }
                        Repeater {
                            model: [
                                { id: "elegant", label: "Elegant (1.60s)" },
                                { id: "signature", label: "Signature (2.05s)" },
                                { id: "cinematic", label: "Cinematic (2.40s)" }
                            ]
                            delegate: Button {
                                required property var modelData
                                readonly property bool active: (cfg.animationPreset || "signature") === modelData.id
                                text: modelData.label
                                implicitHeight: 30
                                leftPadding: 8
                                rightPadding: 8
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                onClicked: App.setSetting("animationPreset", modelData.id)
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: active ? theme.accentSoft : theme.surfaceElevated
                                    border.width: 1
                                    border.color: active ? theme.accent : theme.border
                                }
                                contentItem: Text {
                                    text: parent.text
                                    elide: Text.ElideRight
                                    font.pixelSize: 11
                                    font.weight: active ? Font.DemiBold : Font.Normal
                                    color: active ? theme.accent : theme.textPrimary
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Refraction intensity"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        Slider {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 80
                            from: 0.30
                            to: 1.00
                            stepSize: 0.05
                            value: cfg.animationIntensity !== undefined ? cfg.animationIntensity : 0.85
                            onMoved: App.setSetting("animationIntensity", Math.round(value * 100) / 100)
                        }
                        Text { text: Math.round((cfg.animationIntensity || 0.85) * 100) + "%"; font.family: "monospace"; font.pixelSize: 11; color: theme.textSecondary; Layout.preferredWidth: 38; horizontalAlignment: Text.AlignRight }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        opacity: Boolean(cfg.animationsEnabled) && !Boolean(cfg.reducedMotion) ? 1.0 : 0.5
                        Text { text: "Frosted blur intensity"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        Slider {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 80
                            enabled: Boolean(cfg.animationsEnabled) && !Boolean(cfg.reducedMotion)
                            from: 0.00
                            to: 1.50
                            stepSize: 0.05
                            value: cfg.frostedBlurStrength !== undefined ? cfg.frostedBlurStrength : 1.00
                            onMoved: App.setSetting("frostedBlurStrength", Math.round(value * 100) / 100)
                        }
                        Text { text: Math.round(((cfg.frostedBlurStrength !== undefined ? cfg.frostedBlurStrength : 1.00)) * 100) + "%"; font.family: "monospace"; font.pixelSize: 11; color: theme.textSecondary; Layout.preferredWidth: 38; horizontalAlignment: Text.AlignRight }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Reduced motion"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.reducedMotion); onToggled: function(v) { App.setSetting("reducedMotion", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Liquid notification sounds"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Subtle water-droplet sonic feedback synchronized with incoming requests, confirmed connections, completions, and failures."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; accessibleLabel: "Liquid notification sounds"; checked: cfg.notificationSounds !== false; onToggled: function(v) { App.setSetting("notificationSounds", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        opacity: cfg.notificationSounds !== false ? 1.0 : 0.5
                        Text { text: "Sound volume"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        Slider {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 80
                            enabled: cfg.notificationSounds !== false
                            from: 0.00
                            to: 1.25
                            stepSize: 0.05
                            value: cfg.notificationSoundVolume !== undefined ? cfg.notificationSoundVolume : 0.85
                            onMoved: App.setSetting("notificationSoundVolume", Math.round(value * 100) / 100)
                        }
                        Text { text: Math.round(((cfg.notificationSoundVolume !== undefined ? cfg.notificationSoundVolume : 0.85)) * 100) + "%"; font.family: "monospace"; font.pixelSize: 11; color: theme.textSecondary; Layout.preferredWidth: 38; horizontalAlignment: Text.AlignRight }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        opacity: cfg.notificationSounds !== false ? 1.0 : 0.5
                        Text { text: "Preview sounds"; font.pixelSize: 12; color: theme.textSecondary; Layout.preferredWidth: 168 }
                        Repeater {
                            model: [
                                { id: "request", label: "Request" },
                                { id: "accepted", label: "Connected" },
                                { id: "completed", label: "Completed" },
                                { id: "failed", label: "Failed" }
                            ]
                            delegate: Button {
                                required property var modelData
                                text: modelData.label
                                implicitHeight: 28
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                enabled: cfg.notificationSounds !== false
                                onClicked: App.previewSound(modelData.id)
                                background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                                contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Notifications (respect Do Not Disturb)"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.respectDnd); onToggled: function(v) { App.setSetting("respectDnd", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Suppress full-display animation over fullscreen apps"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.respectFullscreen); onToggled: function(v) { App.setSetting("respectFullscreen", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: "Preview transition"; font.pixelSize: 12; color: theme.textSecondary; Layout.preferredWidth: 168 }
                        Button {
                            text: "Incoming Request"
                            implicitHeight: 30
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onClicked: App.previewFluidWave(0)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                        }
                        Button {
                            text: "Connected"
                            implicitHeight: 30
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onClicked: App.previewFluidWave(1)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                        }
                        Button {
                            text: "Pending Approval"
                            implicitHeight: 30
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onClicked: App.previewFluidWave(3)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight }
                        }
                    }
                }
            }

            // 2B. Remote Sharing (Magic Wormhole — Configurable Relay Infrastructure)
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                implicitHeight: secRemote.implicitHeight + 32
                radius: theme.radiusMd
                color: theme.surface
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    id: secRemote
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 12

                    Text { text: "Remote Sharing (Magic Wormhole)"; font.pixelSize: 14; font.weight: Font.DemiBold; color: theme.textPrimary }

                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: "Remote backend loads on demand only when creating or joining a one-time invitation. Default community relays operate under fair-use guidelines; configure a self-hosted relay for heavy workloads."
                        font.pixelSize: 11
                        color: theme.textSecondary
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Mailbox server URL"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        TextField {
                            Layout.fillWidth: true
                            implicitHeight: 32
                            text: cfg.remoteMailboxUrl || "wss://relay.magic-wormhole.io/v1"
                            font.family: "monospace"
                            font.pixelSize: 12
                            color: theme.textPrimary
                            onEditingFinished: App.setSetting("remoteMailboxUrl", text)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: parent.activeFocus ? theme.accent : theme.border }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Transit relay endpoint"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        TextField {
                            Layout.fillWidth: true
                            implicitHeight: 32
                            text: cfg.remoteTransitRelay !== undefined ? cfg.remoteTransitRelay : "tcp:transit.magic-wormhole.io:4001"
                            font.family: "monospace"
                            font.pixelSize: 12
                            color: theme.textPrimary
                            onEditingFinished: App.setSetting("remoteTransitRelay", text)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: parent.activeFocus ? theme.accent : theme.border }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Attempt direct peer-to-peer connection"; font.pixelSize: 13; color: theme.textPrimary }
                            Text { text: "Prefer direct encrypted TCP transfer between endpoints whenever network routing permits."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: cfg.remoteAllowDirectP2p !== false; onToggled: function(v) { App.setSetting("remoteAllowDirectP2p", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Allow encrypted transit relay fallback"; font.pixelSize: 13; color: theme.textPrimary }
                            Text { text: "Use the configured transit relay when symmetric NAT or firewalls block direct P2P."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: cfg.remoteAllowRelayFallback !== false; onToggled: function(v) { App.setSetting("remoteAllowRelayFallback", v) } }
                    }
                }
            }

            // 3. Transfers, Network & Desktop Integration
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                implicitHeight: sec3.implicitHeight + 32
                radius: theme.radiusMd
                color: theme.surface
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    id: sec3
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 12

                    Text { text: "Transfers & Desktop Integration"; font.pixelSize: 14; font.weight: Font.DemiBold; color: theme.textPrimary }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Filename conflict policy"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        Repeater {
                            model: [
                                { id: "keep_both", label: "Keep both" },
                                { id: "skip", label: "Skip" },
                                { id: "replace", label: "Replace" }
                            ]
                            delegate: Button {
                                required property var modelData
                                readonly property bool active: (cfg.conflictPolicy || "keep_both") === modelData.id
                                text: modelData.label
                                implicitHeight: 30
                                onClicked: App.setSetting("conflictPolicy", modelData.id)
                                background: Rectangle { radius: theme.radiusSm; color: active ? theme.accentSoft : theme.surfaceElevated; border.width: 1; border.color: active ? theme.accent : theme.border }
                                contentItem: Text { text: parent.text; font.pixelSize: 11; color: active ? theme.accent : theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Bandwidth limit (KiB/s)"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 168 }
                        TextField {
                            implicitWidth: 120
                            implicitHeight: 32
                            text: String(cfg.bandwidthLimitKbps || 0)
                            validator: IntValidator { bottom: 0; top: 1000000 }
                            color: theme.textPrimary
                            onEditingFinished: App.setSetting("bandwidthLimitKbps", parseInt(text || "0"))
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                        }
                        Text { text: "0 = unlimited"; font.pixelSize: 11; color: theme.textSecondary }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Transfer history"; font.pixelSize: 13; color: theme.textPrimary }
                            Text { text: App.history.length + " recorded entry(s) stored locally in SQLite"; font.pixelSize: 11; color: theme.textSecondary }
                        }
                        Button {
                            text: "Clear History"
                            enabled: App.history.length > 0
                            implicitHeight: 30
                            onClicked: App.clearHistory()
                            background: Rectangle { radius: theme.radiusSm; color: parent.enabled ? theme.surfaceElevated : theme.surface; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: parent.enabled ? theme.textPrimary : theme.textMuted; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

                    // Universal File Manager Context-Menu Integrations ("Share with ZenDrop" across all 9 target Linux file managers)
                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "File manager context menus ('Share with ZenDrop')"; font.pixelSize: 13; font.weight: Font.DemiBold; color: theme.textPrimary }
                            Text { text: "Safe user-local argv integration (`zendrop send -- %F`), reversible and preserving custom user actions."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        Button {
                            text: "Enable Detected"
                            implicitHeight: 30
                            Accessible.name: "Enable Share with ZenDrop for all detected file managers"
                            onClicked: App.installDetectedFileManagers()
                            background: Rectangle { radius: theme.radiusSm; color: theme.accentSoft; border.width: 1; border.color: theme.accentBorder }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; font.weight: Font.DemiBold; color: theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Repeater {
                            model: App.fileManagers || []
                            delegate: Rectangle {
                                id: fmRow
                                required property var modelData
                                Layout.fillWidth: true
                                implicitHeight: 44
                                radius: theme.radiusSm
                                color: theme.surfaceElevated
                                border.width: 1
                                border.color: fmRow.modelData.installed ? theme.accentBorder : theme.borderSubtle

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 10
                                    spacing: 10

                                    Rectangle {
                                        width: 7
                                        height: 7
                                        radius: 3.5
                                        color: fmRow.modelData.installed
                                               ? theme.success
                                               : (fmRow.modelData.detected ? theme.accent : theme.textMuted)
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        Text {
                                            text: fmRow.modelData.displayName +
                                                  (fmRow.modelData.detected
                                                   ? (fmRow.modelData.version ? ("  ·  " + fmRow.modelData.version) : "  ·  Detected")
                                                   : "  ·  Not detected on PATH")
                                            font.pixelSize: 12
                                            font.weight: Font.Medium
                                            color: fmRow.modelData.detected || fmRow.modelData.installed ? theme.textPrimary : theme.textSecondary
                                            elide: Text.ElideRight
                                            Layout.fillWidth: true
                                        }
                                        Text {
                                            text: fmRow.modelData.mechanism
                                            font.pixelSize: 10
                                            color: theme.textSecondary
                                            elide: Text.ElideRight
                                            Layout.fillWidth: true
                                        }
                                    }

                                    Button {
                                        text: fmRow.modelData.installed ? "Remove" : "Enable"
                                        implicitHeight: 28
                                        leftPadding: 10
                                        rightPadding: 10
                                        Accessible.name: (fmRow.modelData.installed ? "Remove " : "Enable ") + fmRow.modelData.displayName + " integration"
                                        onClicked: fmRow.modelData.installed
                                                   ? App.uninstallFileManagerIntegration(fmRow.modelData.id)
                                                   : App.installFileManagerIntegration(fmRow.modelData.id)
                                        background: Rectangle {
                                            radius: 6
                                            color: fmRow.modelData.installed ? theme.dangerSoft : theme.surface
                                            border.width: 1
                                            border.color: fmRow.modelData.installed ? theme.danger : theme.border
                                        }
                                        contentItem: Text {
                                            text: parent.text
                                            font.pixelSize: 11
                                            font.weight: Font.Medium
                                            color: fmRow.modelData.installed ? theme.danger : theme.textPrimary
                                            horizontalAlignment: Text.AlignHCenter
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

                    // System Tray & Process Lifecycle (Section 8: Full parity when tray is unavailable)
                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text {
                                text: App.trayAvailable
                                      ? "System tray active (StatusNotifierItem / XEmbed)"
                                      : "System tray host not detected in this desktop session"
                                font.pixelSize: 13
                                color: theme.textPrimary
                                Layout.fillWidth: true
                            }
                            Text {
                                text: App.trayAvailable
                                      ? "All tray controls (ZenDrop On/Off, Downloads, Quit) are also accessible directly inside this window."
                                      : "All lifecycle controls remain available directly in ZenDrop. Use Quit to stop background receiving completely (0 resident processes)."
                                font.pixelSize: 11
                                color: theme.textSecondary
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                        Button {
                            text: "Quit ZenDrop"
                            implicitHeight: 30
                            Accessible.name: "Quit ZenDrop and terminate background process"
                            onClicked: App.quitZenDrop()
                            background: Rectangle { radius: theme.radiusSm; color: theme.dangerSoft; border.width: 1; border.color: theme.danger }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; font.weight: Font.DemiBold; color: theme.danger; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }
                }
            }

            // 4. About & Version Information (Section 5.D)
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                implicitHeight: sec4.implicitHeight + 32
                radius: theme.radiusMd
                color: theme.surface
                border.width: 1
                border.color: theme.border

                RowLayout {
                    id: sec4
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 14

                    Image {
                        width: 44
                        height: 44
                        source: theme.appLogoSource
                        sourceSize: Qt.size(88, 88)
                        smooth: true
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            text: "ZenDrop v" + App.version + " — Share seamlessly."
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            color: theme.textPrimary
                        }
                        Text {
                            text: "Protocol v1 · Mutual TLS 1.3 (ECDSA P-256) · Streaming SHA-256 · Apache-2.0 License"
                            font.pixelSize: 11
                            color: theme.textSecondary
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        Text {
                            text: "Local SPKI Fingerprint: " + App.shortFingerprint + " · Zero cloud, telemetry, or external servers"
                            font.family: "monospace"
                            font.pixelSize: 10
                            color: theme.textMuted
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                }
            }

            Item { height: 22 }
        }
    }
}
