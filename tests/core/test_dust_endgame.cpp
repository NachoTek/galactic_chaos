// Tickets #26 and #27: the dust-triggered endgame, run-time galaxy formation
// and massive-star mergers as the primary early source of black holes.
//
// The five-seed "probe" at the end runs the shipped defaults on one 1920x1080
// display and prints a distribution table (end time, dust at end, holes,
// mergers, galaxies). It is intentionally an integration test: it proves the
// default economy actually depletes and that cycle length varies with the
// seeded randomness.
#include "core/cycle.h"
#include "core/world.h"
#include "test_support.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

// The built-in service default topology (two adjacent 1920x1080 outputs). The
// default pacing is calibrated on this ~80-object scene.
Topology defaultTopology()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0}});
}

std::size_t countKind(const World &world, EventKind kind)
{
    std::size_t n = 0;
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            ++n;
        }
    }
    return n;
}

const Event *firstKind(const World &world, EventKind kind)
{
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            return &event;
        }
    }
    return nullptr;
}

bool hasId(const Galaxy &galaxy, std::uint64_t id)
{
    for (const Star &star : galaxy.stars) {
        if (star.id == id) {
            return true;
        }
    }
    return false;
}

struct ProbeRow {
    std::uint64_t seed = 0;
    double endSeconds = 0.0;
    double dustFractionAtEnd = 0.0;
    std::size_t holes = 0;
    std::uint64_t mergers = 0;
    std::size_t galaxies = 0;
    std::uint64_t galaxiesFormed = 0;
    double firstHoleSeconds = -1.0;
    bool firstHoleFromMerger = false;
    bool firstHoleFromCentralCollapse = false;
};

