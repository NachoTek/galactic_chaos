import QtQuick
import "../../package/contents/ui/components"

// Galactic Chaos Viewer — one window, one virtual desktop (see
// runtime/viewer/README.md).
//
// The arrangement canvas places Virtual outputs KScreen-style: drag to move
// (the viewer window shows the live snapping), edges snap flush, overlaps are
// resolved by sliding, gaps stay real World space. Every output hosts the
// SHIPPED ComposedRenderer for its half-open view — the same components the
// wallpaper containment loads. Fit-all is the default scale; wheel zooms
// around the cursor, dragging empty space pans, and "1:1" focuses the
// selected output at real size.
//
// The in-process engine arrives as the `viewerWorld` context property
// (main.cpp). The typeof guard keeps the offscreen smoke test working without
// the C++ engine: world:null means placeholder path, zero outputs, no
// fallback to a World origin.
Window {
    id: win

    width: 1280
    height: 800
    minimumWidth: 1000
    minimumHeight: 640
    // QQmlApplicationEngine does NOT auto-show root windows — without this
    // the viewer runs happily but invisibly (found the hard way).
    visible: true
    title: "Galactic Chaos Viewer"
    color: "#04070d"

    readonly property var world: typeof viewerWorld !== "undefined" ? viewerWorld : null
    readonly property var outputs: world ? world.outputs : []
    readonly property var selected: findSelected()
    property string selectedId: ""
    property bool showBadges: true
    property string layoutError: ""

    // Viewport state: world px -> canvas px. Content coordinates ARE World
    // coordinates (fixed origin at 0,0): a tile's anchor is its own World
    // position, never the union's corner — otherwise the instant a drag
    // extends the union, the origin shifts and every OTHER tile slides on
    // screen (the dragged one even freezes or races at double speed). The
    // union's corner is compensated exactly once, inside fitAll()/1:1, when
    // the viewport is deliberately re-centered.
    property real zoom: 0.2
    property real panX: 40
    property real panY: 40
    // Refit on structural changes until the user takes over the viewport.
    property bool autoFit: true

    // Union bounding rectangle of the Arrangement (gaps preserved), falling
    // back to a nominal full-HD desktop while empty.
    readonly property var bounds: {
        var minX = 0, minY = 0, maxX = 1920, maxY = 1080
        for (var i = 0; i < outputs.length; ++i) {
            var o = outputs[i]
            if (i === 0) {
                minX = o.x; minY = o.y
                maxX = o.x + o.width; maxY = o.y + o.height
            } else {
                minX = Math.min(minX, o.x); minY = Math.min(minY, o.y)
                maxX = Math.max(maxX, o.x + o.width); maxY = Math.max(maxY, o.y + o.height)
            }
        }
        return { minX: minX, minY: minY, maxX: maxX, maxY: maxY }
    }

    function findSelected() {
        for (var i = 0; i < outputs.length; ++i)
            if (outputs[i].id === selectedId)
                return outputs[i]
        return null
    }

    function fitAll() {
        // Width/height handlers fire during component creation, before the
        // bounds binding has been evaluated — skip until then.
        if (!bounds)
            return
        var bw = bounds.maxX - bounds.minX
        var bh = bounds.maxY - bounds.minY
        var availW = canvas.width - 80
        var availH = canvas.height - 80
        if (bw <= 0 || bh <= 0 || availW <= 0 || availH <= 0)
            return
        zoom = Math.min(availW / bw, availH / bh)
        // Center the union's bounding box: shift by its corner, because
        // content coordinates are World coordinates.
        panX = (canvas.width - bw * zoom) / 2 - bounds.minX * zoom
        panY = (canvas.height - bh * zoom) / 2 - bounds.minY * zoom
        autoFit = true
        fittedCount = outputs.length
    }

    function applyZoom(factor, mx, my) {
        var nz = Math.max(0.03, Math.min(4.0, zoom * factor))
        panX = mx - (mx - panX) * (nz / zoom)
        panY = my - (my - panY) * (nz / zoom)
        zoom = nz
        autoFit = false
    }

    function focus1to1(o) {
        autoFit = false
        zoom = 1
        panX = canvas.width / 2 - (o.x + o.width / 2) * zoom
        panY = canvas.height / 2 - (o.y + o.height / 2) * zoom
    }

    function presetOutput(x, y) {
        // setOutputs() uniquifies ids and resolves overlaps defensively.
        return { id: "", x: x, y: y, width: 1920, height: 1080, dpr: 1.0 }
    }

    function applyPreset(kind) {
        if (!world)
            return
        var list = []
        if (kind === "2up") {
            list = [presetOutput(0, 0), presetOutput(1920, 0)]
        } else if (kind === "3up") {
            list = [presetOutput(0, 0), presetOutput(1920, 0), presetOutput(3840, 0)]
        } else if (kind === "2x2") {
            list = [presetOutput(0, 0), presetOutput(1920, 0),
                    presetOutput(0, 1080), presetOutput(1920, 1080)]
        }
        world.setOutputs(list)
        selectedId = ""
        fitAll() // a preset is structural even when the count is unchanged
    }

    // In-place mirror of world.outputs: dragging must mutate roles, not
    // destroy and recreate every output's Canvas surfaces at mouse rate.
    ListModel { id: arrangementModel }

    function modelIndexOf(id) {
        for (var i = 0; i < arrangementModel.count; ++i)
            if (arrangementModel.get(i).id === id)
                return i
        return -1
    }

    function syncModel() {
        var outs = outputs
        for (var i = 0; i < outs.length; ++i) {
            var o = outs[i]
            var idx = modelIndexOf(o.id)
            if (idx < 0) {
                arrangementModel.append({ id: o.id, x: o.x, y: o.y,
                                          width: o.width, height: o.height, dpr: o.dpr })
            } else {
                arrangementModel.setProperty(idx, "x", o.x)
                arrangementModel.setProperty(idx, "y", o.y)
                arrangementModel.setProperty(idx, "width", o.width)
                arrangementModel.setProperty(idx, "height", o.height)
                arrangementModel.setProperty(idx, "dpr", o.dpr)
            }
        }
        for (var j = arrangementModel.count - 1; j >= 0; --j) {
            var mid = arrangementModel.get(j).id
            var found = false
            for (var k = 0; k < outs.length; ++k)
                if (outs[k].id === mid) { found = true; break }
            if (!found)
                arrangementModel.remove(j)
        }
    }

    // Refit only on STRUCTURAL changes (add/remove/preset/layout-load).
    // Refitting on every drag tick re-fits the viewport under the user's
    // cursor, which reads as "the viewport scrolls around while I drag".
    property int fittedCount: -1
    onOutputsChanged: {
        syncModel()
        if (outputs.length !== fittedCount)
            fitAll()
    }

    onWidthChanged: if (autoFit) fitAll()
    onHeightChanged: if (autoFit) fitAll()
    Component.onCompleted: {
        syncModel()
        fitAll()
    }

    // ------------------------------------------------------------------ --
    // Left tool panel (plain QtQuick primitives only — no Controls — so the
    // viewer runs anywhere qtdeclarative runs).
    // ------------------------------------------------------------------ --
    Rectangle {
        id: panel
        width: 232
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        color: "#0a1220"

        Flickable {
            anchors.fill: parent
            contentHeight: panelColumn.height + 20
            clip: true
            interactive: contentHeight > height

            Column {
                id: panelColumn
                x: 10
                y: 10
                width: parent.width - 20
                spacing: 8

                Text {
                    text: "Galactic Chaos Viewer"
                    color: "#9fc2e8"
                    font.pixelSize: 13
                    font.bold: true
                }

                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: "#5f7d9c"
                    font.pixelSize: 11
                    text: {
                        if (!win.world)
                            return "engine absent (smoke mode)"
                        var base = win.outputs.length + " output(s)"
                        if (!win.world.ready)
                            return base + " · no world — placeholder"
                        return base + " · " + win.world.objects.length + " objects · tick "
                               + win.world.tick + " · seed " + win.world.seed
                    }
                }

                PanelButton {
                    label: "Add output"
                    enabled: win.world && win.outputs.length < 6
                    onClicked: if (win.world) win.world.addOutput()
                }

                Row {
                    width: parent.width
                    spacing: 6
                    PanelButton { width: (parent.width - 12) / 3; label: "2 across"; onClicked: win.applyPreset("2up") }
                    PanelButton { width: (parent.width - 12) / 3; label: "3 across"; onClicked: win.applyPreset("3up") }
                    PanelButton { width: (parent.width - 12) / 3; label: "2×2"; onClicked: win.applyPreset("2x2") }
                }

                Rectangle { width: parent.width; height: 1; color: "#1d3350" }

                // Badge toggle.
                Item {
                    width: parent.width
                    height: 20
                    Rectangle {
                        x: 0; y: 3
                        width: 14; height: 14; radius: 3
                        color: win.showBadges ? "#2f6ca8" : "#0a1524"
                        border.color: "#2b4a6f"
                        Text {
                            anchors.centerIn: parent
                            text: win.showBadges ? "✓" : ""
                            color: "#e8f2ff"
                            font.pixelSize: 11
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.showBadges = !win.showBadges
                    }
                    Text {
                        x: 22; y: 3
                        text: "Per-output badges"
                        color: "#d5e6ff"
                        font.pixelSize: 12
                    }
                }

                // Speed: same log mapping as package configGeneral.qml
                // (0.25x..60x), applied live to the in-process World with the
                // service's forward-only semantics.
                Text {
                    text: "Speed " + (win.world ? win.world.speed.toFixed(2) + "x" : "—")
                    color: "#9fc2e8"
                    font.pixelSize: 12
                }
                Item {
                    id: speedSlider
                    width: parent.width
                    height: 28
                    property bool syncing: false
                    property real position: 50
                    function clampSpeed(s) { return Math.max(0.25, Math.min(60, s)) }
                    function speedFromPosition(p) {
                        return Math.round(clampSpeed(0.25 * Math.pow(60 / 0.25, p / 100)) * 100) / 100
                    }
                    function positionFromSpeed(s) {
                        return 100 * Math.log(clampSpeed(s) / 0.25) / Math.log(60 / 0.25)
                    }
                    function applyFromMouse(mx) {
                        position = Math.max(0, Math.min(100, (mx - 7) / (width - 14) * 100))
                    }
                    onPositionChanged: {
                        if (syncing || !win.world)
                            return
                        syncing = true
                        win.world.speed = speedFromPosition(position)
                        syncing = false
                    }
                    Component.onCompleted: {
                        if (win.world) {
                            syncing = true
                            position = positionFromSpeed(win.world.speed)
                            syncing = false
                        }
                    }
                    Connections {
                        target: win.world
                        function onSpeedChanged() {
                            if (speedSlider.syncing)
                                return
                            speedSlider.syncing = true
                            speedSlider.position = speedSlider.positionFromSpeed(win.world.speed)
                            speedSlider.syncing = false
                        }
                    }
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width; height: 4; radius: 2
                        color: "#12233a"
                    }
                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: speedSlider.position / 100 * speedSlider.width
                        height: 4; radius: 2
                        color: "#2f6ca8"
                    }
                    Rectangle {
                        x: speedSlider.position / 100 * (speedSlider.width - 14)
                        y: (speedSlider.height - 14) / 2
                        width: 14; height: 14; radius: 7
                        color: "#d5e6ff"
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onPressed: function(mouse) { speedSlider.applyFromMouse(mouse.x) }
                        onPositionChanged: function(mouse) {
                            if (pressed)
                                speedSlider.applyFromMouse(mouse.x)
                        }
                    }
                }

                // Seed: regenerate the fresh-session World from any seed.
                Row {
                    spacing: 6
                    Text { text: "Seed"; color: "#9fc2e8"; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
                    Rectangle {
                        width: 90; height: 24; radius: 3
                        color: "#0a1524"
                        border.color: seedInput.activeFocus ? "#2f6ca8" : "#2b4a6f"
                        TextInput {
                            id: seedInput
                            anchors.fill: parent
                            anchors.margins: 4
                            color: "#d5e6ff"
                            font.pixelSize: 12
                            text: win.world ? String(win.world.seed) : ""
                        }
                    }
                    PanelButton { width: 64; label: "Apply"; onClicked: {
                        var s = parseInt(seedInput.text, 10)
                        if (isFinite(s) && s > 0 && win.world)
                            win.world.setSeed(s)
                    } }
                }

                Rectangle { width: parent.width; height: 1; color: "#1d3350" }

                // Selected output properties.
                Column {
                    width: parent.width
                    spacing: 8
                    visible: win.selected !== null

                    Text {
                        text: "Virtual " + (win.selected ? win.selected.id : "")
                        color: "#ffd66b"
                        font.pixelSize: 12
                        font.bold: true
                    }

                    Text { text: "Resolution"; color: "#5f7d9c"; font.pixelSize: 11 }
                    Row {
                        spacing: 6
                        width: parent.width
                        PanelButton {
                            width: (parent.width - 6) / 2
                            label: "1280×720"
                            border.color: win.selected && win.selected.width === 1280 ? "#ffd66b" : "#2b4a6f"
                            onClicked: if (win.selected) win.world.resizeOutput(win.selected.id, 1280, 720, win.selected.dpr)
                        }
                        PanelButton {
                            width: (parent.width - 6) / 2
                            label: "1920×1080"
                            border.color: win.selected && win.selected.width === 1920 && win.selected.height === 1080 ? "#ffd66b" : "#2b4a6f"
                            onClicked: if (win.selected) win.world.resizeOutput(win.selected.id, 1920, 1080, win.selected.dpr)
                        }
                    }
                    Row {
                        spacing: 6
                        width: parent.width
                        PanelButton {
                            width: (parent.width - 6) / 2
                            label: "2560×1440"
                            border.color: win.selected && win.selected.width === 2560 ? "#ffd66b" : "#2b4a6f"
                            onClicked: if (win.selected) win.world.resizeOutput(win.selected.id, 2560, 1440, win.selected.dpr)
                        }
                        PanelButton {
                            width: (parent.width - 6) / 2
                            label: "3840×2160"
                            border.color: win.selected && win.selected.width === 3840 ? "#ffd66b" : "#2b4a6f"
                            onClicked: if (win.selected) win.world.resizeOutput(win.selected.id, 3840, 2160, win.selected.dpr)
                        }
                    }

                    Row {
                        spacing: 6
                        width: parent.width
                        Text { text: "W"; color: "#5f7d9c"; font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                        Rectangle {
                            width: 56; height: 24; radius: 3
                            color: "#0a1524"
                            border.color: customW.activeFocus ? "#2f6ca8" : "#2b4a6f"
                            TextInput { id: customW; anchors.fill: parent; anchors.margins: 4; color: "#d5e6ff"; font.pixelSize: 12 }
                        }
                        Text { text: "H"; color: "#5f7d9c"; font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                        Rectangle {
                            width: 56; height: 24; radius: 3
                            color: "#0a1524"
                            border.color: customH.activeFocus ? "#2f6ca8" : "#2b4a6f"
                            TextInput { id: customH; anchors.fill: parent; anchors.margins: 4; color: "#d5e6ff"; font.pixelSize: 12 }
                        }
                        PanelButton { width: 64; label: "Custom"; onClicked: {
                            if (!win.selected) return
                            var w = parseInt(customW.text, 10)
                            var h = parseInt(customH.text, 10)
                            if (isFinite(w) && isFinite(h) && w > 0 && h > 0)
                                win.world.resizeOutput(win.selected.id, w, h, win.selected.dpr)
                        } }
                    }

                    // Orientation: a W/H swap of the resolution — never a
                    // rotation of rendered content (the core is axis-aligned
                    // and Plasma never rotates the wallpaper).
                    PanelButton {
                        width: parent.width
                        label: "Orientation: " + (win.selected && win.selected.width > win.selected.height ? "Landscape" : "Portrait") + " (toggle)"
                        onClicked: if (win.selected) win.world.resizeOutput(win.selected.id, win.selected.height, win.selected.width, win.selected.dpr)
                    }

                    Row {
                        spacing: 6
                        width: parent.width
                        Text { text: "DPR"; color: "#5f7d9c"; font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                        PanelButton {
                            width: 56
                            label: "1×"
                            border.color: win.selected && win.selected.dpr < 1.5 ? "#ffd66b" : "#2b4a6f"
                            onClicked: if (win.selected) win.world.resizeOutput(win.selected.id, win.selected.width, win.selected.height, 1)
                        }
                        PanelButton {
                            width: 56
                            label: "2×"
                            border.color: win.selected && win.selected.dpr >= 1.5 ? "#ffd66b" : "#2b4a6f"
                            onClicked: if (win.selected) win.world.resizeOutput(win.selected.id, win.selected.width, win.selected.height, 2)
                        }
                    }

                    PanelButton {
                        width: parent.width
                        label: "Remove output"
                        onClicked: {
                            if (win.world && win.selectedId !== "") {
                                win.world.removeOutput(win.selectedId)
                                win.selectedId = ""
                            }
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: "#1d3350"; visible: win.selected !== null }

                // Layout presets: saved under
                // ~/.local/state/galactic-chaos-viewer/layouts (ViewerWorld).
                Text { text: "Layouts"; color: "#9fc2e8"; font.pixelSize: 12; font.bold: true }
                Row {
                    spacing: 6
                    width: parent.width
                    Rectangle {
                        width: parent.width - 70; height: 24; radius: 3
                        color: "#0a1524"
                        border.color: layoutNameInput.activeFocus ? "#2f6ca8" : "#2b4a6f"
                        TextInput {
                            id: layoutNameInput
                            anchors.fill: parent
                            anchors.margins: 4
                            color: "#d5e6ff"
                            font.pixelSize: 12
                        }
                    }
                    PanelButton { width: 64; label: "Save"; onClicked: {
                        if (!win.world)
                            return
                        var path = win.world.saveLayout(layoutNameInput.text)
                        win.layoutError = path === "" ? "save failed (bad name?)" : ""
                        if (path !== "")
                            layoutNameInput.text = ""
                    } }
                }
                Repeater {
                    model: win.world ? win.world.layouts : []
                    PanelButton {
                        required property string modelData
                        width: panelColumn.width
                        label: modelData
                        onClicked: {
                            if (!win.world) return
                            win.layoutError = win.world.loadLayout(
                                win.world.layoutDir + "/" + modelData + ".json")
                            if (win.layoutError === "")
                                win.fitAll()
                        }
                    }
                }
                Text {
                    width: parent.width
                    visible: win.layoutError !== ""
                    wrapMode: Text.WordWrap
                    text: win.layoutError
                    color: "#ff8d8d"
                    font.pixelSize: 11
                }
                Text {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    text: "Layouts save to ~/.local/state/galactic-chaos-viewer/. The CLI accepts --layout <file> and --seed <n>."
                    color: "#3d5a7f"
                    font.pixelSize: 10
                }
            }
        }
    }

    // ------------------------------------------------------------------ --
    // Arrangement canvas.
    // ------------------------------------------------------------------ --
    Rectangle {
        id: canvas
        objectName: "arrangementCanvas"
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.left: panel.right
        anchors.right: parent.right
        // One step lighter than the Virtual output backdrop (#04070d) so the
        // simulated monitors read as distinct panels against the void.
        color: "#0d1b2e"

        MouseArea {
            id: canvasPad
            anchors.fill: parent
            // Left OR middle both pan here; middle must work over outputs too
            // (handled by VirtualOutput), so the canvas never blocks it.
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton
            property real lastX: 0
            property real lastY: 0

            onPressed: function(mouse) {
                lastX = mouse.x
                lastY = mouse.y
                if (mouse.button === Qt.LeftButton)
                    win.selectedId = ""
            }
            onPositionChanged: function(mouse) {
                if (!pressed)
                    return
                win.autoFit = false
                win.panX += mouse.x - lastX
                win.panY += mouse.y - lastY
                lastX = mouse.x
                lastY = mouse.y
            }
            onWheel: function(wheel) {
                wheel.accepted = true
                var factor = wheel.angleDelta.y > 0 ? 1.12 : 1.0 / 1.12
                win.applyZoom(factor, wheel.x, wheel.y)
            }
        }

        Item {
            id: content
            objectName: "arrangementContent"
            x: win.panX
            y: win.panY
            scale: win.zoom
            transformOrigin: Item.TopLeft

            Repeater {
                model: arrangementModel

                VirtualOutput {
                    // Anchored to its own World position — NOT to the union's
                    // corner (see the viewport-state comment above).
                    objectName: "outputTile"
                    x: model.x
                    y: model.y
                    width: model.width
                    height: model.height
                    outputId: model.id
                    viewX: model.x
                    viewY: model.y
                    outputDpr: model.dpr
                    world: win.world
                    selected: win.selectedId === model.id
                    badgesVisible: win.showBadges
                    viewZoom: win.zoom
                    z: win.selectedId === model.id ? 2 : 1

                    onSelectRequested: function(id) { win.selectedId = id }
                    onDragRequested: function(absWorldX, absWorldY) {
                        // Pass-through mid-drag: snapping is live, overlap
                        // resolution waits for the drop.
                        if (win.world)
                            win.world.dragOutput(model.id, absWorldX, absWorldY)
                    }
                    onDropRequested: function() {
                        if (win.world)
                            win.world.dropOutput(model.id)
                    }
                    onPanRequested: function(dxWorld, dyWorld) {
                        // Middle-drag over an output pans the viewport; the
                        // gesture deltas are world px, the viewport is canvas px.
                        win.autoFit = false
                        win.panX += dxWorld * win.zoom
                        win.panY += dyWorld * win.zoom
                    }
                }
            }
        }

        Row {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 12
            spacing: 8

            PanelButton { width: 64; label: "Fit"; onClicked: win.fitAll() }
            PanelButton {
                width: 64
                label: "1:1"
                onClicked: {
                    if (win.selected)
                        win.focus1to1(win.selected)
                    else
                        win.fitAll()
                }
            }
        }

        Text {
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: 12
            text: Math.round(win.zoom * 100) + "% · drag to pan · wheel to zoom"
            color: "#3d5a7f"
            font.pixelSize: 11
        }
    }
}
