// The headless simulation core: one deterministic World spanning all monitors.
//
// World::step() advances a fixed timestep, mutates state and appends events to
// a bounded log that holds only the most recent ones.
// Same seed plus same step count always produces identical state and events.
// This header and its implementation depend only on the C++ standard library.
#pragma once

#include "core/black_hole.h"
#include "core/cycle.h"
#include "core/events.h"
#include "core/galaxy.h"
#include "core/nebula.h"
#include "core/rng.h"
#include "core/topology.h"
#include "core/world_sizing.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace galactic {

// Fixed simulation timestep. Physics is tuned for this cadence.
inline constexpr double kFixedTimestepSeconds = 1.0 / 120.0;

// Version of the engine inputs that determine a Run's state and ordered
// events. Advance this whenever a change can alter results for an existing
// Run's inputs, including how a scene preset resolves those inputs.
inline constexpr int kPhysicsVersion = 1;

// Gravitational constant in internal simulation units (logical pixels, seconds).
inline constexpr double kGravitationalConstant = 1.0;

// The event log holds at most this many of the most recent events. A default
// World appends a few hundred events per cycle, so the log still spans many
// cycles. No caller has to drain it: the World drops the oldest events itself.
inline constexpr std::size_t kMaxEventLogEntries = 4096;

struct WorldConfig {
    DensityConfig density;
    bool visualPrototype = false;
    // Finite dust budget, nebulae and dust-gated star formation (#6).
    DustConfig dust;
    // Stars with at least this mass become supernovae at the end of their life.
    double massiveStarMassThreshold = 8.0;
    // Lifetime of a star exactly at the mass threshold, in simulation seconds.
    // More massive stars live proportionally shorter; lower-mass stars never
    // go supernova.
    double massiveStarLifespan = 900.0;
    // Star mass range.
    double minStarMass = 0.2;
    double maxStarMass = 12.0;
    // Central mass range (varied per galaxy).
    double minCentralMass = 1200.0;
    double maxCentralMass = 4800.0;
    // Supernova blast: radius as a fraction of the host galaxy radius, and the
    // peak outward impulse in logical pixels per second.
    double supernovaBlastRadiusFactor = 0.55;
    double supernovaImpulse = 120.0;
    // How long the visual dust cloud lives, in simulation seconds.
    double supernovaRemnantLifetime = 18.0;
    // Place the curated real anchors before procedural fillers (#5).
    bool includeAnchors = true;

    // --- Black holes (#8, #9) -------------------------------------------
    // Form black holes at all. Off is a pure gravity/supernova World.
    bool enableBlackHoles = true;
    // A star at or above this mass leaves a black hole when it collapses. The
    // default sits above the default star-mass ceiling, so a single default
    // star never seeds a hole; holes come first from star-star mergers whose
    // combined mass crosses this threshold (#27), and later from central-mass
    // collapse as the secondary route.
    double blackHoleStarMassThreshold = 18.0;
    // Fraction of the progenitor's mass retained by the hole at formation.
    double blackHoleSeedMassFactor = 0.5;
    // Scaled capture radius: captureScale * cbrt(mass), clamped below.
    double blackHoleCaptureScale = 6.0;
    double blackHoleCaptureRadiusMin = 3.0;
    // Growth is deliberately capped: a few meals can never create an absurd
    // singularity. Mass added per meal is min(mass * gain, per-meal cap).
    double blackHoleFeedGain = 0.08;
    double blackHoleMaxGainPerMeal = 0.5;
    double blackHoleMaxGainPerGalaxy = 4.0;
    double blackHoleMaxMass = 2.0e5;
    // Idle shrinkage: after the grace period the hole bleeds mass at a fixed
    // rate, never below the floor, and dissipates after a long fast.
    double blackHoleIdleSeconds = 120.0;
    double blackHoleShrinkPerSecond = 0.02;
    double blackHoleMinMass = 1.0;
    double blackHoleDissipateIdleSeconds = 900.0;
    // Handed to a freshly formed hole, so newly made holes wander.
    double blackHoleInitialDriftSpeed = 4.0;
    double blackHoleMaxSpeed = 300.0;
    // Gravity multiplier for a hole moving through the World.
    double blackHoleGalaxyPull = 1.0;
    // A hole inside a galaxy's swarm grows until it swallows the galaxy once
    // it reaches this fraction of the galaxy radius (relative to its center).
    double blackHoleGalaxySwallowFactor = 0.35;
    // Upper bound on objects so a pathological World cannot explode.
    std::uint64_t maxBlackHoles = 64;
    // Central-mass collapse: after this much simulated time a galaxy whose
    // central mass is a black hole collapses part of that mass into a roaming
    // hole. Negative disables it. Existing scenarios stay clear of it.
    // When a galaxy's central mass collapses into a black hole. Kept at the
    // black-hole epoch (blackHoleStartFraction 0.70 x the default 3600 s
    // calibration) rather than the nominal horizon, so late holes are not
    // gated on cycleDurationSeconds (#26/#27). 0 disables central collapse.
    double blackHoleCentralCollapseSeconds = 2520.0;
    double blackHoleCentralCollapseMassFraction = 0.75;
    bool blackHoleCentralCollapseRequiresBlackHoleType = true;

