.pragma library

function create(x, y, width, height, zoom) {
    return {
        x: x, y: y, width: width, height: height,
        zoom: Number.isFinite(zoom) && zoom > 0 ? zoom : 1
    }
}

function centered(camera, width, height) {
    return create(camera.centerX - width / (2 * camera.zoom),
                  camera.centerY - height / (2 * camera.zoom),
                  width, height, camera.zoom)
}

function worldPoint(projection, x, y) {
    return Qt.point(projection.x + x / projection.zoom,
                    projection.y + y / projection.zoom)
}
