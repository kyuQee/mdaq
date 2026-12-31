import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    property var selectedPacketId: -1
    property string decodedText: "Select a packet row to view protocol dissection."
    property string hexText: "Select a packet row to inspect raw bytes."

    function inspectPacket(packetId) {
        selectedPacketId = packetId
        decodedText = dashboard.packetFeedModel.formatDecodedFrames(packetId)
        hexText = dashboard.packetFeedModel.formatHexDump(packetId)
    }

    ColumnLayout {
        anchors.fill: parent; spacing: 10

        Panel {
            Layout.fillWidth: true; Layout.preferredHeight: Theme.scaled(56)
            RowLayout {
                anchors.fill: parent; spacing: 8
                Btn {
                    glyph: dashboard.capturePaused ? "play" : "stop"
                    text: dashboard.capturePaused ? "Resume" : "Pause"
                    onClicked: dashboard.capturePaused = !dashboard.capturePaused
                }
                Btn {
                    glyph: "refresh"
                    text: "Clear"
                    onClicked: {
                        dashboard.clearPacketCapture()
                        root.selectedPacketId = -1
                        root.decodedText = "Capture cleared."
                        root.hexText = "Capture cleared."
                    }
                }
                Btn {
                    text: dashboard.packetFeedModel.directionFilter === 0 ? "Dir: ALL"
                        : dashboard.packetFeedModel.directionFilter === 1 ? "Dir: RX" : "Dir: TX"
                    onClicked: dashboard.packetFeedModel.directionFilter = (dashboard.packetFeedModel.directionFilter + 1) % 3
                }
                Btn {
                    text: dashboard.packetFeedModel.errorsOnly ? "Errors: ONLY" : "Errors: All"
                    onClicked: dashboard.packetFeedModel.errorsOnly = !dashboard.packetFeedModel.errorsOnly
                }
                TextField {
                    id: filterInput
                    Layout.preferredWidth: Theme.scaled(230)
                    Layout.fillHeight: true
                    placeholderText: "Filter IP, DAQ, seq, 0x0, 0x1, 0x8..."
                    color: Theme.text
                    placeholderTextColor: Theme.dim
                    font.family: Theme.monoFont
                    background: Rectangle {
                        color: Theme.background
                        border.color: filterInput.activeFocus ? Theme.text : Theme.edge
                        border.width: 1
                    }
                    onTextChanged: dashboard.packetFeedModel.searchFilter = text
                }
                Item { Layout.fillWidth: true }
                Txt {
                    mono: true; color: Theme.dim
                    text: "Captured: " + dashboard.totalCapturedPackets
                        + "   Showing: " + dashboard.packetFeedModel.displayedCount + " / 300"
                        + (dashboard.capturePaused ? "  [PAUSED]" : "  [LIVE]")
                }
            }
        }

        Panel {
            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 3
            title: "Raw Packet Stream (newest first, fixed 1024-pkt ring buffer)"

            component HeaderRow: Row {
                property real rowWidth: 100
                Repeater {
                    model: ["#", "Time", "Dir", "DAQ", "Peer IP:Port", "Seq", "Len", "Protocol Summary"]
                    delegate: Txt {
                        width: rowWidth * [0.07, 0.11, 0.05, 0.08, 0.16, 0.07, 0.06, 0.40][index]
                        mono: true; color: Theme.dim; elide: Text.ElideRight; text: modelData
                    }
                }
            }

            HeaderRow { id: headerRow; rowWidth: parent.width }
            Rectangle { y: headerRow.height + 5; width: parent.width; height: 1; color: Theme.edge }

            ListView {
                id: packetListView
                anchors.fill: parent
                anchors.topMargin: headerRow.height + 10
                clip: true
                reuseItems: true
                cacheBuffer: 120
                model: dashboard.packetFeedModel
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                delegate: Rectangle {
                    required property var model
                    width: ListView.view.width
                    height: Theme.scaled(25)
                    readonly property bool isSelected: model.packetId === root.selectedPacketId
                    color: isSelected ? Theme.raised
                         : model.hasError ? "#331111"
                         : (model.index % 2 === 0 ? "transparent" : "#0e0e0e")

                    Row {
                        anchors.fill: parent
                        anchors.verticalCenter: parent.verticalCenter
                        Txt { width: parent.width * 0.07; mono: true; elide: Text.ElideRight; text: model.packetId; color: Theme.dim }
                        Txt { width: parent.width * 0.11; mono: true; elide: Text.ElideRight; text: model.timestamp }
                        Txt {
                            width: parent.width * 0.05; mono: true; font.bold: true
                            text: model.direction
                            color: model.direction === "TX" ? "#58a6ff" : Theme.ok
                        }
                        Txt { width: parent.width * 0.08; mono: true; elide: Text.ElideRight; text: model.daqLabel }
                        Txt { width: parent.width * 0.16; mono: true; elide: Text.ElideRight; text: model.peerEndpoint }
                        Txt { width: parent.width * 0.07; mono: true; elide: Text.ElideRight; text: model.sequenceNumber }
                        Txt { width: parent.width * 0.06; mono: true; elide: Text.ElideRight; text: model.byteLength }
                        Txt {
                            width: parent.width * 0.40; mono: true; elide: Text.ElideRight
                            text: model.summary
                            color: model.hasError ? Theme.bad : Theme.text
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.inspectPacket(model.packetId)
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 2; spacing: 10

            Panel {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 1
                title: "Decoded Frames (FPGA Wire Protocol)"
                ScrollView {
                    anchors.fill: parent; clip: true
                    TextArea {
                        readOnly: true
                        selectByMouse: true
                        font.family: Theme.monoFont
                        font.pixelSize: Theme.scaled(12)
                        color: Theme.text
                        background: Rectangle { color: Theme.background }
                        text: root.decodedText
                    }
                }
            }

            Panel {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredWidth: 1
                title: "Raw Hex + ASCII Dump"
                ScrollView {
                    anchors.fill: parent; clip: true
                    TextArea {
                        readOnly: true
                        selectByMouse: true
                        font.family: Theme.monoFont
                        font.pixelSize: Theme.scaled(12)
                        color: Theme.text
                        background: Rectangle { color: Theme.background }
                        text: root.hexText
                    }
                }
            }
        }
    }
}