    // --- Galaxy motion, encounters and merges (#10) ----------------------
    bool enableGalaxyDynamics = true;
    // Seeded bulk speed handed to each galaxy at generation. Zero leaves the
    // initial population exactly as generated; mutual gravity still sets the
    // galaxies moving, so collisions happen without an extra random draw.
    double galaxyInitialSpeedMax = 0.0;
    double galaxyMaxSpeed = 8.0;
    // Galaxies interact when their centres are closer than this multiple of
    // the sum of their radii.
    double galaxyEncounterRadiusFactor = 1.0;
    // Strength of the tidal velocity kick an encounter applies to stars.
    double galaxyEncounterBoost = 8.0;
    // Two galaxies merge when their centres are closer than this multiple of
    // the sum of their radii. 0 disables merging (they pass through).
    double galaxyMergeRadiusFactor = 0.3;
    // Outward impulse stars receive when their galaxy is absorbed by a merge.
    double galaxyMergeFlingImpulse = 30.0;
    // One-hour cycle, endgame and restart timing (#12/#13).
    CycleConfig cycle;

    // --- Star-star mergers and run-time galaxy formation (#27) -----------
    // Enable massive-star mergers as the primary early source of black holes.
    bool enableStarMergers = true;
    // Both merging stars must be at least this massive (DK #27: "two massive
    // stars"). With maxStarMass 12, a pair summing past
    // blackHoleStarMassThreshold (18) collapses into the first hole.
    double starMergerMinMass = 8.0;
    // Capture reach as a fraction of the host galaxy radius, with an absolute
    // floor in logical pixels. Small enough to stay rare.
    double starMergerRadiusFactor = 0.12;
    double starMergerRadiusMin = 3.0;
    // Dynamical-friction inspiral: a massive pair inside this (larger) radius
    // is drawn together over starMergerInspiralSeconds and eventually crosses
    // the capture reach. This is what makes a mid-run first hole possible
    // without making the capture radius itself unphysically large.
    double starMergerInspiralRadiusFactor = 0.55;
    double starMergerInspiralSeconds = 300.0;
    // A star must have orbited at least this long before it can merge, so no
    // hole appears in the opening moments.
    double starMergerMinAgeSeconds = 200.0;
    // Mergers are considered only after this much simulated time has elapsed.
    // Deferring the route keeps the first hole out of the first minutes.
    double starMergerStartSeconds = 200.0;
    // Upper bound on mergers per galaxy per simulated hour at defaults; used
    // only to document the rarity target, not enforced here.
};

// Scaled capture radius of a black hole: grows with the cube root of mass, so
// doubling mass does not double reach, and never falls below the configured
// floor.
double blackHoleCaptureRadius(const BlackHole &blackHole, const WorldConfig &config);

