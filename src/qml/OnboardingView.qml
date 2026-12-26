import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root
    required property var theme

    property string chosenName: App.settings.deviceName || "Linux Device"
    property string chosenAvatar: App.settings.avatarId || "wave"
    property string chosenDir: App.settings.receiveDir || ""
    property bool chosenDiscoverable: false
    property bool chosenBackground: false
    property bool chosenAnimations: true

    readonly property var avatarOptions: [
        { id: "wave", label: "Wave" },
        { id: "compass", label: "Compass" },
        { id: "shield", label: "Shield" },
        { id: "terminal", label: "Terminal" },
        { id: "spark", label: "Spark" },
        { id: "leaf", label: "Leaf" }
    ]

    FolderDialog {
        id: dirPicker
        title: "Choose Received Files Directory"
        onAccepted: {
            const p = selectedFolder.toString().replace(/^file:\/\//, "")
            if (p.length > 0) root.chosenDir = decodeURIComponent(p)
        }
    }

    Rectangle {
        anchors.fill: parent
        color: theme.bg

        ScrollView {
            anchors.fill: parent
            contentWidth: availableWidth
            clip: true

            Item {
                width: parent.width
                implicitHeight: Math.max(root.height, card.implicitHeight + 64)

                Rectangle {
                    id: card
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 48, 560)
                    implicitHeight: contentCol.implicitHeight + 56
                    radius: theme.radiusLg
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border

                    ColumnLayout {
                        id: contentCol
                        anchors.fill: parent
                        anchors.margins: 28
                        spacing: 18

                        RowLayout {
                            spacing: 14
                            Image {
                                width: 48
                                height: 48
                                source: theme.appLogoSource
                                sourceSize: Qt.size(96, 96)
                                smooth: true
                            }

                            ColumnLayout {
                                spacing: 2
                                Text {
                                    text: "Welcome to ZenDrop"
                                    font.pixelSize: 21
                                    font.weight: Font.DemiBold
                                    color: theme.textPrimary
                                }
                                Text {
                                    text: "Share seamlessly across nearby TLS 1.3 LAN and optional Magic Wormhole remote codes — zero accounts."
                                    font.pixelSize: 12
                                    color: theme.textSecondary
                                    wrapMode: Text.WordWrap
                                    Layout.maximumWidth: 420
                                }
                            }
                        }

                        Rectangle { Layout.fillWidth: true; height: 1; color: theme.borderSubtle }

                        // Display name
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Text {
                                text: "Device display name"
                                font.pixelSize: 12
                                font.weight: Font.Medium
                                color: theme.textPrimary
                            }
                            TextField {
                                id: nameInput
                                Accessible.role: Accessible.EditableText
                                Accessible.name: "Device display name"
                                Layout.fillWidth: true
                                implicitHeight: 38
                                text: root.chosenName
                                maximumLength: 48
                                placeholderText: "e.g. Studio Workstation"
                                color: theme.textPrimary
                                placeholderTextColor: theme.textMuted
                                onTextChanged: root.chosenName = text
                                Keys.onReturnPressed: startBtn.clicked()
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: theme.surfaceElevated
                                    border.width: 1
                                    border.color: parent.activeFocus ? theme.accent : theme.border
                                }
                            }
                            Text {
                                text: "Visible only on your local network when discoverability is enabled. Personal usernames are never exposed automatically."
                                font.pixelSize: 11
                                color: theme.textSecondary
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }

                        // Avatar selection
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                text: "Device icon"
                                font.pixelSize: 12
                                font.weight: Font.Medium
                                color: theme.textPrimary
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Repeater {
                                    model: root.avatarOptions
                                    delegate: Rectangle {
                                        required property var modelData
                                        readonly property bool selected: root.chosenAvatar === modelData.id
                                        activeFocusOnTab: true
                                        Accessible.role: Accessible.RadioButton
                                        Accessible.name: "Device icon " + modelData.label
                                        Accessible.checked: selected
                                        Keys.onSpacePressed: root.chosenAvatar = modelData.id
                                        Keys.onReturnPressed: root.chosenAvatar = modelData.id
                                        Layout.fillWidth: true
                                        implicitHeight: 54
                                        radius: theme.radiusSm
                                        color: selected ? theme.accentSoft : theme.surfaceElevated
                                        border.width: (selected || activeFocus) ? 1.5 : 1
                                        border.color: (selected || activeFocus) ? theme.accent : theme.border

                                        ColumnLayout {
                                            anchors.centerIn: parent
                                            spacing: 2
                                            Text {
                                                Layout.alignment: Qt.AlignHCenter
                                                text: theme.avatarGlyph(modelData.id)
                                                font.pixelSize: 15
                                                font.weight: Font.Bold
                                                color: selected ? theme.accent : theme.avatarTint(modelData.id)
                                            }
                                            Text {
                                                Layout.alignment: Qt.AlignHCenter
                                                text: modelData.label
                                                font.pixelSize: 10
                                                color: selected ? theme.textPrimary : theme.textSecondary
                                            }
                                        }

                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.chosenAvatar = modelData.id
                                        }
                                    }
                                }
                            }
                        }

                        // Receive directory
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Text {
                                text: "Received files folder"
                                font.pixelSize: 12
                                font.weight: Font.Medium
                                color: theme.textPrimary
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: 36
                                    radius: theme.radiusSm
                                    color: theme.surfaceElevated
                                    border.width: 1
                                    border.color: theme.border
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.margins: 10
                                        text: root.chosenDir
                                        font.family: "monospace"
                                        font.pixelSize: 11
                                        color: theme.textPrimary
                                        elide: Text.ElideMiddle
                                    }
                                }
                                Button {
                                    text: "Browse…"
                                    implicitHeight: 36
                                    onClicked: dirPicker.open()
                                    background: Rectangle {
                                        radius: theme.radiusSm
                                        color: parent.hovered ? theme.accentSoft : theme.surfaceElevated
                                        border.width: 1
                                        border.color: theme.border
                                    }
                                    contentItem: Text {
                                        text: parent.text
                                        font.pixelSize: 12
                                        color: theme.textPrimary
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                        }

                        // Privacy-first toggles
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 10

                            RowLayout {
                                Layout.fillWidth: true
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: "Make this device discoverable on local network"
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: theme.textPrimary
                                    }
                                    Text {
                                        text: "Off by default for privacy. Connections and transfers always require explicit approval."
                                        font.pixelSize: 11
                                        color: theme.textSecondary
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }
                                ZenSwitch {
                                    theme: root.theme
                                    checked: root.chosenDiscoverable
                                    onToggled: function(v) {
                                        root.chosenDiscoverable = v
                                        if (v) root.chosenBackground = true
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: "Always-on lightweight background receiver"
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: theme.textPrimary
                                    }
                                    Text {
                                        text: "Stay discoverable and accept incoming files directly from the floating notification (~21 MiB) without opening ZenDrop."
                                        font.pixelSize: 11
                                        color: theme.textSecondary
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }
                                ZenSwitch {
                                    theme: root.theme
                                    checked: root.chosenBackground
                                    onToggled: function(v) { root.chosenBackground = v }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        text: "Liquid-glass connection animation"
                                        font.pixelSize: 13
                                        font.weight: Font.Medium
                                        color: theme.textPrimary
                                    }
                                    Text {
                                        text: "Single top-center frosted-glass water-ripple refraction synchronized to your display."
                                        font.pixelSize: 11
                                        color: theme.textSecondary
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }
                                ZenSwitch {
                                    theme: root.theme
                                    checked: root.chosenAnimations
                                    onToggled: function(v) { root.chosenAnimations = v }
                                }
                            }
                        }

                        // Identity confirmation footer
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 40
                            radius: theme.radiusSm
                            color: theme.surfaceElevated
                            border.width: 1
                            border.color: theme.borderSubtle

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                Text {
                                    text: "Local ECDSA P-256 identity"
                                    font.pixelSize: 11
                                    color: theme.textSecondary
                                }
                                Item { Layout.fillWidth: true }
                                Text {
                                    text: App.shortFingerprint
                                    font.family: "monospace"
                                    font.pixelSize: 11
                                    font.weight: Font.Medium
                                    color: theme.accent
                                }
                            }
                        }

                        Button {
                            id: startBtn
                            Accessible.role: Accessible.Button
                            Accessible.name: "Start Using ZenDrop"
                            Layout.fillWidth: true
                            implicitHeight: 42
                            text: "Start Using ZenDrop"
                            onClicked: App.completeOnboarding(root.chosenName, root.chosenAvatar, root.chosenDir, root.chosenDiscoverable, root.chosenAnimations, root.chosenBackground)
                            background: Rectangle {
                                radius: theme.radiusMd
                                color: parent.hovered ? Qt.lighter(theme.accent, 1.07) : theme.accent
                                border.width: parent.activeFocus ? 2 : 0
                                border.color: theme.textPrimary
                            }
                            contentItem: Text {
                                text: parent.text
                                font.pixelSize: 14
                                font.weight: Font.DemiBold
                                color: theme.onAccent
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }
            }
        }
    }
}
