// The headless simulation core: one deterministic World spanning all monitors.
//
// World::step() advances a fixed timestep, mutates state and appends events.
// Same seed plus same step count always produces identical state and events.
// This header and its implementation depend only on the C++ standard library.
#pragma once

#include "core/events.h"
#include "core/galaxy.h"
#include "core/topology.h"
#include "core/world_sizing.h"

#include <cstdint>
#include <vector>

namespace galactic {

// Fixed simulation timestep. Physics is tuned for this cadence.
inline constexpr double kFixedTimestepSeconds = 1.0 / 120.0;

// Gravitational constant in internal simulation units (logical pixels, seconds).
inline constexpr double kGravitationalConstant = 1.0;

struct WorldConfig {
    DensityConfig density;
    // Stars with at least this mass become supernovae at the end of their life.
    double massiveStarMassThreshold = 8.0;
    // Lifetime of a massive star, in simulation seconds.
    double massiveStarLifespan = 900.0;
    // Star mass range.
    double minStarMass = 0.2;
    double maxStarMass = 12.0;
    // Central mass range (varied per galaxy).
    double minCentralMass = 1200.0;
    double maxCentralMass = 4800.0;
    // Place the curated real anchors before procedural fillers (#5).
    bool includeAnchors = true;
};

class World {
public:
    // Create a seeded World sized from the topology. Deterministic for a given
    // seed, topology and config.
    static World generate(const Topology &topology, std::uint64_t seed, const WorldConfig &config = {});

    // Advance one fixed timestep, appending events to events().
    void step();
    // Advance an explicitly supplied timestep (still deterministic).
    void step(double dtSeconds);

    std::uint64_t seed() const { return seed_; }
    std::uint64_t tick() const { return tick_; }
    double elapsedSeconds() const { return elapsed_; }
    const WorldSizing &sizing() const { return sizing_; }
    const Topology &topology() const { return topology_; }

    const std::vector<Galaxy> &galaxies() const { return galaxies_; }
    std::vector<Galaxy> &galaxies() { return galaxies_; }
    const std::vector<Event> &events() const { return events_; }
    void clearEvents() { events_.clear(); }

    std::uint64_t starCount() const;
    std::size_t centralMassCount() const; // one per galaxy by construction
    std::uint64_t nextObjectId() const { return nextObjectId_; }

    // Stable digest of the full mutable state; used by determinism tests and to
    // compare two runs without depending on container ordering.
    std::uint64_t stateDigest() const;

private:
    std::uint64_t seed_ = 0;
    std::uint64_t tick_ = 0;
    double elapsed_ = 0.0;
    std::uint64_t nextObjectId_ = 1;
    WorldSizing sizing_;
    Topology topology_;
    std::vector<Galaxy> galaxies_;
    std::vector<Event> events_;
    WorldConfig config_;
};

} // namespace galactic
