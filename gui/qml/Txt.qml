import QtQuick

Text {
    property bool mono: false
    property int size: 15
    color: Theme.text
    font.family: mono ? Theme.monoFont : Theme.uiFont
    font.pixelSize: Theme.scaled(size)
}