// Step a default World until its endgame is declared. Returns false if it did
// not end inside maxSeconds.
bool runToEndgame(const Topology &topology, std::uint64_t seed, const WorldConfig &config, double maxSeconds,
                  ProbeRow *row, World *outWorld = nullptr)
{
    World world = World::generate(topology, seed, config);
    const std::size_t initialGalaxies = world.galaxies().size();
    row->seed = seed;

    bool sawEndgame = false;
    double firstHole = -1.0;
    bool firstHoleFromMerger = false;
    bool firstHoleFromCentralCollapse = false;
    const int maxSteps = static_cast<int>(maxSeconds * 120.0);
    // The reader's place in the log. A cursor, not a vector index: the bounded
    // log drops old events, which would shift an index.
    World::EventCursor eventCursor = world.eventCursor();
    for (int i = 0; i < maxSteps; ++i) {
        const std::uint64_t holesBefore = world.blackHolesFormed();
        world.step();
        if (firstHole < 0.0 && world.blackHolesFormed() > holesBefore) {
            firstHole = world.cycle().elapsedInCycle();
            bool sawStarMerger = false;
            bool classifiedFirstBirth = false;
            for (const Event &event : world.eventsSince(eventCursor)) {
                if (event.kind == EventKind::StarMerged) {
                    sawStarMerger = true;
                    continue;
                }
                if (event.kind != EventKind::BlackHoleFormed || classifiedFirstBirth) {
                    continue;
                }
                classifiedFirstBirth = true;
                bool isCentralMass = false;
                for (const Galaxy &galaxy : world.galaxies()) {
                    isCentralMass = isCentralMass || galaxy.central.id == event.objectId;
                }
                if (isCentralMass) {
                    firstHoleFromCentralCollapse = true;
                } else {
                    firstHoleFromMerger = sawStarMerger;
                }
            }
        }
        eventCursor = world.eventCursor();
        if (world.cycle().endgameReached()) {
            sawEndgame = true;
            break;
        }
    }
    if (!sawEndgame) {
        return false;
    }

    const CycleStatus status = world.cycle().status(world);
    row->endSeconds = world.cycle().elapsedInCycle();
    row->dustFractionAtEnd = status.dustFraction;
    row->holes = world.blackHoleCount();
    row->mergers = world.starMergers();
    row->galaxies = world.galaxies().size();
    row->galaxiesFormed = world.galaxiesFormedDuringRun();
    row->firstHoleSeconds = firstHole;
    row->firstHoleFromMerger = firstHoleFromMerger;
    row->firstHoleFromCentralCollapse = firstHoleFromCentralCollapse;

    if (outWorld != nullptr) {
        *outWorld = std::move(world);
    }
    (void)initialGalaxies;
    return true;
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();

    // --- #26: the safety horizon reports a stall; it never ends the cycle ----
    // DK ruled that the dust quantity is the trigger. Crossing the safety
    // horizon with dust still above the threshold must leave the cycle running
    // and raise CycleStatus::stalled, not fabricate a collapse.
    {
        WorldConfig wc;
        World w = World::generate(topology, 4242, wc);
        CycleConfig cc;
        cc.endgameDustFraction = 0.0;      // unreachable while any dust remains
        cc.endgameSafetyHorizonSeconds = 1.0;
        Cycle cycle(cc);
        cycle.advance(1.5, w);
        const CycleStatus st = cycle.status(w);
        CHECK(!cycle.endgameReached());
        CHECK(st.stalled);
        CHECK(st.phase != CyclePhase::Collapse);
        CHECK(st.dustFraction > cc.endgameDustFraction);
    }

    // --- Star-star mergers collapse the pair into a black hole (#27) ------
    {
        WorldConfig config;
        config.starMergerStartSeconds = 0.0;
        config.starMergerMinAgeSeconds = 0.0;
        config.dust.starFormationMeanIntervalSeconds = 0.0; // isolate the merger
        World world = World::generate(topology, 77, config);
        Galaxy &galaxy = world.galaxies().front();

        const std::uint64_t idA = 900001;
        const std::uint64_t idB = 900002;
        const double combined = 19.0;
        // Stay outside the seeded central black hole's horizon (#80), so the
        // stellar merger produces a distinct roaming hole to observe here.
        const Vec2 origin = galaxy.center + Vec2{30.0, 0.0};
        Star a;
        a.id = idA;
        a.mass = 9.5;
        a.age = 200.0;
        a.position = origin;
        a.lifeExpectancy = 1.0e9;
        Star b;
        b.id = idB;
        b.mass = 9.5;
        b.age = 200.0;
        b.position = origin + Vec2{1.0, 0.0};
        b.lifeExpectancy = 1.0e9;
        galaxy.stars.push_back(a);
        galaxy.stars.push_back(b);

        const std::size_t holesBefore = world.blackHoleCount();
        world.step();

        CHECK(world.starMergers() >= 1);
        CHECK(world.blackHoleCount() > holesBefore);
        CHECK(!hasId(world.galaxies().front(), idA));
        CHECK(!hasId(world.galaxies().front(), idB));
        const Event *merged = firstKind(world, EventKind::StarMerged);
        CHECK(merged != nullptr);
        if (merged != nullptr) {
            CHECK_NEAR(merged->mass, combined, 1e-9);
        }
        const Event *formed = firstKind(world, EventKind::BlackHoleFormed);
        CHECK(formed != nullptr);
        if (formed != nullptr && merged != nullptr) {
            CHECK(formed->tick == merged->tick); // same collapse
        }
    }

    // --- A dust-rich nebula condenses into a new galaxy during the run -----
    {
        WorldConfig config;
        config.dust.maxNebulae = 1;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 2000.0;
        config.dust.starFormationMeanIntervalSeconds = 0.5;
        config.dust.galaxyFormationMinInitialDust = 200.0;
        config.cycle.collapseDurationSeconds = 1000.0; // no restart in-window
        config.enableStarMergers = false;

        World world = World::generate(topology, 5, config);
        const std::size_t initialGalaxies = world.galaxies().size();
        CHECK(world.nebulae().size() == 1);
        CHECK(world.nebulae().front().initialDust >= config.dust.galaxyFormationMinInitialDust);

        for (int i = 0; i < 5000 && world.galaxiesFormedDuringRun() == 0; ++i) {
            world.step();
        }
        CHECK(world.galaxiesFormedDuringRun() == 1);
        CHECK(world.galaxies().size() == initialGalaxies + 1);
        CHECK(countKind(world, EventKind::GalaxyFormed) == 1);
        CHECK(world.nebulae().front().galaxySeeded);

        const Galaxy &formed = world.galaxies().back();
        CHECK(formed.central.mass > 0.0);
        CHECK(!formed.stars.empty());
        CHECK(formed.radius > 0.0);
        // The condensation spent real dust, never created it.
        CHECK(world.dustRemaining() < world.initialDust());
    }

    // --- Visual prototype starter Stars share the newborn Galaxy's motion --
    {
        WorldConfig config;
        config.visualPrototype = true;
        config.enableGalaxyDynamics = false;
        config.enableBlackHoles = false;
        config.enableStarMergers = false;
        config.dust.maxNebulae = 1;
        config.dust.galaxyFormationMinInitialDust = 0.0;
        config.dust.galaxyFormationDustFraction = 1.0;
        config.dust.starFormationMeanIntervalSeconds = 1e-6;

        World world = World::generate(topology, 5, config);
        const Vec2 bulkVelocity{1000.0, -600.0};
        for (Galaxy &galaxy : world.galaxies()) {
            galaxy.velocity = bulkVelocity;
        }
        world.step();

        CHECK(world.galaxiesFormedDuringRun() == 1);
        const Galaxy &formed = world.galaxies().back();
        CHECK_NEAR((formed.velocity - bulkVelocity).length(), 0.0, 1e-9);
        CHECK(!formed.stars.empty());
        const double escapeSpeed = std::sqrt(2.0 * kGravitationalConstant * formed.central.mass / formed.radius);
        for (const Star &star : formed.stars) {
            CHECK((star.velocity - formed.velocity).length() < escapeSpeed);
        }
    }

    // --- Same seed => same new-mechanic state (determinism) ----------------
    {
        WorldConfig config;
        config.dust.maxNebulae = 1;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 2000.0;
        config.dust.starFormationMeanIntervalSeconds = 0.5;
        World a = World::generate(topology, 4242, config);
        World b = World::generate(topology, 4242, config);
        for (int i = 0; i < 8000; ++i) {
            a.step();
            b.step();
        }
        CHECK(a.stateDigest() == b.stateDigest());
        CHECK(a.starMergers() == b.starMergers());
        CHECK(a.galaxiesFormedDuringRun() == b.galaxiesFormedDuringRun());
        CHECK(a.galaxiesFormedDuringRun() >= 1);
    }

    // --- Five-seed default probe (#26/#27 acceptance) ---------------------
    {
        const Topology probeTopology = defaultTopology();
        const WorldConfig config; // shipped defaults
        const std::uint64_t seeds[5] = {0x5EEDULL, 104729ULL, 20261210ULL, 8675309ULL, 424242ULL};
        std::vector<ProbeRow> rows;
        rows.reserve(5);

        for (std::uint64_t seed : seeds) {
            ProbeRow row;
            const bool ended = runToEndgame(probeTopology, seed, config, 9000.0, &row);
            CHECK(ended); // the dust condition must fire, not the safety horizon
            if (!ended) {
                continue;
            }
            rows.push_back(row);

            CHECK(row.endSeconds > 0.0);
            CHECK(row.endSeconds < config.cycle.endgameSafetyHorizonSeconds);
            CHECK(row.dustFractionAtEnd <= config.cycle.endgameDustFraction + 1e-9);
            CHECK(row.mergers <= 20); // bounded per hour at defaults
            CHECK(row.galaxiesFormed >= 1); // galaxies form during the run
            // A birth follows local collapse, never a cycle or run clock: the
            // first hole comes from a star merger or a dense-core collapse
            // (#76), and can arrive early if that encounter happens early.
            if (row.firstHoleSeconds > 0.0) {
                CHECK(row.firstHoleFromMerger || row.firstHoleFromCentralCollapse);
            }
        }

        // Determinism of the whole arc for one seed.
        {
            ProbeRow again;
            const bool ended = runToEndgame(probeTopology, seeds[0], config, 9000.0, &again);
            CHECK(ended);
            if (ended && !rows.empty()) {
                CHECK_NEAR(again.endSeconds, rows[0].endSeconds, 0.0);
            }
        }

        // Local contact mergers can form a first hole early in the Cycle (no
        // 180 s start gate), and at least one qualifying dense-core merger
        // collapses early (#76).

        std::uint64_t totalMergers = 0;
        int mergerFirstHoles = 0;
        int centralFirstHoles = 0;
        for (const ProbeRow &row : rows) {
            totalMergers += row.mergers;
            if (row.firstHoleFromMerger) {
                ++mergerFirstHoles;
                CHECK(row.firstHoleSeconds > 0.0);
            }
            if (row.firstHoleFromCentralCollapse) {
                ++centralFirstHoles;
            }
            CHECK(row.firstHoleSeconds < 0.0 || row.firstHoleSeconds > 0.0);
        }
        CHECK(totalMergers > 0);
        CHECK(mergerFirstHoles >= 1);
        CHECK(centralFirstHoles >= 1);

        std::printf("seed            end_s  dust_end   holes  mergers  galaxies  +formed  first_hole_s  from_merger  from_core\n");
        for (const ProbeRow &row : rows) {
            std::printf("%-14llu %6.1f  %7.4f  %5zu  %7llu  %8zu  %7llu  %12.1f  %11d  %9d\n",
                        static_cast<unsigned long long>(row.seed), row.endSeconds, row.dustFractionAtEnd, row.holes,
                        static_cast<unsigned long long>(row.mergers), row.galaxies,
                        static_cast<unsigned long long>(row.galaxiesFormed), row.firstHoleSeconds,
                        row.firstHoleFromMerger ? 1 : 0, row.firstHoleFromCentralCollapse ? 1 : 0);
        }
    }

    return gctest::report("core-dust-endgame");
}
