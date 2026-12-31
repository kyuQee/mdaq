import QtQuick

Rectangle {
    id: panel
    property string title: ""
    property color mark: Theme.dim
    default property alias content: body.data

    color: Theme.panel
    border.color: Theme.edge
    border.width: 1

    Rectangle {
        width: 36; height: 2
        color: panel.mark
    }

    Txt {
        visible: panel.title !== ""
        x: 14; y: 10
        text: panel.title
        font.weight: Font.DemiBold
    }

    Item {
        id: body
        anchors.fill: parent
        anchors.margins: 12
        anchors.topMargin: panel.title !== "" ? Theme.scaled(30) + 12 : 12
    }
}
