.pragma library

// Shared fixtures for the render component tests. Every function returns a
// fresh array so tests cannot mutate each other's data.

function star(id, x, y, radius, brightness, r, g, b) {
    return { id: String(id), kind: "star", x: x, y: y, radius: radius,
             brightness: brightness, r: r, g: g, b: b }
}

function central(id, x, y, radius) {
    return { id: String(id), kind: "central", x: x, y: y, radius: radius,
             brightness: 1.0, r: 1.0, g: 0.84, b: 0.42 }
}

function blackHole(id, x, y, radius) {
    return { id: String(id), kind: "blackhole", x: x, y: y, radius: radius,
             brightness: 1.0, r: 0.55, g: 0.35, b: 0.95 }
}

function debris(id, x, y, radius, brightness) {
    return { id: String(id), kind: "debris", x: x, y: y, radius: radius,
             brightness: brightness, r: 1.0, g: 0.68, b: 0.36 }
}

function nebula(id, x, y, radius, brightness) {
    return { id: String(id), kind: "nebula", x: x, y: y, radius: radius,
             brightness: brightness, r: 0.55, g: 0.45, b: 0.85 }
}

function remnant(id, x, y, radius, brightness) {
    return { id: String(id), kind: "supernova-remnant", x: x, y: y,
             radius: radius, brightness: brightness, r: 1.0, g: 0.55, b: 0.4 }
}

// Four stars inside a 320x240 view, one outside to the left, one below.
function stars() {
    return [
        star(1, 40, 40, 0.8, 1.0, 0.62, 0.9, 1.0),
        star(2, 120, 90, 1.2, 0.7, 1.0, 0.95, 0.8),
        star(3, 200, 150, 0.5, 0.4, 0.9, 0.9, 1.0),
        star(4, 300, 220, 1.5, 0.9, 0.8, 0.85, 1.0),
        star(5, -30, 100, 1.0, 1.0, 1.0, 1.0, 1.0),
        star(6, 100, 400, 1.0, 1.0, 1.0, 1.0, 1.0)
    ]
}

// Mixed scene: stars + clouds + a central mass + a black hole.
function mixed() {
    var list = stars()
    list.push(nebula(10, 160, 120, 60, 0.8))
    list.push(remnant(11, 60, 180, 40, 0.5))
    list.push(central(20, 160, 120, 3.0))
    list.push(blackHole(21, 240, 80, 4.0))
    return list
}

function clouds() {
    return [
        nebula(10, 80, 80, 50, 0.9),
        remnant(11, 200, 160, 30, 0.4),
        nebula(12, -20, 100, 40, 0.6),   // clipped out
        nebula(13, 100, 300, 40, 0.6)    // clipped out
    ]
}

function masses() {
    return [
        central(20, 60, 80, 3.0),
        blackHole(21, 240, 90, 4.0),
        central(22, 400, 80, 3.0)        // clipped out
    ]
}
