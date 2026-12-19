import QtQuick

// PanelButton — the viewer's flat tool button (plain QtQuick; the viewer
// deliberately depends on nothing beyond qtdeclarative so its offscreen smoke
// test runs on Plasma-free hosts).
Rectangle {
    id: button

    property string label: ""
    signal clicked()

    width: parent ? parent.width : 200
    height: 26
    radius: 4
    color: area.containsMouse ? "#1c3350" : "#12233a"
    border.color: "#2b4a6f"
    opacity: enabled ? 1.0 : 0.35

    Text {
        anchors.centerIn: parent
        text: button.label
        color: "#d5e6ff"
        font.pixelSize: 12
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: button.clicked()
    }
}
