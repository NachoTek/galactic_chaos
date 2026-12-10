// The adapter seam: maps authoritative World state to a render-ready view
// model. The Plasma/Qt adapter consumes this; a fake renderer consumes it in
// tests. Everything here is plain C++ with no Qt dependency.
#pragma once

#include "core/topology.h"
#include "core/world.h"

#include <cstdint>
#include <vector>

namespace galactic {

enum class RenderKind : std::uint8_t {
    Star = 0,
    CentralMass = 1,
    Nebula = 2,
    SupernovaRemnant = 3,
    BlackHole = 4,
};

// One drawable body in World (signed logical) coordinates.
struct RenderObject {
    std::uint64_t id = 0;
    RenderKind kind = RenderKind::Star;
    double x = 0.0;
    double y = 0.0;
    double radius = 0.0;     // drawn radius in logical pixels
    double brightness = 0.0; // 0..1
    // Colour character, linear-ish 0..1. Defaults to white.
    double red = 1.0;
    double green = 1.0;
    double blue = 1.0;
};

// A complete frame for one view of the World.
struct RenderFrame {
    std::uint64_t tick = 0;
    double elapsedSeconds = 0.0;
    WorldBounds worldBounds;
    // The view rectangle in World coordinates that this frame is clipped to.
    double viewX = 0.0;
    double viewY = 0.0;
    double viewWidth = 0.0;
    double viewHeight = 0.0;
    double devicePixelRatio = 1.0;
    // Stars and central masses (the original object stream).
    std::vector<RenderObject> objects;
    // Faint visual matter drawn separately: nebulae and supernova dust clouds.
    std::vector<RenderObject> clouds;
    // Finite cosmic-dust budget snapshot (#6).
    double dustRemaining = 0.0;
    double initialDust = 0.0;
    double dustFraction = 0.0; // remaining / initial, 0 when there was no dust
};

// Build a render frame for a whole-World view (no clipping).
RenderFrame buildViewModel(const World &world);

// Build a render frame clipped to one display. Objects outside the display are
// omitted, but the same World coordinates drive every view, so objects at a
// shared seam appear consistently on both sides.
RenderFrame buildViewModel(const World &world, std::size_t displayIndex);

} // namespace galactic
