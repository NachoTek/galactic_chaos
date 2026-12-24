// World sizing: extents and expected object counts derived from the union of
// logical display rectangles at a constant density.
#pragma once

#include "core/topology.h"

#include <cstdint>
#include <vector>

namespace galactic {

// Density knobs, expressed in logical desktop pixels. They are independent of
// device pixel ratio so mixed-DPR desktops keep the same physical density feel
// in logical space.
struct DensityConfig {
    // Average number of stars per logical pixel squared.
    double starsPerLogicalPixelSquared = 1.0 / 60000.0;
    // Average number of galaxies per logical pixel squared.
    double galaxiesPerLogicalPixelSquared = 1.0 / 450000.0;
    // Every galaxy gets at least this many stars when the budget allows.
    std::uint64_t minStarsPerGalaxy = 3;
    // Upper bound that keeps a pathological topology from producing absurd work.
    std::uint64_t maxStars = 20000;
};

// The World extents plus the object counts implied by them.
struct WorldSizing {
    WorldBounds bounds;
    // Union area of the enabled display rectangles, gaps excluded and overlaps
    // counted once. Object counts derive from this, so the same screens carry
    // the same population however they are arranged (#23).
    double coveredArea = 0.0;
    double density = 0.0;          // stars per logical pixel squared
    std::uint64_t expectedStars = 0;
    std::uint64_t expectedGalaxies = 0;
    double galaxyRadius = 0.0;     // nominal swarm radius in logical pixels
};

// Compute sizing for explicit World geometry at constant density.
WorldSizing computeWorldSizing(const WorldGeometry &geometry, const DensityConfig &config = {});

inline WorldSizing computeWorldSizing(const Topology &topology, const DensityConfig &config = {})
{
    return computeWorldSizing(topology.worldGeometry(), config);
}

} // namespace galactic
