import QtQuick
import "SingleWindowView.js" as ViewMath

// Single-window object inspector (Forgejo #61).
//
// Shown on demand with I. With the panel open, a left click in the View
// selects the nearest object. The panel reports the object's available
// position, velocity, mass and kind-specific state from ViewerWorld's object
// inspector. F follows the selected object with the camera while preserving
// zoom. When the object disappears the last known details stay visible, the
// object is marked gone and follow is released; a reused id in another Cycle
// never reattaches it.
Item {
    id: overlay

    objectName: "objectInspector"

    property var world: null
    property var viewHost: null
    property bool open: false
    property bool keyboardEnabled: true
    // A Bookmark recall preserves the current framing even while following;
    // the host suspends follow updates until the recall seek settles.
    property bool followSuspended: false

    readonly property var state: world && world.objectInspector ? world.objectInspector : null
    readonly property bool hasSelection: state ? state.hasSelection === true : false
    readonly property bool gone: state ? state.gone === true : false
    readonly property bool following: state ? state.following === true : false
    readonly property var details:
        hasSelection && state && state.details ? state.details : null
    readonly property bool shortcutsEnabled:
        keyboardEnabled && !(viewHost && viewHost.seedEntryOpen === true)

    function toggleOpen() {
        if (open) {
            close()
        } else {
            open = true
        }
    }

    function close() {
        if (!open && !hasSelection)
            return
        open = false
        if (world && world.clearInspectedObject)
            world.clearInspectedObject()
    }

    function toggleFollow() {
        if (!world || !world.toggleObjectFollow)
            return
        world.toggleObjectFollow()
    }

    // A left click in the View selects the nearest object in World space.
    // The tolerance is a constant screen-pixel reach converted through zoom.
    function handleViewClick(px, py) {
        if (!open || !world || !viewHost || !viewHost.world)
            return
        const zoom = viewHost.zoom
        if (!(zoom > 0))
            return
        const point = ViewMath.worldPoint(viewHost.centerX, viewHost.centerY, zoom,
                                          viewHost.width, viewHost.height, px, py)
        if (world.selectObjectAt)
            world.selectObjectAt(point.x, point.y, 12.0 / zoom)
    }

    // Keep the camera centred on the followed object; only the View centre
    // moves, never its zoom or the simulation timeline.
    function applyFollow() {
        if (!open || !viewHost || !world || followSuspended)
            return
        const current = world.objectInspector
        if (!current || !current.hasSelection || !current.following || current.gone
                || !current.details)
            return
        const x = current.details.x
        const y = current.details.y
        if (typeof x !== "number" || typeof y !== "number"
                || !isFinite(x) || !isFinite(y))
            return
        if (viewHost.stopResetAnimation)
            viewHost.stopResetAnimation()
        viewHost.centerX = x
        viewHost.centerY = y
    }

    function formatNumber(value) {
        if (typeof value !== "number" || !isFinite(value))
            return "—"
        const magnitude = Math.abs(value)
        if (magnitude >= 1000 || magnitude === 0)
            return value.toFixed(1)
        if (magnitude >= 10)
            return value.toFixed(2)
        return value.toFixed(3)
    }

    function formatPair(x, y) {
        return "(" + formatNumber(x) + ", " + formatNumber(y) + ")"
    }

    function stateText(d) {
        if (!d)
            return ""
        const lines = []
        if (d.kind === "star") {
            if (d.stellarClass && d.lifeStage) {
                lines.push(d.stellarClass + " · " + d.lifeStage)
                const luminosity = d.luminosity < 0.001
                    ? d.luminosity.toExponential(2) : formatNumber(d.luminosity)
                const radius = d.radius < 0.001
                    ? d.radius.toExponential(2) : formatNumber(d.radius)
                lines.push("Radius " + radius + " R☉ · Luminosity " + luminosity + " L☉")
                lines.push("Surface temperature " + Math.round(d.surfaceTemperature) + " K")
            }
            var age = "Age " + formatNumber(d.age) + " s"
            if (d.lifeExpectancy > 0)
                age += " / " + formatNumber(d.lifeExpectancy) + " s"
            lines.push(age)
            if (d.galaxyName)
                lines.push("Galaxy " + d.galaxyName)
            if (d.flung)
                lines.push("Flung")
            if (d.bornInStarburst)
                lines.push("Starburst-born")
        } else if (d.kind === "central") {
            if (d.centralType)
                lines.push("Type " + d.centralType)
            if (d.galaxyName)
                lines.push("Galaxy " + d.galaxyName)
            if (d.starCount !== undefined)
                lines.push(d.starCount + " Stars")
        } else if (d.kind === "blackhole") {
            lines.push("Age " + formatNumber(d.age) + " s")
            lines.push("Consumed " + d.consumedStars + " Stars, "
                       + d.consumedGalaxies + " Galaxies")
            if (d.dissipating)
                lines.push("Dissipating")
            else if (d.shrinking)
                lines.push("Shrinking")
        } else if (d.kind === "nebula") {
            lines.push("Dust " + formatNumber(d.dust) + " / "
                       + formatNumber(d.initialDust))
            if (d.galaxySeeded)
                lines.push("Seeded Galaxy")
            if (d.starburstActive)
                lines.push("Starburst")
        } else if (d.kind === "supernova-remnant") {
            lines.push("Age " + formatNumber(d.age) + " / "
                       + formatNumber(d.lifetime) + " s")
        } else if (d.kind === "debris") {
            lines.push("Age " + formatNumber(d.age) + " / "
                       + formatNumber(d.lifetime) + " s")
            if (d.sourceId)
                lines.push("Stripped from #" + d.sourceId)
        } else if (d.kind === "galaxy") {
            if (d.centralType)
                lines.push("Type " + d.centralType)
            if (d.galaxyName)
                lines.push("Galaxy " + d.galaxyName)
            if (d.starCount !== undefined)
                lines.push(d.starCount + " Stars")
        }
        return lines.join(" · ")
    }

    Connections {
        target: overlay.world
        function onInspectorChanged() {
            overlay.applyFollow()
        }
    }

    Shortcut {
        sequence: "I"
        enabled: overlay.shortcutsEnabled
        onActivated: overlay.toggleOpen()
    }

    Shortcut {
        sequence: "F"
        enabled: overlay.shortcutsEnabled && overlay.open && overlay.hasSelection
                 && !overlay.gone
        onActivated: overlay.toggleFollow()
    }

    Rectangle {
        id: panel
        objectName: "objectInspectorPanel"
        visible: overlay.open
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 12
        width: Math.min(Math.max(220, overlay.width - 24), 300)
        height: column.implicitHeight + 16
        radius: 4
        color: "#e604070d"
        border.color: overlay.gone ? "#8a4a4a" : "#1d3350"
        z: 15

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onPressed: function(mouse) { mouse.accepted = true }
        }

        Column {
            id: column
            x: 10
            y: 8
            width: parent.width - 20
            spacing: 4

            Text {
                objectName: "objectInspectorTitle"
                text: "Object inspector"
                color: "#9fc2e8"
                font.pixelSize: 12
                font.bold: true
            }

            Text {
                objectName: "objectInspectorHint"
                visible: !overlay.hasSelection
                width: parent.width
                wrapMode: Text.WordWrap
                color: "#6f8eae"
                font.pixelSize: 11
                text: "Click an object to inspect · I close"
            }

            Column {
                visible: overlay.hasSelection
                width: parent.width
                spacing: 3

                Text {
                    objectName: "objectInspectorStatus"
                    color: overlay.gone ? "#ff8d8d"
                           : (overlay.following ? "#8fe3a8" : "#d5e6ff")
                    font.pixelSize: 11
                    font.bold: true
                    text: overlay.gone ? "Status: Gone"
                          : (overlay.following ? "Status: Following" : "Status: Live")
                }

                Text {
                    objectName: "objectInspectorIdentity"
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: "#d5e6ff"
                    font.pixelSize: 11
                    text: overlay.details
                          ? "Object " + overlay.details.id + " · "
                            + (overlay.details.kind || "")
                          : ""
                }

                Text {
                    objectName: "objectInspectorPosition"
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: "#b9d2ee"
                    font.pixelSize: 11
                    text: overlay.details
                          ? "Position  " + overlay.formatPair(overlay.details.x,
                                                               overlay.details.y)
                          : ""
                }

                Text {
                    objectName: "objectInspectorVelocity"
                    visible: overlay.details !== null
                             && overlay.details.hasVelocity === true
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: "#b9d2ee"
                    font.pixelSize: 11
                    text: overlay.details && overlay.details.hasVelocity === true
                          ? "Velocity  " + overlay.formatPair(overlay.details.vx,
                                                               overlay.details.vy)
                            + " · speed " + overlay.formatNumber(overlay.details.speed)
                          : ""
                }

                Text {
                    objectName: "objectInspectorMass"
                    visible: overlay.details !== null
                             && overlay.details.hasMass === true
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: "#b9d2ee"
                    font.pixelSize: 11
                    text: overlay.details && overlay.details.hasMass === true
                          ? (overlay.details.massLabel || "Mass") + "  "
                            + overlay.formatNumber(overlay.details.mass)
                          : ""
                }

                Text {
                    objectName: "objectInspectorState"
                    visible: text.length > 0
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: "#8fb0cf"
                    font.pixelSize: 11
                    text: overlay.stateText(overlay.details)
                }

                Text {
                    objectName: "objectInspectorFollowHint"
                    width: parent.width
                    wrapMode: Text.WordWrap
                    color: "#6f8eae"
                    font.pixelSize: 11
                    text: overlay.gone ? "Last known details · follow released"
                          : (overlay.following ? "F release follow" : "F follow")
                }
            }
        }
    }
}
