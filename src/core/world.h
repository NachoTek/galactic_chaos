// The headless simulation core: one deterministic World spanning all monitors.
//
// World::step() advances a fixed timestep, mutates state and appends events to
// a bounded log that holds only the most recent ones.
// Same seed plus same step count always produces identical state and events.
// This header and its implementation depend only on the C++ standard library.
#pragma once

#include "core/black_hole.h"
#include "core/cycle.h"
#include "core/debris.h"
#include "core/events.h"
#include "core/galaxy.h"
#include "core/nebula.h"
#include "core/rng.h"
#include "core/topology.h"
#include "core/world_sizing.h"

#include <cstdint>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace galactic {

// Fixed simulation timestep. Physics is tuned for this cadence.
inline constexpr double kFixedTimestepSeconds = 1.0 / 120.0;

// Version of the engine inputs that determine a Run's state and ordered
// events. Advance this whenever a change can alter results for an existing
// Run's inputs, including how a scene preset resolves those inputs.
inline constexpr int kPhysicsVersion = 8;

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
    // Stellar mass range, in solar masses.
    double minStarMass = 0.035;
    double maxStarMass = 12.0;
    // Central mass range (varied per galaxy).
    double minCentralMass = 1200.0;
    double maxCentralMass = 4800.0;
    // Multipliers for the progenitor-derived blast radius and peak kick.
    // The impulse sets the reference kick in World units per second. The
    // defaults keep a representative collapse local to a few percent of a
    // Galaxy: a 10-unit stock shock reach and 10-unit/s reference impulse.
    double supernovaBlastRadiusFactor = 0.125;
    double supernovaImpulse = 10.0;
    // How long the visual dust cloud lives, in simulation seconds.
    double supernovaRemnantLifetime = 30.0;
    // Place the curated real anchors before procedural fillers (#5).
    bool includeAnchors = true;

    // --- Black holes (#8, #9) -------------------------------------------
    // Form black holes at all. Off is a pure gravity/supernova World.
    bool enableBlackHoles = true;
    // Stellar collapse threshold. A bound stellar merger at or above it forms
    // a roaming black hole carrying the full combined mass; an individual
    // star at or above it leaves a black hole at the end of its life with the
    // separate blackHoleSeedMassFactor retention below. The default sits above
    // the default star-mass ceiling, so one default star never seeds a hole;
    // holes also form when merging dense cores cross
    // denseCoreCollapseMassThreshold (#76).
    double blackHoleStarMassThreshold = 18.0;
    // Fraction of the progenitor's mass retained by the hole at formation.
    double blackHoleSeedMassFactor = 0.5;
    // Event horizon radius per unit of black-hole mass, in World units. The
    // radius is strictly proportional to mass and is shared by central and
    // roaming black holes: the renderer's dark edge and stellar capture use
    // this one value (#78). Calibrated against representative scene sizes:
    // a seeded galaxy central black hole (~1,200-4,800 mass) gets a compact
    // horizon of ~0.6-2.4 World units inside a ~86-unit galaxy radius (up to
    // ~7 for the largest anchor), while a stellar-mass growing hole (~24 mass)
    // has a sub-unit edge whose glow can extend beyond it.
    double blackHoleHorizonScale = 0.0005;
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
    // Legacy whole-Galaxy swallow knob retained for configuration
    // compatibility. Close passes now consume dense cores individually at the
    // event horizon (#79); a galaxy is never swallowed whole.
    double blackHoleGalaxySwallowFactor = 0.35;
    // Upper bound on objects so a pathological World cannot explode.
    std::uint64_t maxBlackHoles = 64;
    // Two merging dense cores stay a dense core below this combined mass and
    // become a central black hole in place at or above it (#76). The default
    // sits above freshly seeded dense-core masses.
    double denseCoreCollapseMassThreshold = 7000.0;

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

    // --- Stellar mergers and run-time galaxy formation (#27, #77) --------
    // Enable bound Stars to merge on contact. Below
    // blackHoleStarMassThreshold the result is a heavier Star that can merge
    // again; at or above it the pair forms a roaming black hole when black
    // holes are enabled and the roaming cap has room.
    bool enableStarMergers = true;
    // Radius of a Star in World units: starContactRadiusMin plus
    // starContactRadiusScale * sqrt(mass). Two Stars are in contact when their
    // centre separation is at most the sum of their radii.
    double starContactRadiusScale = 0.18;
    double starContactRadiusMin = 0.35;
    // Legacy #27 knobs retained for configuration compatibility. Stellar
    // mergers are now local contact events; no cycle-start gate, minimum
    // mass/age or inspiral schedule gates them.
    double starMergerMinMass = 8.0;
    double starMergerRadiusFactor = 0.12;
    double starMergerRadiusMin = 3.0;
    double starMergerInspiralRadiusFactor = 0.55;
    double starMergerInspiralSeconds = 300.0;
    double starMergerMinAgeSeconds = 200.0;
    double starMergerStartSeconds = 200.0;
    // --- Tidal stripping and debris (#81) ---------------------------------
    bool enableTidalStripping = true;
    // Dimensionless multiplier on the tidal-to-binding ratio.
    double tidalStrippingStrength = 1.0;
    // Effective self-binding multiplier: larger values bind a body more
    // tightly and make comparable passes strip less material.
    double tidalSelfBinding = 1.0;
    // Tidal ratio below which a pass removes nothing.
    double tidalStrippingThreshold = 8.0;
    // Accumulated dimensionless exposure at which a body is fully disrupted
    // outside the horizon.
    double tidalDisruptionDose = 1.0;
    // Damage per second at one unit of excess tidal ratio.
    double tidalStrippingRate = 1.0;
    // Apply removed mass to the body and emit one debris burst per this
    // fraction of its original mass.
    double tidalDebrisChunkFraction = 0.25;
    // Debris pieces emitted by one stripping burst.
    std::uint64_t tidalDebrisPieces = 2;
    // Lifetime of a debris piece in simulation seconds; <= 0 keeps it until
    // it leaves the World.
    double debrisLifetimeSeconds = 60.0;
    // Upper bound on live debris pieces. Older pieces become escaped mass.
    std::uint64_t maxDebris = 512;
    // Distance outside the World bounds at which escaping debris is retired.
    double debrisEscapeMargin = 200.0;

    // --- Visible tidal deformation (#82) -----------------------------------
    // A body near a black hole stretches toward it and narrows across that
    // direction. The response starts once the tidal-to-binding ratio exceeds
    // tidalDeformationStartRatio and approaches the full gain over a range of
    // tidalDeformationHalfRatio. Deformation is a render-only projection of
    // the same tidal field that drives stripping; it never changes physics.
    double tidalDeformationStartRatio = 0.25;
    double tidalDeformationHalfRatio = 4.0;
    double tidalDeformationMaxStretch = 3.5;
    double tidalDeformationMinNarrow = 0.35;
};