class World {
public:
    // Create a seeded World from explicit geometry. Invalid geometry yields an
    // empty World. A given geometry, seed and config produce the same World.
    static World generate(const WorldGeometry &geometry, std::uint64_t seed, const WorldConfig &config = {});
    static World generate(const Topology &topology, std::uint64_t seed, const WorldConfig &config = {})
    {
        return generate(topology.worldGeometry(), seed, config);
    }

    // Advance one fixed timestep, appending events to events().
    void step();
    // Advance an explicitly supplied timestep (still deterministic).
    void step(double dtSeconds);

    std::uint64_t seed() const { return seed_; }
    std::uint64_t tick() const { return tick_; }
    double elapsedSeconds() const { return elapsed_; }
    const WorldSizing &sizing() const { return sizing_; }
    const WorldConfig &config() const { return config_; }

    const std::vector<Galaxy> &galaxies() const { return galaxies_; }
    std::vector<Galaxy> &galaxies() { return galaxies_; }

    // --- Event log ---------------------------------------------------------
    // The most recent events, oldest first, and only the most recent: the log
    // holds at most kMaxEventLogEntries. A step appends the events it causes
    // and none for the tick itself, which tick() already records. Positions in
    // this vector shift whenever the log drops old events; a reader that
    // tracks its place uses an EventCursor.
    const std::vector<Event> &events() const { return events_; }
    // Appending access, for the cycle. The World applies the bound at the end
    // of each step.
    std::vector<Event> &events() { return events_; }
    // Discard every retained event. The bound already keeps the log small;
    // only a test that wants an empty log needs this.
    void clearEvents() { events_.clear(); }

    // A reader's place in the event stream. The cursor counts every event the
    // World has ever appended, so it keeps pointing at the same place when old
    // events drop out of the log.
    using EventCursor = std::uint64_t;
    // Just past the newest event. Save it once everything has been read; the
    // next eventsSince() starts after it.
    EventCursor eventCursor() const { return eventsAppended_; }
    // The events appended since `cursor`, oldest first. A cursor older than the
    // oldest event still in the log reads only what the log still holds.
    std::vector<Event> eventsSince(EventCursor cursor) const;

    // --- Cycle, endgame and restart (#12/#13) ------------------------------
    const Cycle &cycle() const { return cycle_; }
    CyclePhase cyclePhase() const { return cycle_.phase(); }
    std::uint64_t cycleIndex() const { return cycle_.cycleIndex(); }

    // --- Finite cosmic dust (#6) -----------------------------------------
    const std::vector<Nebula> &nebulae() const { return nebulae_; }
    // Total dust seeded at World generation from the covered display area.
    double initialDust() const { return initialDust_; }
    // Dust still held by nebulae. Never increases.
    double dustRemaining() const;
    // Dust spent on star formation so far.
    double dustConsumed() const { return initialDust_ - dustRemaining(); }
    std::uint64_t starsFormed() const { return starsFormed_; }

    // --- Supernovae (#7) --------------------------------------------------
    std::uint64_t supernovaCount() const { return supernovaCount_; }
    std::size_t remnantCount() const;

    // --- Black holes (#8, #9) --------------------------------------------
    const std::vector<BlackHole> &blackHoles() const { return blackHoles_; }
    std::size_t blackHoleCount() const { return blackHoles_.size(); }
    std::uint64_t blackHolesFormed() const { return blackHolesFormed_; }
    std::uint64_t starsConsumed() const { return starsConsumed_; }
    std::uint64_t galaxiesConsumed() const { return galaxiesConsumed_; }

    // --- Galaxy encounters (#10) -----------------------------------------
    std::uint64_t galaxyMerges() const { return galaxyMerges_; }
    std::size_t activeEncounterCount() const { return activeEncounters_.size(); }

