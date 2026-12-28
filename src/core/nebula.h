// Nebulae and the finite cosmic-dust budget.
//
// A Nebula is a dust reservoir. Star formation consumes its dust, and the
// nebula fades as the reservoir empties. The total dust in a World is seeded
// once from the World area and only ever decreases.
#pragma once

#include "core/vec2.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace galactic {

// Nebula type: a family of procedural gas-and-dust structures. Every type is
// eligible on every draw, so types may repeat or be absent in a Cycle.
enum class NebulaType : std::uint8_t {
    EmissionFront = 0,
    ReflectionSheet = 1,
    BipolarShell = 2,
};

// Per-Nebula opening timing, in simulation seconds.
inline constexpr double kNebulaEntranceDurationSeconds = 2.8;
inline constexpr double kNebulaMaxEntranceDelaySeconds = 0.35;

// Dust knobs. Dust amounts are in abstract mass units; one star formation
// spends starFormationDustCost units from a single nebula.
struct DustConfig {
    // Dust mass per logical pixel squared of World area.
    double dustPerLogicalPixelSquared = 1.0 / 2000.0;
    // Legacy area-density knob retained for configuration compatibility. The
    // seeded Nebula count is now drawn uniformly from [minNebulae, maxNebulae]
    // (one, two or three with equal probability under the shipped defaults).
    double nebulaePerLogicalPixelSquared = 1.0 / 1200000.0;
    std::uint64_t minNebulae = 1;
    std::uint64_t maxNebulae = 3;
    // Dust spent to form one star. When a nebula holds less than this, its
    // remaining dust still forms one last (lighter) star, so no dust is
    // stranded below the formation cost.
    double starFormationDustCost = 50.0;
    // Mean wall-clock interval between formation attempts, in simulation
    // seconds. Larger is rarer. <= 0 disables ordinary formation. This is the
    // pacing knob for the ~1 h dust-extinction target (#26); it is calibrated
    // on the built-in two-output default topology (~80 objects).
    double starFormationMeanIntervalSeconds = 85.0;
    // #28: the consumption rate is normalized to the finite dust budget so the
    // arc length does not depend on display area. The interval above is
    // calibrated for this reference covered area (the two-output default,
    // 2 x 1920 x 1080 logical px). Because the seeded budget scales with the
    // covered area, scaling the attempt interval by referenceArea/coveredArea
    // keeps the fraction of dust spent per second constant: one output no
    // longer drains twice as fast, three no longer take half again as long.
    double starFormationReferenceArea = 2.0 * 1920.0 * 1080.0;
    // Simulation seconds between births in a Starburst. <= 0 disables bursts.
    double starburstIntervalSeconds = 1.5;
    // Nebula visual radius as a fraction of the World's shorter side.
    double nebulaRadiusFactor = 0.12;
    // A seeded scene can gather its starting Nebulae around a World position.
    std::optional<Vec2> nebulaFocus;

    // --- Galaxy formation during the run (#27) ---------------------------
    // A sufficiently massive nebula condenses into a new galaxy once its
    // remaining dust falls to this share of its initial dust. It seeds once.
    double galaxyFormationDustFraction = 0.55;
    // Dust consumed by the condensation (central mass + starter swarm). This
    // is a competing sink with star formation, so galaxies forming helps the
    // finite budget deplete (#26).
    double galaxyFormationDustCost = 40.0;
    // Only nebulae that began with at least this much dust can seed a galaxy.
    double galaxyFormationMinInitialDust = 200.0;
    // Small central mass for a condensation-formed galaxy (below the
    // generation-time minCentralMass, so it reads as a dwarf).
    double galaxyFormationCentralMass = 520.0;
    // Central-mass growth per unit of dust condensed.
    double galaxyFormationCentralMassPerDust = 1.0;
    // Swarm seeded around the new central mass.
    std::uint64_t galaxyFormationStarterStars = 5;
    // New galaxy radius as a fraction of the nominal galaxy radius.
    double galaxyFormationRadiusFactor = 0.38;
};

// Where one horizon last met a Nebula, so a stationary overlap captures its
// entering material once and a moving horizon captures only newly swept area.
struct DustHorizonMemory {
    std::uint64_t horizonId = 0;
    Vec2 center;
    double radius = 0.0;
    double overlapArea = 0.0;
};

struct Nebula {
    std::uint64_t id = 0;
    Vec2 position;
    double radius = 0.0;      // visual radius in logical pixels
    double dust = 0.0;        // remaining dust, always >= 0
    double initialDust = 0.0; // dust at World generation, > 0
    bool depletedReported = false;
    // Cross-section already taken by horizon capture (#79). The remaining
    // dust stays associated with the part of the cloud outside the horizon.
    double capturedArea = 0.0;
    std::vector<DustHorizonMemory> horizonMemory;
    // Bounded deterministic subregion coverage (#79): a fixed 64x64 grid over
    // the cloud's bounding square. Bits mark cells already taken by a horizon
    // so retraced or overlapping strips are charged once. The grid is
    // allocated lazily on first horizon contact and its cell weights are
    // normalized so the sum of all cell areas equals the cloud disk area.
    std::vector<std::uint64_t> dustCoverageBits;
    double dustCoverageSampleScale = 0.0;
    // Procedural appearance, derived from the Cycle seed and this Nebula's
    // identity without touching the physics RNG. The full 64-bit seed selects
    // the type, silhouette and parameters.
    NebulaType appearanceType = NebulaType::EmissionFront;
    std::uint64_t appearanceSeed = 0;
    // First Nebula starts at the opening Tick; others follow within
    // kNebulaMaxEntranceDelaySeconds.
    double entranceDelay = 0.0;
    // This nebula already condensed into a new galaxy (#27).
    bool galaxySeeded = false;
    // Absolute simulation times, both zero outside a Starburst.
    double starburstEndsAt = 0.0;
    double nextStarburstBirthAt = 0.0;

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
