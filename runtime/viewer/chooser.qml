import QtQuick

// Galactic Chaos Viewer — startup mode chooser (runtime/viewer/README.md).
//
// Opened when neither --single-window nor --layout selects a mode. Supplied
// seed, scene, density and quality values prefill the form; Survey is the
// default Single-window scene. Start hands the selected mode and run settings
// to ViewerLauncher (or emits launchRequested in a pure-QML test).
Window {
    id: win

    width: 560
    height: 500
    minimumWidth: 520
    minimumHeight: 460
    visible: true
    title: "Galactic Chaos Viewer"
    color: "#04070d"

    readonly property var defaults: ({
        mode: "arrangement",
        seed: "24301",
        scene: "survey",
        density: "1200",
        quality: 0
    })
    property var initialOptions: typeof viewerInitialOptions !== "undefined"
            && viewerInitialOptions !== null ? viewerInitialOptions : defaults
    readonly property var scenes: [
        "survey", "passage", "merger", "starburst", "starburst-poor"
    ]

    property alias seedText: seedInput.text
    property alias densityText: densityInput.text
    property string selectedMode: initialOptions.mode === "single-window"
            ? "single-window" : "arrangement"
    property string selectedScene: initialOptions.scene !== undefined
            && scenes.indexOf(initialOptions.scene) >= 0
            ? initialOptions.scene : "survey"
    readonly property int quality: initialOptions.quality !== undefined
            ? initialOptions.quality : 0
    property string errorMessage: ""

    signal launchRequested(string mode, string seed, string scene, int density, int quality)

    // Decimal text up to the unsigned 64-bit maximum without converting
    // through a JavaScript number.
    function validSeed(text) {
        if (!/^[0-9]+$/.test(text))
            return false
        var digits = text.replace(/^0+(?=[0-9])/, "")
        if (digits.length > 20)
            return false
        return digits.length < 20 || digits <= "18446744073709551615"
    }

    function start() {
        errorMessage = ""
        var seed = String(seedInput.text).trim()
        if (!validSeed(seed)) {
            errorMessage = "Enter a decimal seed (0-18446744073709551615)"
            return false
        }
        var densityText = String(densityInput.text).trim()
        if (!/^[0-9]+$/.test(densityText)) {
            errorMessage = "Enter a density from 0 to 1200"
            return false
        }
        var density = parseInt(densityText, 10)
        if (!isFinite(density) || density < 0 || density > 1200) {
            errorMessage = "Enter a density from 0 to 1200"
            return false
        }
        if (scenes.indexOf(selectedScene) < 0) {
            errorMessage = "Choose a valid prototype scene"
            return false
        }
        if (density === 0 && selectedScene !== "survey") {
            errorMessage = "Density 0 is only available for the survey scene"
            return false
        }
        if (selectedMode !== "arrangement" && selectedMode !== "single-window") {
            errorMessage = "Choose Arrangement or Single-window mode"
            return false
        }

        var launcher = typeof viewerLauncher !== "undefined" ? viewerLauncher : null
        if (launcher) {
            var error = launcher.launch(selectedMode, seed, selectedScene,
                                        density, quality)
            if (error && error.length > 0) {
                errorMessage = "" + error
                return false
            }
            return true
        }
        launchRequested(selectedMode, seed, selectedScene, density, quality)
        return true
    }

    Rectangle {
        anchors.fill: parent
        color: "#04070d"

        Column {
            anchors.fill: parent
            anchors.margins: 22
            spacing: 10

            Text {
                text: "Galactic Chaos Viewer"
                color: "#9fc2e8"
                font.pixelSize: 18
                font.bold: true
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#5f7d9c"
                font.pixelSize: 12
                text: "Choose a mode for this session. The Viewer launches once; "
                      + "the mode does not change while it runs."
            }

            Rectangle { width: parent.width; height: 1; color: "#1d3350" }

            Text { text: "Mode"; color: "#9fc2e8"; font.pixelSize: 12; font.bold: true }
            Row {
                spacing: 8
                PanelButton {
                    objectName: "chooserModeArrangement"
                    width: 150
                    label: "Arrangement"
                    border.color: win.selectedMode === "arrangement" ? "#ffd66b" : "#2b4a6f"
                    onClicked: win.selectedMode = "arrangement"
                }
                PanelButton {
                    objectName: "chooserModeSingleWindow"
                    width: 150
                    label: "Single-window"
                    border.color: win.selectedMode === "single-window" ? "#ffd66b" : "#2b4a6f"
                    onClicked: win.selectedMode = "single-window"
                }
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#5f7d9c"
                font.pixelSize: 11
                text: win.selectedMode === "single-window"
                      ? "One View of a running 1920×1080 World in one resizable window, "
                        + "paused at tick zero with playback controls."
                      : "Simulated Virtual outputs arranged like a multi-monitor desktop."
            }

            Rectangle { width: parent.width; height: 1; color: "#1d3350" }

            Text { text: "Run settings"; color: "#9fc2e8"; font.pixelSize: 12; font.bold: true }

            Row {
                spacing: 8
                width: parent.width
                Text {
                    width: 64
                    text: "Seed"
                    color: "#9fc2e8"
                    font.pixelSize: 12
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    width: 230
                    height: 26
                    radius: 3
                    color: "#0a1524"
                    border.color: seedInput.activeFocus ? "#2f6ca8" : "#2b4a6f"
                    TextInput {
                        id: seedInput
                        objectName: "chooserSeedInput"
                        anchors.fill: parent
                        anchors.margins: 4
                        color: "#d5e6ff"
                        font.pixelSize: 12
                        selectByMouse: true
                        text: win.initialOptions.seed !== undefined
                              ? String(win.initialOptions.seed) : "24301"
                        onAccepted: win.start()
                    }
                }
                Text {
                    text: "unsigned 64-bit decimal"
                    color: "#3d5a7f"
                    font.pixelSize: 10
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Row {
                spacing: 8
                width: parent.width
                Text {
                    width: 64
                    text: "Density"
                    color: "#9fc2e8"
                    font.pixelSize: 12
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    width: 110
                    height: 26
                    radius: 3
                    color: "#0a1524"
                    border.color: densityInput.activeFocus ? "#2f6ca8" : "#2b4a6f"
                    TextInput {
                        id: densityInput
                        objectName: "chooserDensityInput"
                        anchors.fill: parent
                        anchors.margins: 4
                        color: "#d5e6ff"
                        font.pixelSize: 12
                        selectByMouse: true
                        text: win.initialOptions.density !== undefined
                              ? String(win.initialOptions.density) : "1200"
                        onAccepted: win.start()
                    }
                }
                Text {
                    text: "0–1200; 1200 is the full baseline, 0 the standard configuration"
                    color: "#3d5a7f"
                    font.pixelSize: 10
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Text { text: "Scene"; color: "#9fc2e8"; font.pixelSize: 12; font.bold: true }
            Flow {
                width: parent.width
                spacing: 6
                PanelButton {
                    objectName: "chooserScene-survey"
                    width: 98
                    label: "Survey"
                    border.color: win.selectedScene === "survey" ? "#ffd66b" : "#2b4a6f"
                    onClicked: win.selectedScene = "survey"
                }
                PanelButton {
                    objectName: "chooserScene-passage"
                    width: 98
                    label: "Passage"
                    border.color: win.selectedScene === "passage" ? "#ffd66b" : "#2b4a6f"
                    onClicked: win.selectedScene = "passage"
                }
                PanelButton {
                    objectName: "chooserScene-merger"
                    width: 98
                    label: "Merger"
                    border.color: win.selectedScene === "merger" ? "#ffd66b" : "#2b4a6f"
                    onClicked: win.selectedScene = "merger"
                }
                PanelButton {
                    objectName: "chooserScene-starburst"
                    width: 98
                    label: "Starburst"
                    border.color: win.selectedScene === "starburst" ? "#ffd66b" : "#2b4a6f"
                    onClicked: win.selectedScene = "starburst"
                }
                PanelButton {
                    objectName: "chooserScene-starburst-poor"
                    width: 98
                    label: "Starburst poor"
                    border.color: win.selectedScene === "starburst-poor" ? "#ffd66b" : "#2b4a6f"
                    onClicked: win.selectedScene = "starburst-poor"
                }
            }
            Text {
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#5f7d9c"
                font.pixelSize: 11
                text: "Survey is the default Single-window scene and the opening "
                      + "Big Bang view."
            }

            Text {
                objectName: "chooserError"
                visible: win.errorMessage.length > 0
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#ff8d8d"
                font.pixelSize: 11
                text: win.errorMessage
            }

            Row {
                spacing: 8
                PanelButton {
                    objectName: "chooserStartButton"
                    width: 130
                    height: 32
                    label: "Start"
                    onClicked: win.start()
                }
                PanelButton {
                    objectName: "chooserQuitButton"
                    width: 90
                    height: 32
                    label: "Quit"
                    onClicked: Qt.quit()
                }
            }
        }
    }
}
