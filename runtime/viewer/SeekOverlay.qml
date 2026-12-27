import QtQuick

// SeekOverlay — Single-window exact seek entry, progress/cancel panel and
// Bookmark status hooks (#58). Kept separate from SingleWindowView so the
// host's key handling and projection stay small.
Item {
    id: overlay

    anchors.fill: parent
    z: 20

    property var world: null
    property bool entryOpen: false
    property string entryError: ""

    signal closed()
    signal cancelRequested()

    function openSeek(prefill) {
        entryError = ""
        seekInput.text = prefill !== undefined ? String(prefill) : ""
        entryOpen = true
        seekInput.forceActiveFocus()
        seekInput.selectAll()
    }

    function closeSeekEntry() {
        if (!entryOpen)
            return
        entryOpen = false
        entryError = ""
        closed()
    }

    function applySeekEntry() {
        if (!world) {
            closeSeekEntry()
            return
        }
        if (world.seekFromText(seekInput.text)) {
            entryOpen = false
            entryError = ""
            closed()
        } else {
            entryError = "Enter an exact tick or elapsed seconds (e.g. 1200 or 30s)"
        }
    }

    // Seed-style entry for G: exact unsigned tick or elapsed seconds with s.
    Rectangle {
        id: seekEntryPanel
        objectName: "seekEntryPanel"
        visible: overlay.entryOpen
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(overlay.width - 32, 460)
        height: seekEntryColumn.implicitHeight + 16
        radius: 5
        color: "#ee0a1220"
        border.color: overlay.entryError.length > 0 ? "#ff8d8d" : "#2b4a6f"
        z: 21

        Column {
            id: seekEntryColumn
            anchors.centerIn: parent
            width: parent.width - 20
            spacing: 5

            Row {
                spacing: 8
                width: parent.width

                Text {
                    text: "Seek"
                    color: "#9fc2e8"
                    font.pixelSize: 12
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    width: parent.width - 46
                    height: 26
                    radius: 3
                    color: "#0a1524"
                    border.color: seekInput.activeFocus ? "#2f6ca8" : "#2b4a6f"

                    TextInput {
                        id: seekInput
                        objectName: "seekEntryInput"
                        anchors.fill: parent
                        anchors.margins: 4
                        color: "#d5e6ff"
                        font.pixelSize: 12
                        selectByMouse: true
                        onAccepted: overlay.applySeekEntry()
                        Keys.onEscapePressed: function(event) {
                            overlay.closeSeekEntry()
                            event.accepted = true
                        }
                    }
                }
            }

            Text {
                objectName: "seekEntryHint"
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: overlay.entryError.length > 0 ? "#ff8d8d" : "#5f7d9c"
                font.pixelSize: 11
                text: overlay.entryError.length > 0
                      ? overlay.entryError
                      : "Tick (e.g. 1200) or elapsed seconds (e.g. 30s) · Enter to seek · Esc to cancel"
            }
        }
    }

    // Visible while an exact seek is running; the previous Frame remains in
    // place underneath until the target is reached or cancelled.
    Rectangle {
        id: seekProgressPanel
        objectName: "seekProgressPanel"
        readonly property bool active: overlay.world !== null
                                        && overlay.world.seeking === true
        readonly property real progress: overlay.world !== null
                                         ? overlay.world.seekProgress : 0
        visible: active
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: 18
        width: Math.min(overlay.width - 32, 420)
        height: seekProgressColumn.implicitHeight + 18
        radius: 5
        color: "#ee0a1220"
        border.color: "#2b4a6f"
        z: 21

        Column {
            id: seekProgressColumn
            anchors.centerIn: parent
            width: parent.width - 20
            spacing: 7

            Text {
                objectName: "seekProgressText"
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                color: "#d5e6ff"
                font.pixelSize: 12
                text: "Seeking to tick "
                      + (overlay.world !== null ? overlay.world.seekTargetTick : 0)
                      + " · " + Math.round(seekProgressPanel.progress * 100) + "%"
            }

            Rectangle {
                width: parent.width
                height: 6
                radius: 3
                color: "#0a1524"
                border.color: "#1d3350"

                Rectangle {
                    width: parent.width * Math.max(0, Math.min(1, seekProgressPanel.progress))
                    height: parent.height
                    radius: 3
                    color: "#2f6ca8"
                }
            }

            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: "#5f7d9c"
                font.pixelSize: 11
                text: "Esc cancels and restores the previous Frame"
            }

            PanelButton {
                objectName: "seekCancelButton"
                width: 140
                height: 26
                anchors.horizontalCenter: parent.horizontalCenter
                label: "Cancel seek"
                onClicked: overlay.cancelRequested()
            }
        }
    }
}
