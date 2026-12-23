import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var theme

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
                text: "Pinned ECDSA P-256 SPKI fingerprints. Impersonation attempts with mismatched certificates are rejected automatically."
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
                        text: "Check 'Trust this device' when approving an incoming connection to pin its cryptographic identity."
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
                                Text {
                                    text: modelData.displayName
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                    color: theme.textPrimary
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
}
