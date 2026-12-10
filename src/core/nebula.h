// Nebulae and the finite cosmic-dust budget.
//
// A Nebula is a dust reservoir. Star formation consumes its dust, and the
// nebula fades as the reservoir empties. The total dust in a World is seeded
// once from the World area and only ever decreases.
#pragma once

#include "core/vec2.h"

#include <cstdint>

namespace galactic {

// Dust knobs. Dust amounts are in abstract mass units; one star formation
// spends starFormationDustCost units from a single nebula.
struct DustConfig {
    // Dust mass per logical pixel squared of World area.
    double dustPerLogicalPixelSquared = 1.0 / 2000.0;
    // Number of nebulae per logical pixel squared of World area.
    double nebulaePerLogicalPixelSquared = 1.0 / 1200000.0;
    std::uint64_t minNebulae = 1;
    std::uint64_t maxNebulae = 32;
    // Dust spent to form one star.
    double starFormationDustCost = 50.0;
    // Mean wall-clock interval between star-formation attempts, in simulation
    // seconds. Larger is rarer. <= 0 disables star formation.
    double starFormationMeanIntervalSeconds = 30.0;
    // Nebula visual radius as a fraction of the World's shorter side.
    double nebulaRadiusFactor = 0.12;
};

struct Nebula {
    std::uint64_t id = 0;
    Vec2 position;
    double radius = 0.0;      // visual radius in logical pixels
    double dust = 0.0;        // remaining dust, always >= 0
    double initialDust = 0.0; // dust at World generation, > 0
    bool depletedReported = false;

    // 0..1 fade driven by how much dust is left.
    double brightness() const
    {
        if (initialDust <= 0.0) {
            return 0.0;
        }
        const double f = dust / initialDust;
        return f <= 0.0 ? 0.0 : (f >= 1.0 ? 1.0 : f);
    }
};

} // namespace galactic
