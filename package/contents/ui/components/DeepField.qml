import QtQuick

// A cosmetic backdrop with two layers at different apparent distances.
Item {
    id: field
    objectName: "deepField"

    property real viewX: 0
    property real viewY: 0
    // Pixels per World unit; 1 is the wallpaper's original projection.
    property real viewZoom: 1
    property bool paused: false
    property real clockSeconds: 0
    readonly property int tileSize: 2048

    clip: true

    // Keep the last sampled phase while a View holds its rendered content.
    Binding on clockSeconds {
        when: !field.paused
        value: DeepFieldClock.seconds
        restoreMode: Binding.RestoreNone
    }

    // All Views use the same phase in World coordinates.
    // Positive modulo keeps the field continuous left of the World origin.
    // The offset is in window pixels, so both the tile period and the phase
    // displacement scale with viewZoom.
    function tileOffset(worldOrigin, speed) {
        var phase = (clockSeconds * speed) % tileSize
        var offset = (worldOrigin - phase) % tileSize
        return -(offset < 0 ? offset + tileSize : offset) * viewZoom
    }

    Image {
        x: field.tileOffset(field.viewX, 0.42)
        y: field.tileOffset(field.viewY, 0.16)
        width: field.width / field.viewZoom + field.tileSize
        height: field.height / field.viewZoom + field.tileSize
        transform: Scale { origin.x: 0; origin.y: 0
                           xScale: field.viewZoom; yScale: field.viewZoom }
        source: "deep-field/distant-galaxies.png"
        fillMode: Image.Tile
        horizontalAlignment: Image.AlignLeft
        verticalAlignment: Image.AlignTop
        smooth: true
    }

    Image {
        x: field.tileOffset(field.viewX, 1.26)
        y: field.tileOffset(field.viewY, -0.48)
        width: field.width / field.viewZoom + field.tileSize
        height: field.height / field.viewZoom + field.tileSize
        transform: Scale { origin.x: 0; origin.y: 0
                           xScale: field.viewZoom; yScale: field.viewZoom }
        source: "deep-field/stars.png"
        fillMode: Image.Tile
        horizontalAlignment: Image.AlignLeft
        verticalAlignment: Image.AlignTop
        smooth: true
    }
}
