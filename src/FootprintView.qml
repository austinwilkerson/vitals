import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: root

    required property int baseFontSize
    required property string monoFamily
    required property var fmtFn

    readonly property bool searchFocused: fpSearch.activeFocus

    component SubPill: Button {
        id: sp
        property bool active: false
        focusPolicy: Qt.NoFocus
        Material.roundedScale: theme.radius
        implicitHeight: 30
        leftPadding: 12
        rightPadding: 12
        background: Rectangle {
            radius: Math.min(5, theme.radius)
            color: sp.active ? theme.accent : (sp.hovered ? theme.colors.selection : theme.cardBackground)
            border.color: sp.active ? theme.accent : theme.bezelBorder
            border.width: 1
        }
        contentItem: Label {
            text: sp.text
            font.pixelSize: Math.max(10, root.baseFontSize - 1)
            font.bold: sp.active
            color: sp.active ? theme.accentForeground : theme.foreground
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            SubPill { text: qsTr("Disk Treemap"); active: backend.footprintTab === "treemap"; onClicked: backend.setFootprintTab("treemap") }
            SubPill { text: qsTr("Storage Health"); active: backend.footprintTab === "storage"; onClicked: backend.setFootprintTab("storage") }
            SubPill { text: qsTr("Connections"); active: backend.footprintTab === "connections"; onClicked: backend.setFootprintTab("connections") }
            SubPill { text: qsTr("Packages"); active: backend.footprintTab === "packages"; onClicked: backend.setFootprintTab("packages") }

            TextField {
                id: fpSearch
                visible: backend.footprintTab === "connections" || backend.footprintTab === "packages"
                Layout.fillWidth: true
                implicitHeight: 32
                topPadding: 5
                bottomPadding: 5
                placeholderText: qsTr("Filter...")
                Material.roundedScale: theme.radius
                text: backend.footprintSearch
                onTextChanged: backend.setFootprintSearch(text)
                Keys.onEscapePressed: fpSearch.focus = false
            }

            Item { Layout.fillWidth: true; visible: !fpSearch.visible }

            SubPill {
                text: qsTr("Refresh")
                onClicked: backend.refreshFootprint()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: theme.cardBackground
            border.color: theme.bezelBorder
            border.width: 1
            radius: theme.radius

            // Tab 1: Interactive Disk Space Treemap
            ColumnLayout {
                visible: backend.footprintTab === "treemap"
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    SubPill { text: qsTr("Up"); onClicked: backend.treemapNavigateUp() }
                    Label {
                        Layout.fillWidth: true
                        text: (backend.treemap.rootPath || "") + "  ·  "
                              + root.fmtFn(backend.treemap.totalGb || 0, 2) + " GiB"
                              + (backend.treemap.truncated ? " (" + qsTr("partial scan") + ")" : "")
                        font.family: root.monoFamily
                        elide: Text.ElideMiddle
                    }
                    Label {
                        visible: backend.treemapBusy
                        text: qsTr("Scanning...")
                        color: theme.accent
                        font.bold: true
                    }
                }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 4
                    model: backend.treemap.children || []
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: 36
                        radius: Math.min(4, theme.radius)
                        color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04)
                        border.color: theme.bezelBorder
                        border.width: 1

                        Rectangle {
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: parent.width * Math.max(0.01, Math.min(1.0, (modelData.sharePct || 0) / 100.0))
                            radius: parent.radius
                            color: modelData.isDir
                                   ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.22)
                                   : Qt.rgba(theme.colors.cyan.r, theme.colors.cyan.g, theme.colors.cyan.b, 0.18)
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            Label {
                                Layout.fillWidth: true
                                text: (modelData.isDir ? "▸ " : "  ") + (modelData.name || "")
                                font.bold: modelData.isDir
                                font.family: root.monoFamily
                                elide: Text.ElideRight
                            }
                            Label {
                                text: (modelData.sizeMb >= 1024
                                       ? root.fmtFn(modelData.sizeMb / 1024.0, 2) + " GiB"
                                       : root.fmtFn(modelData.sizeMb || 0, 1) + " MiB")
                                      + "  (" + root.fmtFn(modelData.sharePct || 0, 1) + "%)"
                                font.family: root.monoFamily
                                color: theme.accent
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            enabled: modelData.isDir
                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onClicked: backend.scanTreemapPath(modelData.path)
                        }
                    }
                }
            }

            // Tab 2: Storage Health / SMART
            ListView {
                visible: backend.footprintTab === "storage"
                anchors.fill: parent
                anchors.margins: 12
                clip: true
                spacing: 6
                model: backend.storageHealth
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    height: 60
                    radius: Math.min(4, theme.radius)
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.05)
                    border.color: theme.bezelBorder
                    border.width: 1
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 12
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label { text: "/dev/" + modelData.device + "  ·  " + modelData.model + " (" + modelData.kind + ")"; font.bold: true; elide: Text.ElideRight }
                            Label {
                                text: qsTr("%1 GiB · Scheduler: %2 · %3")
                                    .arg(root.fmtFn(modelData.sizeGib || 0, 0))
                                    .arg(modelData.scheduler || "-")
                                    .arg(modelData.smartDetail || "")
                                font.family: root.monoFamily
                                font.pixelSize: Math.max(10, root.baseFontSize - 2)
                                color: theme.colors.dark_foreground || theme.foreground
                                elide: Text.ElideRight
                            }
                        }
                        Label {
                            text: modelData.tempC >= 0 ? root.fmtFn(modelData.tempC, 0) + " °C" : ""
                            font.family: root.monoFamily
                            font.bold: true
                            color: theme.accent
                        }
                    }
                }
            }

            // Tab 3: Network Connections
            ListView {
                visible: backend.footprintTab === "connections"
                anchors.fill: parent
                anchors.margins: 12
                clip: true
                spacing: 3
                model: backend.networkConnections
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    height: 32
                    radius: Math.min(4, theme.radius)
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 8
                        Label { Layout.preferredWidth: 50; text: modelData.protocol; font.family: root.monoFamily; font.bold: true; color: theme.accent }
                        Label { Layout.preferredWidth: 190; text: modelData.localAddress + ":" + modelData.localPort; font.family: root.monoFamily; elide: Text.ElideRight }
                        Label { Layout.fillWidth: true; text: "→ " + modelData.remoteAddress + ":" + modelData.remotePort; font.family: root.monoFamily; color: theme.colors.dark_foreground || theme.foreground; elide: Text.ElideRight }
                        Label { Layout.preferredWidth: 100; text: modelData.state; font.family: root.monoFamily }
                        Label { Layout.preferredWidth: 140; text: modelData.processName ? (modelData.processName + " (" + modelData.pid + ")") : "-"; font.family: root.monoFamily; elide: Text.ElideRight }
                    }
                }
            }

            // Tab 4: Installed Packages (pacman / Flatpak)
            ListView {
                visible: backend.footprintTab === "packages"
                anchors.fill: parent
                anchors.margins: 12
                clip: true
                spacing: 3
                model: backend.packages
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    height: 36
                    radius: Math.min(4, theme.radius)
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.04)
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 10
                        Label { Layout.preferredWidth: 180; text: modelData.name; font.bold: true; font.family: root.monoFamily; elide: Text.ElideRight }
                        Label { Layout.preferredWidth: 70; text: modelData.source; font.family: root.monoFamily; color: theme.colors.cyan }
                        Label { Layout.fillWidth: true; text: modelData.description; color: theme.colors.dark_foreground || theme.foreground; elide: Text.ElideRight }
                        Label { Layout.preferredWidth: 100; horizontalAlignment: Text.AlignRight; text: root.fmtFn(modelData.sizeMb || 0, 1) + " MiB"; font.family: root.monoFamily; color: theme.accent }
                    }
                }
            }
        }
    }
}
