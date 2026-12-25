.pragma library

// Single-window projection and control maths (runtime/viewer/SingleWindowView.qml).
//
// The Single-window View is a rectangle of the running World drawn into a
// window-sized WorldView (WorldView.viewZoom). A View is identified by its
// World centre (centerX, centerY) and scale (zoom); the visible World rect is
// width / zoom by height / zoom around that centre. None of these functions
// touches the World, the window size or the simulation timeline.

var minSpeed = 0.25
var maxSpeed = 60.0
var minZoom = 0.03
var maxZoom = 4.0
var standardNotch = 120.0
var speedFactorPerNotch = 1.25
var zoomFactorPerNotch = 1.01
var ctrlZoomMultiplier = 10.0

function clampSpeed(speed) {
    return Math.max(minSpeed, Math.min(maxSpeed, speed))
}

function clampZoom(zoom) {
    return Math.max(minZoom, Math.min(maxZoom, zoom))
}

// Speed changes by 1.25 per standard wheel notch; high-resolution deltas are
// proportional (a half notch is sqrt(1.25)). Negative dy is the reciprocal.
function speedFactor(deltaY) {
    return Math.pow(speedFactorPerNotch, deltaY / standardNotch)
}

// Shift zooms in log space at 1% per standard notch; Ctrl is ten times the
// rate. Ctrl wins when both modifiers are present. Horizontal input never
// zooms: callers pass only the vertical delta.
function zoomFactor(deltaY, control, shift) {
    if (!deltaY)
        return 1.0
    if (control)
        return Math.pow(zoomFactorPerNotch, ctrlZoomMultiplier * deltaY / standardNotch)
    if (shift)
        return Math.pow(zoomFactorPerNotch, deltaY / standardNotch)
    return 1.0
}

// World point under a window pixel (px, py).
function worldPoint(centerX, centerY, zoom, width, height, px, py) {
    return {
        x: centerX + (px - width * 0.5) / zoom,
        y: centerY + (py - height * 0.5) / zoom
    }
}

// Zoom by `factor` about window pixel (px, py), preserving the World point
// under the pointer and clamping to the Viewer's zoom range.
function zoomed(centerX, centerY, zoom, width, height, px, py, factor) {
    var nextZoom = clampZoom(zoom * factor)
    if (nextZoom === zoom)
        return { centerX: centerX, centerY: centerY, zoom: zoom }
    var anchor = worldPoint(centerX, centerY, zoom, width, height, px, py)
    return {
        centerX: anchor.x - (px - width * 0.5) / nextZoom,
        centerY: anchor.y - (py - height * 0.5) / nextZoom,
        zoom: nextZoom
    }
}

// Middle-drag pan: screen-pixel deltas move the view by delta / zoom in World
// coordinates, so the grabbed World point tracks the pointer.
function panned(centerX, centerY, zoom, dx, dy) {
    return {
        centerX: centerX - dx / zoom,
        centerY: centerY - dy / zoom
    }
}

// The View's World origin: its top-left corner in World coordinates.
function viewOrigin(centerX, centerY, zoom, width, height) {
    return {
        x: centerX - width / (2.0 * zoom),
        y: centerY - height / (2.0 * zoom)
    }
}