// Event horizon radius of a black hole in World units. One linear rule serves
// central and roaming black holes; a non-positive mass has zero radius.
double blackHoleHorizonRadius(double mass, const WorldConfig &config);

inline double blackHoleHorizonRadius(const BlackHole &blackHole, const WorldConfig &config)
{
    return blackHoleHorizonRadius(blackHole.mass, config);
}

// Physical contact radius of a Star in World units, used with its neighbour's
// radius to decide whether two Stars touch.
double starContactRadius(double mass, const WorldConfig &config);

// Effective radii for the tidal response (#81/#82), in World units. The
// stellar radius used for display is compressed separately for readability.
double tidalStarRadius(double mass);
double tidalDenseCoreRadius(double mass);

// Physical shock expansion time and the longer visual ring lifetime, both in
// simulated seconds from collapse. The extra tail is presentation-only.
inline constexpr double kShockExpansionSeconds = 0.8;
inline constexpr double kShockVisualSeconds = 1.2;

// A front is anchored at the projected point of collapse in the World.
struct ShockFront {
    std::uint64_t id = 0;
    Vec2 position;
    double radius = 0.0;
    double maxRadius = 0.0;
    double age = 0.0; // simulated seconds since collapse, for presentation
    double peakImpulse = 0.0;
    std::uint64_t ejectaId = 0;
    std::uint64_t sourceRemnantStarId = 0;
    std::set<std::uint64_t> contactedStars;
};