    // --- Run-time galaxy formation and stellar mergers (#27) --------------
    // Galaxies condensed from nebulae after World generation.
    std::uint64_t galaxiesFormedDuringRun() const { return galaxiesFormedDuringRun_; }
    // Massive-star mergers that collapsed into a black hole.
    std::uint64_t starMergers() const { return starMergers_; }

    std::uint64_t starCount() const;
    std::size_t centralMassCount() const; // one per galaxy by construction
    std::uint64_t nextObjectId() const { return nextObjectId_; }

    // Stable digest of the full mutable state; used by determinism tests and to
    // compare two runs without depending on container ordering.
    std::uint64_t stateDigest() const;

private:
    struct Encounter {
        std::pair<std::uint64_t, std::uint64_t> galaxies;
        std::vector<std::uint64_t> triggeredNebulae;
    };

    void placeNebulae();
    void tryFormStar();
    void formStar(Nebula &nebula, bool starburst);
    void triggerStarbursts(Encounter &encounter, const Vec2 &midpoint);
    void stepStarbursts();
    // #7: fade supernova dust clouds.
    void stepRemnants(double dtSeconds);
    // #10: galaxy bulk motion, encounter tides and merges.
    void stepGalaxyDynamics(double dtSeconds);
    // #7/#8: integrate every swarm and run stellar evolution.
    void stepSwarms(double dtSeconds);
    // #8/#9: drift, feeding, shrinkage, galaxy consumption.
    void stepBlackHoles(double dtSeconds);
    // #27: neighbourhood-restricted massive-star mergers (spatial buckets).
    void stepStarMergers(double dtSeconds);
    // #27: condense a dust-rich nebula into a new dwarf galaxy.
    bool spawnGalaxyFromNebula(std::size_t nebulaIndex);
    // #9: a galaxy's black-hole central mass collapses into a roaming hole.
    void collapseCentralMasses();
    void updateBlackHoleHosts();
    void compactRemovedGalaxies(const std::vector<char> &removed);
    BlackHole *spawnBlackHole(const Star &progenitor, const Galaxy &galaxy);
    BlackHole *spawnBlackHoleAtMass(double mass, const Vec2 &position, const Galaxy &galaxy);
    void feedBlackHole(BlackHole &blackHole, double mass, double gainCap);
    void absorbGalaxy(BlackHole &blackHole, Galaxy &galaxy, std::size_t galaxyIndex);
    // Replace the world with a fresh dust-filled universe if the cycle's
    // endgame collapse has finished (#13).
    void restartUniverse();
    // Drop the oldest events once the log exceeds kMaxEventLogEntries.
    void trimEvents();

    std::uint64_t seed_ = 0;
    std::uint64_t tick_ = 0;
    double elapsed_ = 0.0;
    std::uint64_t nextObjectId_ = 1;
    WorldSizing sizing_;
    WorldGeometry geometry_;
    std::vector<Galaxy> galaxies_;
    std::vector<Nebula> nebulae_;
    std::vector<BlackHole> blackHoles_;
    // Ordered pairs of galaxy ids currently inside each other's encounter
    // zone, so a crossing is reported once rather than every step.
    std::vector<Encounter> activeEncounters_;
    // Bounded event log: the newest events, oldest first. Kept across a cycle
    // restart.
    std::vector<Event> events_;
    // Every event ever appended, including those the bound has dropped. This is
    // what an EventCursor counts and what keeps one stable.
    std::uint64_t eventsAppended_ = 0;
    WorldConfig config_;
    Rng rng_{0};
    double initialDust_ = 0.0;
    std::uint64_t starsFormed_ = 0;
    std::uint64_t supernovaCount_ = 0;
    std::uint64_t blackHolesFormed_ = 0;
    std::uint64_t starsConsumed_ = 0;
    std::uint64_t galaxiesConsumed_ = 0;
    std::uint64_t galaxyMerges_ = 0;
    std::uint64_t galaxiesFormedDuringRun_ = 0;
    std::uint64_t starMergers_ = 0;
    Cycle cycle_;
};

} // namespace galactic
