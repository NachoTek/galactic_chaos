import QtQuick

// A cosmetic backdrop with two layers at different apparent distances.
Item {
    id: field
    objectName: "deepField"

    property real viewX: 0
    property real viewY: 0
    readonly property real clockSeconds: DeepFieldClock.seconds
    readonly property int tileSize: 2048

    clip: true

    // All Views use the same phase in World coordinates.
    // Positive modulo keeps the field continuous left of the World origin.
    function tileOffset(worldOrigin, speed) {
        var phase = (clockSeconds * speed) % tileSize
        var offset = (worldOrigin - phase) % tileSize
        return -(offset < 0 ? offset + tileSize : offset)
    }

    Image {
        x: field.tileOffset(field.viewX, 0.42)
        y: field.tileOffset(field.viewY, 0.16)
        width: field.width + field.tileSize
        height: field.height + field.tileSize
        source: "deep-field/distant-galaxies.png"
        fillMode: Image.Tile
        horizontalAlignment: Image.AlignLeft
        verticalAlignment: Image.AlignTop
        smooth: true
    }

    Image {
        x: field.tileOffset(field.viewX, 1.26)
        y: field.tileOffset(field.viewY, -0.48)
        width: field.width + field.tileSize
        height: field.height + field.tileSize
        source: "deep-field/stars.png"
        fillMode: Image.Tile
        horizontalAlignment: Image.AlignLeft
        verticalAlignment: Image.AlignTop
        smooth: true
    }
}
