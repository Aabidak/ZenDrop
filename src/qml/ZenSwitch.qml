import QtQuick

Item {
    id: control
    property bool checked: false
    property string accessibleLabel: "Toggle switch"
    required property var theme
    signal toggled(bool checked)

    implicitWidth: 42
    implicitHeight: 24
    width: implicitWidth
    height: implicitHeight
    activeFocusOnTab: true

    Accessible.role: Accessible.CheckBox
    Accessible.name: control.accessibleLabel
    Accessible.checkable: true
    Accessible.checked: control.checked

    Keys.onSpacePressed: {
        control.checked = !control.checked
        control.toggled(control.checked)
    }
    Keys.onReturnPressed: {
        control.checked = !control.checked
        control.toggled(control.checked)
    }

    Rectangle {
        id: track
        anchors.fill: parent
        radius: height / 2
        color: control.checked
               ? (control.theme ? control.theme.accent : "#38bdf8")
               : (control.theme ? control.theme.surfaceElevated : "#172432")
        border.width: control.activeFocus ? 1.5 : 1
        border.color: (control.checked || control.activeFocus)
                      ? (control.theme ? control.theme.accent : "#38bdf8")
                      : (control.theme ? control.theme.border : "#233446")

        Behavior on color {
            enabled: control.theme ? !control.theme.reducedMotion : false
            ColorAnimation { duration: 140 }
        }

        Rectangle {
            id: thumb
            width: 18
            height: 18
            radius: 9
            y: (parent.height - height) / 2
            x: control.checked ? (parent.width - width - 3) : 3
            color: control.checked
                   ? (control.theme ? control.theme.onAccent : "#07111a")
                   : (control.theme ? control.theme.textSecondary : "#8aa2b6")

            Behavior on x {
                enabled: control.theme ? !control.theme.reducedMotion : false
                NumberAnimation { duration: 150; easing.type: Easing.OutCubic }
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            control.forceActiveFocus()
            control.checked = !control.checked
            control.toggled(control.checked)
        }
    }
}
