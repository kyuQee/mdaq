import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    signal channelCellActivated(int slotId, int channelNumber)

    Panel {
        anchors.fill: parent
        title: "Channel matrix"
        Txt {
            anchors.centerIn: parent; visible: dashboard.activeDaqCount === 0
            horizontalAlignment: Text.AlignHCenter; color: Theme.dim; mono: true
            text: "Waiting for packets on " + dashboard.transportLabel
                + "\nEthernet FPGA: ensure link is UP (no MAC spoof needed in kernel bypass mode)"
                + "\nLocal simulator: python3 tools/sim_daq.py"
        }
        ListView {
            id: daqListView
            anchors.fill: parent; clip: true; spacing: 12
            model: dashboard.daqModel
            ScrollBar.vertical: ScrollBar {}
            delegate: Column {
                id: daqCard
                readonly property int daqSlotId: model.slotId
                readonly property var channelCells: model.channelCells
                width: daqListView.width - 12; spacing: 6
                Txt {
                    mono: true; textFormat: Text.StyledText
                    text: "<b>" + model.alias + "</b>&nbsp;&nbsp; " + model.ipAddress + "&nbsp;&nbsp; " + model.macAddress + "&nbsp;&nbsp; " + model.grainsPerSecond.toFixed(0) + " grains/s&nbsp;&nbsp; " + model.packetsReceived + " pkts&nbsp;&nbsp; <font color='#35c46a'>UP " + model.healthyChannelCount + "</font>&nbsp;&nbsp; <font color='#d99b26'>UNK " + model.unknownChannelCount + "</font>&nbsp;&nbsp; <font color='#e5484d'>DOWN " + model.downChannelCount + "</font>"
                }
                Grid {
                    id: channelGrid
                    width: parent.width; columns: 20; spacing: 2
                    Repeater {
                        model: daqCard.channelCells ? daqCard.channelCells.length : 0
                        delegate: Rectangle {
                            readonly property var channelCell: daqCard.channelCells[index]
                            readonly property int channelStatus: channelCell !== undefined ? channelCell.status : 0
                            readonly property bool isSelected: channelCell !== undefined && dashboard.selectedSlotId === daqCard.daqSlotId && dashboard.selectedChannelNumber === channelCell.channelNumber
                            width: (channelGrid.width - 38) / 20; height: Theme.scaled(44)
                            color: channelStatus === 0 ? "#4a1518" : (cellMouseArea.pressed ? Theme.edge : Theme.raised)
                            border.width: isSelected ? 2 : 0; border.color: Theme.text
                            Rectangle {
                                width: parent.width; height: 3
                                color: channelStatus === 2 ? Theme.ok : (channelStatus === 1 ? Theme.warn : Theme.bad)
                            }
                            Column {
                                anchors.centerIn: parent
                                Txt { anchors.horizontalCenter: parent.horizontalCenter; mono: true; font.bold: true; text: channelCell ? channelCell.channelNumber : "" }
                                Txt { anchors.horizontalCenter: parent.horizontalCenter; mono: true; size: 11; color: Theme.dim; text: channelCell ? (channelStatus === 0 ? "DOWN" : channelCell.latestCounter) : "" }
                            }
                            MouseArea {
                                id: cellMouseArea
                                anchors.fill: parent
                                onClicked: if (channelCell) root.channelCellActivated(daqCard.daqSlotId, channelCell.channelNumber)
                            }
                        }
                    }
                }
            }
        }
    }
}
