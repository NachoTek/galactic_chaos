// The adapter seam: maps authoritative World state to a render-ready view
// model. The Plasma/Qt adapter consumes this; a fake renderer consumes it in
// tests. Everything here is plain C++ with no Qt dependency.
#pragma once

#include "core/topology.h"
#include "core/world.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace galactic {

enum class RenderKind : std::uint8_t {
    Star = 0,
    CentralMass = 1,
    Nebula = 2,
    SupernovaRemnant = 3,
    BlackHole = 4,
};

// Optical light below the resolution of individual Stars. It shares the
// central object's World position and follows the same projection as the disk.
struct GalaxyLight {
    GalaxyMorphology morphology;
    double radius;
    double opacity;
    double orientation;
    double axisRatio;
    double spin;

    bool operator==(const GalaxyLight &other) const
    {
        return morphology == other.morphology && radius == other.radius && opacity == other.opacity
            && orientation == other.orientation && axisRatio == other.axisRatio && spin == other.spin;
    }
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
    double diffuseRadius = 0.0;
    std::array<double, 3> diffuseColor{1.0, 1.0, 1.0};
    bool textured = false;
    std::optional<GalaxyLight> galaxyLight;
};

// A complete frame of the World, unclipped. One frame serves every view:
// every body is reported in World coordinates, and each view decides for
// itself what it draws, so a body at a shared seam is drawn on both sides.
struct RenderFrame {
    std::uint64_t tick = 0;
    double elapsedSeconds = 0.0;
    WorldBounds worldBounds;
    // Stars and central masses (the original object stream).
    std::vector<RenderObject> objects;
    // Faint visual matter drawn separately: nebulae and supernova dust clouds.
    std::vector<RenderObject> clouds;
    // Finite cosmic-dust budget snapshot (#6).
    double dustRemaining = 0.0;
    double initialDust = 0.0;
    double dustFraction = 0.0; // remaining / initial, 0 when there was no dust
};

// Build a render frame for the whole World. Nothing is clipped here: the
// core has no notion of a view's drawn extent, so clipping is the
// renderer's (package/contents/ui/components/ViewClip.js).
RenderFrame buildViewModel(const World &world);

} // namespace galactic
