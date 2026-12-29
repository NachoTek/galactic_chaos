// The adapter seam: maps authoritative World state to a render-ready view
// model. The Plasma/Qt adapter consumes this; a fake renderer consumes it in
// tests. Everything here is plain C++ with no Qt dependency.
#pragma once

#include "core/topology.h"
#include "core/world.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace galactic {

enum class RenderKind : std::uint8_t {
    Star = 0,
    CentralMass = 1,
    Nebula = 2,
    SupernovaRemnant = 3,
    BlackHole = 4,
    Debris = 5,
    ShockFront = 6,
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

struct SupernovaLight {
    std::uint64_t seed = 0;
    double flash = 0.0;
    std::array<double, SupernovaRemnant::sectorCount> litSectors{};

    bool operator==(const SupernovaLight &other) const
    {
        return seed == other.seed && flash == other.flash && litSectors == other.litSectors;
    }
};

// One drawable body in World (signed logical) coordinates.
struct RenderObject {
    std::uint64_t id = 0;
    RenderKind kind = RenderKind::Star;
    double x = 0.0;
    double y = 0.0;
    // Drawn radius in World (logical) units. For RenderKind::BlackHole this
    // is the event horizon radius: the renderer's dark edge and the World's
    // stellar capture boundary use this one value (#78).
    double radius = 0.0;
    double brightness = 0.0; // 0..1
    // Colour character, linear-ish 0..1. Defaults to white.
    double red = 1.0;
    double green = 1.0;
    double blue = 1.0;
    double diffuseRadius = 0.0;
    std::array<double, 3> diffuseColor{1.0, 1.0, 1.0};
    bool textured = false;
    // Procedural Nebula appearance (RenderKind::Nebula only). The full-width
    // seed selects the cached texture; rotation is derived from that seed.
    int nebulaType = 0;
    std::uint64_t nebulaSeed = 0;
    double nebulaRotation = 0.0;
    std::optional<GalaxyLight> galaxyLight;
    // Visible tidal deformation (#82). A body near a black hole stretches
    // toward it (stretch >= 1) and narrows across that direction (narrow <= 1).
    // stretchAngle is the World-space direction of the long axis toward the
    // attracting hole in radians. Undeformed bodies keep stretch = narrow = 1
    // and angle 0.
    double stretch = 1.0;
    double narrow = 1.0;
    double stretchAngle = 0.0;
    // Sparse: only live Supernova ejecta carry phase and angular lighting.
    std::shared_ptr<const SupernovaLight> supernovaLight;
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
    // Nebulae, supernova remnants and advancing Shock fronts.
    std::vector<RenderObject> clouds;
    // Finite cosmic-dust budget snapshot (#6).
    double dustRemaining = 0.0;
    double initialDust = 0.0;
    double dustFraction = 0.0; // remaining / initial, 0 when there was no dust
};

// True when a render body carries a visible tidal deformation (#82).
inline bool hasVisibleTidalDeformation(const RenderObject &object)
{
    return object.stretch > 1.0 + 1e-12 || object.narrow < 1.0 - 1e-12;
}

// Build a render frame for the whole World. Nothing is clipped here: the
// core has no notion of a view's drawn extent, so clipping is the
// renderer's (package/contents/ui/components/ViewClip.js).
RenderFrame buildViewModel(const World &world);

} // namespace galactic
