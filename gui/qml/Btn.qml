import QtQuick
import QtQuick.Controls

Button {
    id: button
    property string glyph: ""
    implicitHeight: Theme.scaled(38)
    leftPadding: 14; rightPadding: 14
    opacity: enabled ? 1 : 0.4
    contentItem: Row {
        spacing: 8
        MaterialIcon { name: button.glyph; anchors.verticalCenter: parent.verticalCenter }
        Txt { text: button.text; anchors.verticalCenter: parent.verticalCenter }
    }
    background: Rectangle {
        color: button.down ? Theme.edge : button.hovered ? "#222222" : Theme.raised
        border.color: button.visualFocus ? Theme.text : Theme.edge
    }
}