// Presentation-only afterglow of a finished ShockFront. It keeps the ring's
// identity and frozen final reach while fading to zero, never sweeping Stars.
struct ShockGlow {
    std::uint64_t id = 0;
    Vec2 position;
    double radius = 0.0;
    double age = 0.0; // simulated seconds since collapse
};

class World {
public:
    // Create a seeded World from explicit geometry. Invalid geometry yields an
    // empty World. A given geometry, seed and config produce the same World.
    static World generate(const WorldGeometry &geometry, std::uint64_t seed, const WorldConfig &config = {});
    static World generate(const Topology &topology, std::uint64_t seed, const WorldConfig &config = {})
    {
        return generate(topology.worldGeometry(), seed, config);
    }

    // Replace the World's effective extent without creating a new universe
    // (#22). Existing objects, clock, seed, history, RNG state and config are
    // untouched; the new bounds and sizing apply to debris escape, dust pacing
    // and the next cycle. Returns false (changing nothing) for invalid bounds
    // or non-finite/overflowing area or sizing budgets.
    bool refreshGeometry(const WorldGeometry &geometry);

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

    // Recording policy for routine individual Star events (StarFormed,
    // StarCaptured, StarFlung, StarConsumed). Full recording is the default so
    // core, WorldService and FrameProbe callers keep complete histories; the
    // Viewer disables it per World to reduce event volume. The policy only
    // suppresses event append: simulation state, statistics, orbits and the
    // physics version are unchanged. The choice persists across Cycle restarts.
    bool recordRoutineStarEvents() const { return recordRoutineStarEvents_; }
    void setRecordRoutineStarEvents(bool enabled) { recordRoutineStarEvents_ = enabled; }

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
    // Dust removed from Nebulae by star formation, condensation and horizon
    // capture.
    double dustConsumed() const { return initialDust_ - dustRemaining(); }
    // Dust removed specifically by horizon capture (#79).
    double dustCaptured() const { return dustCaptured_; }
    std::uint64_t starsFormed() const { return starsFormed_; }

    // --- Supernovae (#7) --------------------------------------------------
    const std::vector<ShockFront> &shockFronts() const { return shockFronts_; }
    // Presentation-only ring tails for fronts that finished expanding.
    const std::vector<ShockGlow> &shockGlows() const { return shockGlows_; }
    std::uint64_t supernovaCount() const { return supernovaCount_; }
    std::size_t remnantCount() const;

    // --- Black holes (#8, #9) --------------------------------------------
    const std::vector<BlackHole> &blackHoles() const { return blackHoles_; }
    // Mutable access for deterministic tests that plant a roaming hole.
    std::vector<BlackHole> &blackHoles() { return blackHoles_; }
    std::size_t blackHoleCount() const { return blackHoles_.size(); }
    std::uint64_t blackHolesFormed() const { return blackHolesFormed_; }
    // Coalescences of already existing black holes on horizon contact (#80).
    std::uint64_t blackHoleMergers() const { return blackHoleMergers_; }
    std::uint64_t starsConsumed() const { return starsConsumed_; }
    // Dense cores consumed at a black hole horizon (#79). The surviving swarm
    // remains, so galaxiesConsumed() stays zero under the local rules.
    std::uint64_t denseCoresConsumed() const { return denseCoresConsumed_; }
    std::uint64_t galaxiesConsumed() const { return galaxiesConsumed_; }

    // --- Tidal stripping and debris (#81) --------------------------------
    const std::vector<Debris> &debris() const { return debris_; }
    // Mutable access for deterministic tests that plant a piece of debris.
    std::vector<Debris> &debris() { return debris_; }
    std::size_t debrisCount() const { return debris_.size(); }
    // Live mass currently carried by debris pieces.
    double debrisMass() const;
    // Cumulative mass moved from Stars/dense cores into debris.
    double debrisStrippedMass() const { return debrisStrippedMass_; }
    // Cumulative debris mass credited to black holes at horizon crossing.
    double debrisCapturedMass() const { return debrisCapturedMass_; }
    // Cumulative debris mass that escaped, faded or left the World.
    double debrisEscapedMass() const { return debrisEscapedMass_; }
    std::uint64_t tidalStripCount() const { return tidalStripCount_; }
    std::uint64_t tidalDisruptionCount() const { return tidalDisruptionCount_; }
    std::uint64_t debrisCapturedCount() const { return debrisCapturedCount_; }
    std::uint64_t debrisEscapedCount() const { return debrisEscapedCount_; }

