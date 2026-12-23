import QtQuick

Item {
    id: control
    property bool checked: false
    required property var theme
    signal toggled(bool checked)

    implicitWidth: 42
    implicitHeight: 24
    width: implicitWidth
    height: implicitHeight

    Rectangle {
        id: track
        anchors.fill: parent
        radius: height / 2
        color: control.checked ? theme.accent : theme.surfaceElevated
        border.width: 1
        border.color: control.checked ? theme.accent : theme.border

        Behavior on color {
            enabled: !theme.reducedMotion
            ColorAnimation { duration: 140 }
        }

        Rectangle {
            id: thumb
            width: 18
            height: 18
            radius: 9
            y: (parent.height - height) / 2
            x: control.checked ? (parent.width - width - 3) : 3
            color: control.checked ? theme.onAccent : theme.textSecondary

            Behavior on x {
                enabled: !theme.reducedMotion
                NumberAnimation { duration: 150; easing.type: Easing.OutCubic }
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            control.checked = !control.checked
            control.toggled(control.checked)
        }
    }
}
