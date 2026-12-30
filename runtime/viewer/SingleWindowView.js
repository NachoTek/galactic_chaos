.pragma library

// Single-window speed and zoom controls.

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
