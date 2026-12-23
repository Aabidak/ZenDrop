import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root
    required property var theme

    readonly property var cfg: App.settings
    readonly property var accentSwatches: ["#2ed8a3", "#38bdf8", "#818cf8", "#f472b6", "#fb923c", "#4ade80"]
    readonly property var themeModes: [
        { id: "system", label: "System" },
        { id: "dark", label: "Dark" },
        { id: "light", label: "Light" },
        { id: "caelestia", label: "Caelestia" }
    ]

    FolderDialog {
        id: receiveDirDialog
        title: "Choose Received Files Folder"
        onAccepted: {
            const p = selectedFolder.toString().replace(/^file:\/\//, "")
            if (p.length > 0) App.setSetting("receiveDir", decodeURIComponent(p))
        }
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: parent.width
            spacing: 16

            Item { height: 8 }

            // Title
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 24
                Layout.rightMargin: 24
                spacing: 2
                Text {
                    text: "Settings & Privacy"
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    color: theme.textPrimary
                }
                Text {
                    text: "Environment: " + (App.envInfo.distroPretty || "Linux") + " · " + (App.envInfo.desktopEnvironment || "") +
                          " (" + (App.envInfo.displayServer || "") + ") · Overlay: " + (App.envInfo.overlayMode || "")
                    font.pixelSize: 12
                    color: theme.textSecondary
                }
            }

            // 1. Identity & Discoverability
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

                    Text { text: "Device Identity & Privacy"; font.pixelSize: 14; font.weight: Font.DemiBold; color: theme.textPrimary }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Display name"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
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
                        Text { text: "Received folder"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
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
                            Text { text: "Discoverable on local network"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Advertise over mDNS (_zendrop._tcp) and local LAN multicast."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.discoverable); onToggled: function(v) { App.setSetting("discoverable", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Hidden (trusted devices only)"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Stop broadcasting discovery beacons while still accepting connections from pinned trusted devices."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.hiddenTrustedOnly); onToggled: function(v) { App.setSetting("hiddenTrustedOnly", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Always require incoming connection confirmation"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Never accept unknown devices silently."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.requireRequestConfirm); onToggled: function(v) { App.setSetting("requireRequestConfirm", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Always confirm incoming file transfers"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Prompt with file names, sizes, and conflict action before writing data."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.requireTransferConfirm); onToggled: function(v) { App.setSetting("requireTransferConfirm", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Background receiving (keep alive in tray when closed)"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text {
                                text: Boolean(cfg.backgroundReceiving)
                                      ? "Active: closing the window keeps ZenDrop listening in the system tray. Fully quitting stops receiving."
                                      : "Off (default): closing the window completely terminates ZenDrop and stops listening."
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
                            Text { text: "Start ZenDrop automatically at login"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "Manages ~/.config/autostart/io.github.zendrop.ZenDrop.desktop."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.autoStart); onToggled: function(v) { App.setSetting("autoStart", v) } }
                    }
                }
            }

            // 2. Signature Fluid Animation & Appearance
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

                    Text { text: "Fluid Animation & Appearance"; font.pixelSize: 14; font.weight: Font.DemiBold; color: theme.textPrimary }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: "Theme"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
                        Repeater {
                            model: root.themeModes
                            delegate: Button {
                                required property var modelData
                                readonly property bool active: (cfg.themeMode || "system") === modelData.id
                                text: modelData.label
                                implicitHeight: 30
                                onClicked: App.setSetting("themeMode", modelData.id)
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: active ? theme.accentSoft : theme.surfaceElevated
                                    border.width: 1
                                    border.color: active ? theme.accent : theme.border
                                }
                                contentItem: Text { text: parent.text; font.pixelSize: 11; font.weight: active ? Font.DemiBold : Font.Normal; color: active ? theme.accent : theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: "Accent color"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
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
                            Text { text: "Full-display refractive water ripple"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                            Text { text: "GPU-accelerated single top-center (0.50, 0.00) optical water-droplet refraction transition."; font.pixelSize: 11; color: theme.textSecondary; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.animationsEnabled); onToggled: function(v) { App.setSetting("animationsEnabled", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: "Wave timing preset"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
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
                                onClicked: App.setSetting("animationPreset", modelData.id)
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: active ? theme.accentSoft : theme.surfaceElevated
                                    border.width: 1
                                    border.color: active ? theme.accent : theme.border
                                }
                                contentItem: Text {
                                    text: parent.text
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
                        Text { text: "Wave intensity"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
                        Slider {
                            Layout.fillWidth: true
                            from: 0.30
                            to: 1.00
                            stepSize: 0.05
                            value: cfg.animationIntensity !== undefined ? cfg.animationIntensity : 0.85
                            onMoved: App.setSetting("animationIntensity", Math.round(value * 100) / 100)
                        }
                        Text { text: Math.round((cfg.animationIntensity || 0.85) * 100) + "%"; font.family: "monospace"; font.pixelSize: 11; color: theme.textSecondary }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Reduced motion"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.reducedMotion); onToggled: function(v) { App.setSetting("reducedMotion", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Respect Do Not Disturb"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.respectDnd); onToggled: function(v) { App.setSetting("respectDnd", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Suppress full-display wave over fullscreen apps"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.respectFullscreen); onToggled: function(v) { App.setSetting("respectFullscreen", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Show fluid wave across all monitors (default: active monitor)"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.multiMonitorAnimation); onToggled: function(v) { App.setSetting("multiMonitorAnimation", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "Notification sounds"; font.pixelSize: 13; color: theme.textPrimary; Layout.fillWidth: true }
                        ZenSwitch { theme: root.theme; checked: Boolean(cfg.notificationSounds); onToggled: function(v) { App.setSetting("notificationSounds", v) } }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text { text: "Preview wave"; font.pixelSize: 12; color: theme.textSecondary }
                        Button {
                            text: "Incoming Request"
                            implicitHeight: 30
                            onClicked: App.previewFluidWave(0)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                        Button {
                            text: "Connected"
                            implicitHeight: 30
                            onClicked: App.previewFluidWave(1)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                        Button {
                            text: "Completed"
                            implicitHeight: 30
                            onClicked: App.previewFluidWave(2)
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                            contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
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

                    Text { text: "Transfers, Network & Thunar"; font.pixelSize: 14; font.weight: Font.DemiBold; color: theme.textPrimary }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Filename conflict policy"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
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
                        Text { text: "Max concurrent transfers"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
                        SpinBox {
                            from: 1
                            to: 4
                            value: cfg.maxConcurrentTransfers || 2
                            onValueModified: App.setSetting("maxConcurrentTransfers", value)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Bandwidth limit (KiB/s)"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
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
                        spacing: 10
                        Text { text: "History retention (days)"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
                        SpinBox {
                            from: 1
                            to: 365
                            value: cfg.historyRetentionDays || 30
                            onValueModified: App.setSetting("historyRetentionDays", value)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { text: "Preferred network iface"; font.pixelSize: 13; color: theme.textPrimary; Layout.preferredWidth: 160 }
                        TextField {
                            Layout.fillWidth: true
                            implicitHeight: 32
                            text: cfg.preferredInterface || ""
                            placeholderText: "Auto (all private LAN interfaces)"
                            color: theme.textPrimary
                            placeholderTextColor: theme.textMuted
                            onEditingFinished: App.setSetting("preferredInterface", text.trim())
                            background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

                    RowLayout {
                        Layout.fillWidth: true
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Text { text: "Thunar Context Menu ('Send Nearby with ZenDrop')"; font.pixelSize: 13; color: theme.textPrimary }
                            Text { text: App.thunarInstalled ? "Installed cleanly in ~/.config/Thunar/uca.xml" : "Not installed yet (reversible, preserves existing actions)"; font.pixelSize: 11; color: theme.textSecondary }
                        }
                        Button {
                            text: App.thunarInstalled ? "Remove Action" : "Install Action"
                            implicitHeight: 32
                            onClicked: App.thunarInstalled ? App.uninstallThunarIntegration() : App.installThunarIntegration()
                            background: Rectangle { radius: theme.radiusSm; color: App.thunarInstalled ? theme.dangerSoft : theme.accentSoft; border.width: 1; border.color: App.thunarInstalled ? theme.danger : theme.accentBorder }
                            contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.Medium; color: App.thunarInstalled ? theme.danger : theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }
                }
            }

            Item { height: 20 }
        }
    }
}
