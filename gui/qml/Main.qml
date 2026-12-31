import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: mainWindow
    width: 1440; height: 900
    minimumWidth: 1100; minimumHeight: 700
    visible: true
    title: "mdaq — Channel-Wise Ethernet DAQ Dashboard"
    color: Theme.background
    property int selectedTabIndex: 0
    property real userZoom: 1.0
    readonly property var navigationTabs: [
        ["Matrix", "grid"],
        ["Graph", "chart"],
        ["Commands", "terminal"],
        ["Raw Feed", "stream"],
        ["Overview", "overview"],
        ["Settings", "settings"]
    ]

    onSelectedTabIndexChanged: dashboard.activeTab = selectedTabIndex
    Component.onCompleted: dashboard.activeTab = selectedTabIndex

    Binding { target: Theme; property: "scaleFactor"; value: mainWindow.userZoom * Math.max(1, Math.min(1.35, mainWindow.width / 1440)) }
    Shortcut { sequences: ["Ctrl+=", "Ctrl++"]; onActivated: mainWindow.userZoom = Math.min(1.5, mainWindow.userZoom + 0.1) }
    Shortcut { sequence: "Ctrl+-"; onActivated: mainWindow.userZoom = Math.max(0.8, mainWindow.userZoom - 0.1) }
    Shortcut { sequence: "Ctrl+0"; onActivated: mainWindow.userZoom = 1 }

    header: Rectangle {
        height: Theme.scaled(48); color: Theme.panel
        Row {
            height: parent.height
            Txt { text: "mdaq"; mono: true; size: 18; font.bold: true; leftPadding: 16; rightPadding: 24; anchors.verticalCenter: parent.verticalCenter }
            Repeater {
                model: mainWindow.navigationTabs
                delegate: Rectangle {
                    width: tabLabelRow.width + Theme.scaled(32); height: parent.height
                    color: mainWindow.selectedTabIndex === index ? Theme.raised : "transparent"
                    Row {
                        id: tabLabelRow
                        anchors.centerIn: parent; spacing: 8
                        MaterialIcon { name: modelData[1]; color: mainWindow.selectedTabIndex === index ? Theme.text : Theme.dim }
                        Txt { text: modelData[0]; color: mainWindow.selectedTabIndex === index ? Theme.text : Theme.dim }
                    }
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 2; color: Theme.text; visible: mainWindow.selectedTabIndex === index }
                    MouseArea { anchors.fill: parent; onClicked: mainWindow.selectedTabIndex = index }
                }
            }
        }
        Row {
            anchors.right: parent.right; anchors.rightMargin: 16; anchors.verticalCenter: parent.verticalCenter; spacing: 8
            Rectangle {
                width: 10; height: 10; anchors.verticalCenter: parent.verticalCenter
                color: !dashboard.engineRunning ? Theme.bad : (dashboard.kernelBypassActive ? Theme.ok : Theme.warn)
            }
            Txt { mono: true; text: dashboard.transportLabel }
        }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.edge }
    }
    footer: Rectangle {
        height: Theme.scaled(30); color: Theme.panel
        Txt {
            x: 16; anchors.verticalCenter: parent.verticalCenter; mono: true; size: 13; color: Theme.dim
            text: "DAQ " + dashboard.activeDaqCount + "/" + dashboard.maxRegistrySlots
                + "   |   UP " + dashboard.healthyChannelCount
                + "   UNK " + dashboard.unknownChannelCount
                + "   DOWN " + dashboard.downChannelCount
                + "   |   " + dashboard.totalPackets + " packets"
                + "   |   " + dashboard.aggregateGrainsPerSec.toFixed(0) + " grains/s"
                + "   |   Zoom Ctrl +/−"
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        Rectangle {
            visible: !dashboard.engineRunning
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.scaled(44)
            color: "#3a1215"
            border.color: Theme.bad
            border.width: 1
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 8
                spacing: 10
                Txt {
                    Layout.fillWidth: true
                    mono: true
                    color: Theme.text
                    elide: Text.ElideRight
                    text: dashboard.startupError !== "" ? dashboard.startupError : ("Failed to bind: " + dashboard.transportLabel)
                }
                Btn {
                    glyph: "settings"
                    text: "Fix in Settings"
                    onClicked: mainWindow.selectedTabIndex = 5
                }
            }
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: mainWindow.selectedTabIndex
            MatrixTab { onChannelCellActivated: function(slotId, channelNumber) { dashboard.selectChannel(slotId, channelNumber); mainWindow.selectedTabIndex = 1 } }
            TelemetryTab {}
            CommandCenterTab {}
            RawFeedTab {}
            OverviewTab {}
            SettingsTab {}
        }
    }
}