    // --- Galaxy encounters (#10) -----------------------------------------
    std::uint64_t galaxyMerges() const { return galaxyMerges_; }
    std::size_t activeEncounterCount() const { return activeEncounters_.size(); }

    // --- Run-time galaxy formation and stellar mergers (#27, #77) ---------
    // Galaxies condensed from nebulae after World generation.
    std::uint64_t galaxiesFormedDuringRun() const { return galaxiesFormedDuringRun_; }
    // Stellar mergers resolved (into a heavier Star or a black hole).
    std::uint64_t starMergers() const { return starMergers_; }

    std::uint64_t starCount() const;
    // Dense cores and central holes still present; a Galaxy whose core was
    // consumed leaves its swarm but no central mass (#79).
    std::size_t centralMassCount() const;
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
    // #7: age and retire supernova dust clouds; their orbital motion shares
    // the swarm gravity fields and integrator in stepSwarms().
    void stepRemnants(double dtSeconds);
    // #10: galaxy bulk motion, encounter tides and merges.
    void stepGalaxyDynamics(double dtSeconds);
    // #7/#8: integrate every swarm and run stellar evolution.
    void stepSwarms(double dtSeconds);
    struct ShockPositions;
    void stepShockFronts(double dtSeconds, std::size_t activeCount,
                         const ShockPositions &previousPositions);
    // #8/#9/#78/#79: drift, feeding, shrinkage and swept horizon capture of
    // Stars, dense cores and Nebula dust for roaming and central black holes.
    void stepBlackHoles(double dtSeconds,
                        const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters);
    // #77: resolve bound contact mergers in deterministic order.
    void stepStarMergers(double dtSeconds);
    // #27: condense a dust-rich nebula into a new dwarf galaxy.
    bool spawnGalaxyFromNebula(std::size_t nebulaIndex);
    void updateBlackHoleHosts();
    // #81: tidal damage accumulation, debris stream motion and accounting.
    struct BlackHoleField {
        std::uint64_t id = 0;
        Vec2 previous;
        Vec2 current;
        Vec2 velocity;
        double mass = 0.0;
        double radius = 0.0;
        BlackHole *hole = nullptr;
        Galaxy *galaxy = nullptr;
    };
    // One piece of a black hole's swept path during this physics step. A
    // coalescence splits the step into pre-contact progenitor segments and a
    // post-contact product segment, each carrying its own horizon radius and
    // owning final BlackHole/Galaxy so capture resolves by earliest contact.
    struct HorizonSegment {
        std::uint64_t horizonId = 0;
        Vec2 start;
        Vec2 end;
        double startTime = 0.0;
        double endTime = 1.0;
        double radius = 0.0;
        bool active = true;
    };
    // Per-step trajectory of one initial central black hole progenitor.
    // Each Galaxy keeps its own independent motion and mass until the unified
    // chronological contact resolver commits a central-black-hole Galaxy merge.
    struct CentralBody {
        std::uint64_t centralId = 0;
        std::uint64_t galaxyId = 0;
        std::uint64_t sourceGalaxyId = 0;
        double mass = 0.0;
        Vec2 startPos;
        Vec2 endPos;
        bool endKnown = false;
    };
    struct HorizonTrajectory {
        std::uint64_t horizonId = 0;
        Vec2 start;
        Vec2 end;
        double startTime = 0.0;
        double endTime = 1.0;
        double radius = 0.0;
        bool active = true;
        BlackHole *hole = nullptr;
        Galaxy *galaxy = nullptr;
        // Conservative swept bounding box (segment extent plus radius) for
        // rejecting distant paths before the exact long-double geometry.
        double minX = 0.0;
        double maxX = 0.0;
        double minY = 0.0;
        double maxY = 0.0;
    };
    struct HorizonHit {
        bool hit = false;
        double time = 0.0;
        Vec2 point;
        double radius = 0.0;
        std::uint64_t horizonId = 0;
        double segmentStart = 0.0;
        BlackHole *hole = nullptr;
        Galaxy *galaxy = nullptr;
    };
    HorizonHit earliestHorizonHit(const Vec2 &previous, const Vec2 &current,
                                  const std::vector<HorizonTrajectory> &trajectories) const;
    void beginCentralTracks(const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters);
    void finalizeCentralEndpoints();
    // Consume any surviving body already inside a published horizon, growing
    // horizons in bounded passes until no further body is covered.
    void reconcileHorizonContainment();
    // Resolve final-boundary containment and horizon contacts after feeding
    // growth, including late debris and births.
    void reconcileFinalHorizonBoundaries();
    void stepTidalStripping(double dtSeconds, const std::vector<BlackHoleField> &targets,
                            const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters);
    bool stepDebris(double dtSeconds, const std::vector<BlackHoleField> &targets,
                    const std::vector<HorizonTrajectory> &trajectories);
    void compactRemovedGalaxies(const std::vector<char> &removed);
    BlackHole *spawnBlackHole(const Star &progenitor, const Galaxy &galaxy);
    BlackHole *spawnBlackHoleAtMass(double mass, const Vec2 &position, const Galaxy &galaxy,
                                    const Vec2 *velocity = nullptr);
    void feedBlackHole(BlackHole &blackHole, double mass, double gainCap);
    // #76/#80: combine two Galaxies into galaxies_[i] in place.
    void mergeGalaxyPair(std::size_t i, std::size_t j, double massA, double massB,
                         double encounterRadius, Vec2 centerA, Vec2 centerB,
                         Vec2 previousVelocityA, Vec2 previousVelocityB, bool physical);
    // #80: resolve horizon-contact coalescence for roaming and central holes.
    // Static boundary mode resolves contacts at current end-of-tick positions
    // without repeating the step's pre-contact paths or emitting trajectories.
    bool coalesceBlackHoles(double dtSeconds,
                            const std::vector<std::pair<std::uint64_t, Vec2>> &previousCenters,
                            std::vector<Vec2> &holePrevious,
                            std::vector<HorizonTrajectory> &trajectories,
                            bool staticBoundary = false);
    // Replace the world with a fresh dust-filled universe if the cycle's
    // endgame collapse has finished (#13).
    void restartUniverse();
    // Append an event unless the recording policy excludes its kind.
    void appendEvent(const Event &event);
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
    std::vector<CentralBody> centralBodies_;
    // #81: tidally stripped debris and per-body tidal exposure.
    std::vector<Debris> debris_;
    struct TidalBodyState {
        double damage = 0.0;
        double originMass = 0.0;
    };
    std::map<std::uint64_t, TidalBodyState> tidalStates_;
    // Ordered pairs of galaxy ids currently inside each other's encounter
    // zone, so a crossing is reported once rather than every step.
    std::vector<Encounter> activeEncounters_;
    // Bounded event log: the newest events, oldest first. Kept across a cycle
    // restart.
    std::vector<Event> events_;
    // Default full recording preserves existing core/service/probe histories.
    bool recordRoutineStarEvents_ = true;
    // Every event ever appended, including those the bound has dropped. This is
    // what an EventCursor counts and what keeps one stable.
    std::uint64_t eventsAppended_ = 0;
    WorldConfig config_;
    Rng rng_{0};
    double initialDust_ = 0.0;
    double dustCaptured_ = 0.0;
    std::uint64_t starsFormed_ = 0;
    std::vector<ShockFront> shockFronts_;
    std::vector<ShockGlow> shockGlows_;
    std::uint64_t supernovaCount_ = 0;
    std::uint64_t blackHolesFormed_ = 0;
    std::uint64_t blackHoleMergers_ = 0;
    std::uint64_t starsConsumed_ = 0;
    std::uint64_t denseCoresConsumed_ = 0;
    std::uint64_t galaxiesConsumed_ = 0;
    std::uint64_t tidalStripCount_ = 0;
    std::uint64_t tidalDisruptionCount_ = 0;
    std::uint64_t debrisCapturedCount_ = 0;
    std::uint64_t debrisEscapedCount_ = 0;
    double debrisStrippedMass_ = 0.0;
    double debrisCapturedMass_ = 0.0;
    double debrisEscapedMass_ = 0.0;
    std::uint64_t galaxyMerges_ = 0;
    std::uint64_t galaxiesFormedDuringRun_ = 0;
    std::uint64_t starMergers_ = 0;
    Cycle cycle_;
};

} // namespace galactic
