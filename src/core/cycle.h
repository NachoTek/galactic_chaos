// The one-hour cycle: phases, dust depletion, black-hole endgame and restart.
//
// A Cycle is a pure clock/detector over a World. It never steps physics; the
// World calls it once per fixed step. It advances the cycle clock, reports
// phase changes, detects the endgame (dust depleted and black holes dominate
// during the black-hole epoch, or the cycle horizon) and, during the collapse
// that follows the endgame, pulls the remaining matter toward the nearest
// black hole. When the collapse has finished, advance() returns true and the
// World restarts with a fresh, dust-filled universe derived from a new seed.
//
// Everything is deterministic: the phase sequence, endgame decision and
// restart are functions of the seed, config and step sequence only.
#pragma once

#include "core/events.h"
#include "core/vec2.h"

#include <cstddef>
#include <cstdint>

namespace galactic {

class World;

enum class CyclePhase : std::uint8_t {
    DustFilled = 0,       // opening mist: dust present, stars not yet forming
    Formation = 1,        // star and galaxy formation
    Depletion = 2,        // dust running out, formation ending
    BlackHoleDominance = 3, // black holes dominate the late scene
    Collapse = 4,         // endgame collapse into the black hole(s)
};

const char *cyclePhaseName(CyclePhase phase);

struct CycleConfig {
    // Nominal length of one full arc. "About one hour" by default (#12).
    double cycleDurationSeconds = 3600.0;
    // Phase boundaries as fractions of the cycle duration.
    double formationStartFraction = 0.10;
    double depletionStartFraction = 0.45;
    double blackHoleStartFraction = 0.70;
    // How long the endgame collapse runs before the big bang, in seconds.
    double collapseDurationSeconds = 45.0;
    // Dust is "depleted" when remaining/initial falls to this fraction.
    double endgameDustFraction = 0.01;
    // Share of galaxies whose central mass must be a black hole before black
    // holes dominate. At least one black hole is always required.
    double blackHoleDominanceFraction = 0.20;
    // Fraction of the remaining distance a star covers per second during the
    // collapse (1.0 = it reaches the black hole in one second).
    double collapsePullPerSecond = 2.0;
};

// Snapshot of the cycle and the endgame inputs for one World.
struct CycleStatus {
    CyclePhase phase = CyclePhase::DustFilled;
    std::uint64_t cycleIndex = 0;   // 0 = the first universe
    double elapsedInCycle = 0.0;
    double elapsedTotal = 0.0;
    double cycleDuration = 0.0;
    double dustFraction = 0.0;
    bool dustDepleted = false;
    std::size_t blackHoleCount = 0;
    std::size_t galaxyCount = 0;
    bool blackHolesDominate = false;
    bool endgame = false;
};

class Cycle {
public:
    explicit Cycle(const CycleConfig &config = {});

    const CycleConfig &config() const { return config_; }
    CyclePhase phase() const { return phase_; }
    std::uint64_t cycleIndex() const { return cycleIndex_; }
    double elapsedInCycle() const { return elapsedInCycle_; }
    double elapsedTotal() const { return elapsedTotal_; }
    bool endgameReached() const { return endgameReached_; }

    // Advance the cycle clock by one simulation step and append any cycle
    // events to the World. Returns true when the endgame collapse has finished
    // and the World must restart with a fresh universe.
    bool advance(double dtSeconds, World &world);

    // Status for the given World state, without advancing the clock.
    CycleStatus status(const World &world) const;

    // Start the next universe after a restart: resets the phase clock, bumps
    // the cycle index and clears the endgame/depletion flags.
    void beginCycle();

private:
    CyclePhase timedPhase() const;
    void enterPhase(CyclePhase phase, World &world);
    void collapseMatter(double dtSeconds, World &world) const;
    void emit(World &world, EventKind kind, double x, double y, double mass, double radius) const;

    CycleConfig config_;
    CyclePhase phase_ = CyclePhase::DustFilled;
    std::uint64_t cycleIndex_ = 0;
    double elapsedInCycle_ = 0.0;
    double elapsedTotal_ = 0.0;
    double collapseElapsed_ = 0.0;
    bool collapseStarted_ = false;
    bool endgameReached_ = false;
    bool dustDepletionReported_ = false;
};

// Deterministic seed for the universe that follows cycle `index`. The first
// universe (index 0) is the caller's seed; every restart derives a new one.
std::uint64_t deriveCycleSeed(std::uint64_t baseSeed, std::uint64_t cycleIndex);

} // namespace galactic
