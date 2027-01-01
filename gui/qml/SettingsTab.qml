import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    property string statusMessage: ""
    property bool statusIsError: false

    component SectionLabel: Txt {
        Layout.fillWidth: true
        Layout.topMargin: 6
        Layout.bottomMargin: 2
        mono: true
        size: 11
        color: Theme.dim
        font.bold: true
    }

    component Divider: Rectangle {
        Layout.fillWidth: true
        Layout.topMargin: 4
        Layout.bottomMargin: 4
        height: 1
        color: Theme.edge
        opacity: 0.6
    }

    component ConfigField: RowLayout {
        property string label: ""
        property string placeholder: ""
        property alias text: input.text
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.scaled(32)
        spacing: 12

        Txt {
            Layout.preferredWidth: Theme.scaled(215)
            Layout.alignment: Qt.AlignVCenter
            text: label
            color: Theme.dim
            size: 13
            elide: Text.ElideRight
        }

        TextField {
            id: input
            Layout.fillWidth: true
            Layout.fillHeight: true
            placeholderText: placeholder
            placeholderTextColor: Theme.dim
            color: Theme.text
            selectionColor: Theme.raised
            selectedTextColor: Theme.text
            selectByMouse: true
            verticalAlignment: TextInput.AlignVCenter
            leftPadding: 10
            rightPadding: 10
            topPadding: 0
            bottomPadding: 0
            font.family: Theme.monoFont
            font.pixelSize: Theme.scaled(13)
            background: Rectangle {
                color: input.activeFocus ? Theme.raised : Theme.background
                border.color: input.activeFocus ? Theme.text : Theme.edge
                border.width: 1
            }
        }
    }

    component ConfigToggle: RowLayout {
        property string label: ""
        property bool checked: false
        property string enabledLabel: "ON"
        property string disabledLabel: "OFF"
        Layout.fillWidth: true
        Layout.preferredHeight: Theme.scaled(32)
        spacing: 12

        Txt {
            Layout.preferredWidth: Theme.scaled(215)
            Layout.alignment: Qt.AlignVCenter
            text: label
            color: Theme.dim
            size: 13
            elide: Text.ElideRight
        }

        Rectangle {
            Layout.preferredWidth: Theme.scaled(136)
            Layout.fillHeight: true
            color: Theme.background
            border.color: Theme.edge
            border.width: 1

            RowLayout {
                anchors.fill: parent
                anchors.margins: 2
                spacing: 2

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: checked ? "#163524" : "transparent"
                    border.color: checked ? Theme.ok : "transparent"
                    border.width: 1
                    Txt {
                        anchors.centerIn: parent
                        mono: true
                        size: 12
                        font.bold: checked
                        color: checked ? Theme.ok : Theme.dim
                        text: enabledLabel
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: checked = true
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: !checked ? Theme.raised : "transparent"
                    border.color: !checked ? Theme.edge : "transparent"
                    border.width: 1
                    Txt {
                        anchors.centerIn: parent
                        mono: true
                        size: 12
                        font.bold: !checked
                        color: !checked ? Theme.text : Theme.dim
                        text: disabledLabel
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: checked = false
                    }
                }
            }
        }

        Item { Layout.fillWidth: true }
    }

    function syncFromController() {
        modeToggle.checked      = (dashboard.captureMode === "kernel_bypass")
        ifaceField.text         = dashboard.captureInterface
        bindField.text          = dashboard.udpBindAddress
        listenPortField.text    = String(dashboard.udpListenPort)
        cmdPortField.text       = String(dashboard.daqCommandPort)
        controlPortField.text   = String(dashboard.controlPort)
        controlToggle.checked   = dashboard.enableControlServer
        reuseToggle.checked     = dashboard.udpReuseAddress
        recvBufField.text       = String(dashboard.udpRecvBufferKb)
        sockTimeoutField.text   = String(dashboard.socketTimeoutMs)
        daqTimeoutField.text    = String(dashboard.daqTimeoutSeconds)
        autoProbeToggle.checked = dashboard.autoProbeEnabled
        probeIntervalField.text = String(dashboard.autoProbeIntervalSec)
        maxSlotsField.text      = String(dashboard.maxRegistrySlots)
        chanCountField.text     = String(dashboard.defaultChannelCount)
        persistToggle.checked   = dashboard.persistRegistry
        uiRefreshField.text     = String(dashboard.uiRefreshMs)
        graphRefreshField.text  = String(dashboard.graphRefreshMs)
    }

    Component.onCompleted: syncFromController()

    ScrollView {
        id: scrollView
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: scrollView.availableWidth
            spacing: 10

            Panel {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(Theme.scaled(112), topRow.implicitHeight + Theme.scaled(62))
                title: "Active Configuration"

                RowLayout {
                    id: topRow
                    anchors.fill: parent
                    spacing: 16

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Txt { mono: true; size: 12; color: Theme.dim; text: "FILE" }
                            Txt {
                                Layout.fillWidth: true
                                mono: true
                                size: 13
                                color: Theme.text
                                elide: Text.ElideMiddle
                                text: dashboard.configFilePath
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Rectangle {
                                width: 8; height: 8
                                Layout.alignment: Qt.AlignVCenter
                                color: dashboard.engineRunning ? Theme.ok : Theme.bad
                            }
                            Txt {
                                Layout.fillWidth: true
                                mono: true
                                size: 13
                                elide: Text.ElideRight
                                color: dashboard.engineRunning ? Theme.ok : Theme.bad
                                text: dashboard.engineRunning
                                    ? ("Running  ·  " + dashboard.transportLabel)
                                    : ("Stopped  ·  " + dashboard.startupError)
                            }
                        }
                    }

                    RowLayout {
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 8

                        Btn {
                            glyph: "refresh"
                            text: "Reload"
                            onClicked: {
                                root.syncFromController()
                                root.statusMessage = "Reloaded active configuration."
                                root.statusIsError = false
                            }
                        }

                        Btn {
                            glyph: "play"
                            text: "Save & Rebind"
                            onClicked: {
                                var ok = dashboard.applyConfig({
                                    captureMode:          modeToggle.checked ? "kernel_bypass" : "udp_socket",
                                    captureInterface:     ifaceField.text,
                                    udpBindAddress:       bindField.text,
                                    udpListenPort:        parseInt(listenPortField.text, 10) || 5000,
                                    daqCommandPort:       parseInt(cmdPortField.text, 10) || 0,
                                    controlPort:          parseInt(controlPortField.text, 10) || 19800,
                                    enableControlServer:  controlToggle.checked,
                                    udpReuseAddress:      reuseToggle.checked,
                                    udpRecvBufferKb:      parseInt(recvBufField.text, 10) || 8192,
                                    socketTimeoutMs:      parseInt(sockTimeoutField.text, 10) || 100,
                                    daqTimeoutSeconds:    parseInt(daqTimeoutField.text, 10) || 15,
                                    autoProbeEnabled:     autoProbeToggle.checked,
                                    autoProbeIntervalSec: parseInt(probeIntervalField.text, 10) || 15,
                                    maxRegistrySlots:     parseInt(maxSlotsField.text, 10) || 64,
                                    defaultChannelCount:  parseInt(chanCountField.text, 10) || 80,
                                    persistRegistry:      persistToggle.checked,
                                    uiRefreshMs:          parseInt(uiRefreshField.text, 10) || 250,
                                    graphRefreshMs:       parseInt(graphRefreshField.text, 10) || 66
                                })
                                root.statusIsError = !ok
                                root.statusMessage = ok
                                    ? ("Saved & rebound: " + dashboard.transportLabel)
                                    : dashboard.startupError
                                root.syncFromController()
                            }
                        }
                    }
                }
            }

            Rectangle {
                visible: root.statusMessage !== ""
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(36)
                color: root.statusIsError ? "#3a1215" : "#122b1d"
                border.color: root.statusIsError ? Theme.bad : Theme.ok
                border.width: 1

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    Txt {
                        Layout.fillWidth: true
                        mono: true
                        size: 13
                        elide: Text.ElideRight
                        color: root.statusIsError ? Theme.bad : Theme.ok
                        text: root.statusMessage
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                readonly property real syncedPanelHeight: Math.max(netCol.implicitHeight, regCol.implicitHeight) + Theme.scaled(72)

                Panel {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: parent.syncedPanelHeight
                    title: "Network & Transport"

                    ColumnLayout {
                        id: netCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        spacing: 8

                        SectionLabel { text: "CAPTURE" }
                        ConfigToggle { id: modeToggle;      label: "L2 raw bypass (AF_PACKET / Npcap)" }
                        ConfigField  { id: ifaceField;      label: "Capture interface";       placeholder: "auto" }
                        ConfigField  { id: bindField;       label: "UDP bind address";        placeholder: "0.0.0.0" }
                        ConfigField  { id: listenPortField; label: "UDP listen port";         placeholder: "5000" }
                        ConfigField  { id: cmdPortField;    label: "DAQ command port (0=src)"; placeholder: "5000" }

                        Divider {}
                        SectionLabel { text: "SOCKET & CONTROL" }
                        ConfigToggle { id: controlToggle;   label: "Local control server" }
                        ConfigField  { id: controlPortField; label: "Local control port";     placeholder: "19800" }
                        ConfigToggle { id: reuseToggle;     label: "SO_REUSEADDR" }
                        ConfigField  { id: recvBufField;    label: "Receive buffer (KB)";     placeholder: "8192" }
                        ConfigField  { id: sockTimeoutField; label: "Socket timeout (ms)";    placeholder: "100" }
                    }
                }

                Panel {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: parent.syncedPanelHeight
                    title: "DAQ Registry & UI"

                    ColumnLayout {
                        id: regCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        spacing: 8

                        SectionLabel { text: "REGISTRY & PROBING" }
                        ConfigField  { id: daqTimeoutField;    label: "DAQ timeout (s)";           placeholder: "15" }
                        ConfigToggle { id: autoProbeToggle;    label: "Auto-probe status" }
                        ConfigField  { id: probeIntervalField; label: "Auto-probe interval (s)";   placeholder: "15" }
                        ConfigField  { id: maxSlotsField;      label: "Max registry slots";        placeholder: "64" }
                        ConfigField  { id: chanCountField;     label: "Channels per DAQ (1..128)"; placeholder: "80" }
                        ConfigToggle { id: persistToggle;      label: "Persist registry to disk" }

                        Divider {}
                        SectionLabel { text: "INTERFACE REFRESH" }
                        ConfigField  { id: uiRefreshField;     label: "UI refresh interval (ms)";    placeholder: "250" }
                        ConfigField  { id: graphRefreshField;  label: "Graph refresh interval (ms)"; placeholder: "66" }
                    }
                }
            }
        }
    }
}
