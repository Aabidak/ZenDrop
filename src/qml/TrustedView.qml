import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var theme

    property string renamingDeviceId: ""
    property string renamingOriginalName: ""
    property string renamingAliasValue: ""

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 16

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Text {
                text: "Trusted Devices"
                font.pixelSize: 22
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: "Pinned ECDSA P-256 SPKI fingerprints. Rename pinned peers, manage transfer consent, or revoke trust at any time."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }

        // Local fingerprint identity card
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 60
            radius: theme.radiusMd
            color: theme.surface
            border.width: 1
            border.color: theme.border

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 16
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Text {
                        text: "This Device (" + App.settings.deviceName + ")"
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        color: theme.textPrimary
                    }
                    Text {
                        text: "ID: " + App.deviceId
                        font.family: "monospace"
                        font.pixelSize: 11
                        color: theme.textSecondary
                    }
                }

                Rectangle {
                    radius: theme.radiusSm
                    color: theme.accentSoft
                    border.width: 1
                    border.color: theme.accentBorder
                    implicitWidth: fpText.implicitWidth + 18
                    implicitHeight: 28
                    Text {
                        id: fpText
                        anchors.centerIn: parent
                        text: App.shortFingerprint
                        font.family: "monospace"
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                        color: theme.accent
                    }
                }
            }
        }

        // Pinned devices list
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: theme.radiusMd
            color: theme.surface
            border.width: 1
            border.color: theme.border

            Item {
                anchors.fill: parent
                anchors.margins: 14

                ColumnLayout {
                    visible: App.trustedPeers.length === 0
                    anchors.centerIn: parent
                    spacing: 6
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: "No trusted devices pinned yet"
                        font.pixelSize: 15
                        font.weight: Font.Medium
                        color: theme.textPrimary
                    }
                    Text {
                        Layout.alignment: Qt.AlignHCenter
                        text: "Check 'Remember this device' when approving a connection or pair via QR to pin its cryptographic identity."
                        font.pixelSize: 12
                        color: theme.textSecondary
                    }
                }

                ListView {
                    visible: App.trustedPeers.length > 0
                    anchors.fill: parent
                    spacing: 8
                    clip: true
                    model: App.trustedPeers

                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 68
                        radius: theme.radiusSm
                        color: theme.surfaceElevated
                        border.width: 1
                        border.color: theme.borderSubtle

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            spacing: 12

                            Rectangle {
                                width: 38
                                height: 38
                                radius: 10
                                color: theme.accentSoft
                                Text {
                                    anchors.centerIn: parent
                                    text: theme.avatarGlyph(modelData.avatarId)
                                    font.pixelSize: 16
                                    font.weight: Font.Bold
                                    color: theme.avatarTint(modelData.avatarId)
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                RowLayout {
                                    spacing: 6
                                    Text {
                                        text: modelData.displayName
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                        color: theme.textPrimary
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        visible: (modelData.customAlias || "").length > 0 && modelData.customAlias !== modelData.rawDisplayName
                                        text: "(" + modelData.rawDisplayName + ")"
                                        font.pixelSize: 11
                                        color: theme.textMuted
                                    }
                                }
                                Text {
                                    text: modelData.shortFingerprint + " · Last seen " + modelData.lastSeenText
                                    font.family: "monospace"
                                    font.pixelSize: 11
                                    color: theme.textSecondary
                                }
                            }

                            RowLayout {
                                spacing: 6
                                Text {
                                    text: "Auto-accept files"
                                    font.pixelSize: 11
                                    color: theme.textSecondary
                                }
                                ZenSwitch {
                                    theme: root.theme
                                    checked: modelData.autoAccept
                                    onToggled: function(v) { App.setTrustedAutoAccept(modelData.deviceId, v) }
                                }
                            }

                            Button {
                                text: "Rename"
                                implicitHeight: 32
                                onClicked: {
                                    root.renamingDeviceId = modelData.deviceId
                                    root.renamingOriginalName = modelData.rawDisplayName || modelData.displayName
                                    root.renamingAliasValue = modelData.customAlias || modelData.displayName
                                    renameInput.text = root.renamingAliasValue
                                    renamePopup.open()
                                }
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: parent.hovered ? theme.accentSoft : theme.surface
                                    border.width: 1
                                    border.color: theme.border
                                }
                                contentItem: Text {
                                    text: parent.text
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                    color: theme.textPrimary
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }

                            Button {
                                text: "Revoke"
                                implicitHeight: 32
                                onClicked: App.revokeTrustedPeer(modelData.deviceId)
                                background: Rectangle {
                                    radius: theme.radiusSm
                                    color: parent.hovered ? theme.dangerSoft : theme.surface
                                    border.width: 1
                                    border.color: theme.border
                                }
                                contentItem: Text {
                                    text: parent.text
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                    color: theme.danger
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

    Popup {
        id: renamePopup
        anchors.centerIn: parent
        width: 396
        modal: true
        padding: 20
        background: Rectangle {
            radius: theme.radiusLg
            color: theme.surface
            border.width: 1
            border.color: theme.border
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 12

            Text {
                text: "Rename Trusted Device"
                font.pixelSize: 15
                font.weight: Font.DemiBold
                color: theme.textPrimary
            }
            Text {
                text: "Set a friendly local name for " + root.renamingOriginalName + ". Leave blank to restore its advertised device name."
                font.pixelSize: 12
                color: theme.textSecondary
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            TextField {
                id: renameInput
                Layout.fillWidth: true
                implicitHeight: 36
                placeholderText: root.renamingOriginalName
                placeholderTextColor: theme.textMuted
                color: theme.textPrimary
                maximumLength: 48
                onAccepted: {
                    App.renameTrustedPeer(root.renamingDeviceId, renameInput.text)
                    renamePopup.close()
                }
                background: Rectangle {
                    radius: theme.radiusSm
                    color: theme.surfaceElevated
                    border.width: 1
                    border.color: renameInput.activeFocus ? theme.accent : theme.border
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    text: "Reset default"
                    implicitHeight: 32
                    onClicked: {
                        App.renameTrustedPeer(root.renamingDeviceId, "")
                        renamePopup.close()
                    }
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 11; color: theme.textSecondary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: "Cancel"
                    implicitHeight: 32
                    onClicked: renamePopup.close()
                    background: Rectangle { radius: theme.radiusSm; color: theme.surfaceElevated; border.width: 1; border.color: theme.border }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; color: theme.textPrimary; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
                Button {
                    text: "Save Name"
                    implicitHeight: 32
                    onClicked: {
                        App.renameTrustedPeer(root.renamingDeviceId, renameInput.text)
                        renamePopup.close()
                    }
                    background: Rectangle { radius: theme.radiusSm; color: theme.accent }
                    contentItem: Text { text: parent.text; font.pixelSize: 12; font.weight: Font.DemiBold; color: theme.onAccent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
        }
    }
}
