// Tickets #12 and #13: one-hour cycle timing, endgame detection, collapse and
// big-bang restart. Compressed durations keep the tests at seconds, not hours.
#include "core/cycle.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

// Collects every event the World appends, in order. It tracks its place with
// the log's cursor, which stays put when the bounded log drops old events.
struct Recorder {
    std::vector<Event> events;
    World::EventCursor cursor = 0;

    void pump(World &world)
    {
        for (const Event &event : world.eventsSince(cursor)) {
            events.push_back(event);
        }
        cursor = world.eventCursor();
    }

    std::size_t count(EventKind kind) const
    {
        std::size_t n = 0;
        for (const Event &event : events) {
            if (event.kind == kind) {
                ++n;
            }
        }
        return n;
    }

    const Event *first(EventKind kind) const
    {
        for (const Event &event : events) {
            if (event.kind == kind) {
                return &event;
            }
        }
        return nullptr;
    }
};

WorldConfig compressedConfig()
{
    WorldConfig config;
    config.cycle.cycleDurationSeconds = 4.0;
    config.cycle.formationStartFraction = 0.25;
    config.cycle.depletionStartFraction = 0.50;
    config.cycle.blackHoleStartFraction = 0.75;
    config.cycle.collapseDurationSeconds = 0.5;
    // No dust is consumed here: this config exercises the phase timeline and
    // the dust-triggered endgame contract (#26); it never ends by the horizon.
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.cycle.endgameSafetyHorizonSeconds = 4.0;
    // No galaxy is guaranteed to be a black hole; require all of them so the
    // dominance reporting stays distinct from the trigger.
    config.cycle.blackHoleDominanceFraction = 1.0;
    return config;
}

bool hasBlackHole(const World &world)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.central.type == CentralMassType::BlackHole) {
            return true;
        }
    }
    return false;
}

// Mean star distance to the nearest black-hole central mass. Used to show the
// endgame collapse actually pulls matter inward.
double meanStarDistanceToBlackHole(const World &world)
{
    std::vector<Vec2> holes;
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.central.type == CentralMassType::BlackHole) {
            holes.push_back(galaxy.central.position);
        }
    }
    if (holes.empty()) {
        return 0.0;
    }
    double total = 0.0;
    std::uint64_t stars = 0;
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            double best = 1e300;
            for (const Vec2 &hole : holes) {
                best = std::min(best, (star.position - hole).length());
            }
            total += best;
            ++stars;
        }
    }
    return stars > 0 ? total / static_cast<double>(stars) : 0.0;
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();
    const std::uint64_t seed = 0xB16B00B5ULL;

    // --- Default timing is about one hour ----------------------------------
    {
        const CycleConfig defaults;
        CHECK_NEAR(defaults.cycleDurationSeconds, 3600.0, 0.0);
        const World world = World::generate(topology, seed);
        CHECK_NEAR(world.cycle().config().cycleDurationSeconds, 3600.0, 0.0);
        CHECK(world.cyclePhase() == CyclePhase::DustFilled);
        CHECK(world.cycleIndex() == 0);
    }

    // --- Compressed phases advance in the documented order -----------------
    {
        WorldConfig config = compressedConfig();
        World world = World::generate(topology, seed, config);
        Recorder recorder;

        CHECK(world.cyclePhase() == CyclePhase::DustFilled);
        for (int i = 0; i < 600 && recorder.count(EventKind::BigBang) == 0; ++i) {
            world.step();
            recorder.pump(world);
        }

        std::vector<CyclePhase> sequence;
        for (const Event &event : recorder.events) {
            if (event.kind != EventKind::CyclePhaseChanged) {
                continue;
            }
            const auto phase = static_cast<CyclePhase>(static_cast<int>(event.mass));
            if (sequence.empty() || sequence.back() != phase) {
                sequence.push_back(phase);
            }
        }
        CHECK(sequence.size() == 3);
        if (sequence.size() == 3) {
            CHECK(sequence[0] == CyclePhase::Formation);
            CHECK(sequence[1] == CyclePhase::Depletion);
            CHECK(sequence[2] == CyclePhase::BlackHoleDominance);
        }

        // Phases land on the configured fractions of the compressed cycle.
        std::vector<double> phaseTimes;
        for (const Event &event : recorder.events) {
            if (event.kind == EventKind::CyclePhaseChanged) {
                phaseTimes.push_back(event.radius); // cycle time at the change
            }
        }
        CHECK(phaseTimes.size() == 3);
        if (phaseTimes.size() == 3) {
            CHECK_NEAR(phaseTimes[0], 0.25 * 4.0, 0.02); // Formation
            CHECK_NEAR(phaseTimes[1], 0.50 * 4.0, 0.02); // Depletion
            CHECK_NEAR(phaseTimes[2], 0.75 * 4.0, 0.02); // BlackHoleDominance
        }

        // No dust change: crossing the safety horizon reports a stall and does
        // not end the cycle (#26, DK ruling). No BigBang, same universe.
        CHECK(recorder.count(EventKind::DustDepleted) == 0);
        CHECK(recorder.count(EventKind::EndgameReached) == 0);
        CHECK(recorder.count(EventKind::BigBang) == 0);
        CHECK(!world.cycle().endgameReached());
        CHECK(world.cycle().status(world).stalled);
        CHECK(world.cycleIndex() == 0);
    }

    // --- Restart when dust depletes ---------------------------------------
    {
        WorldConfig config = compressedConfig();
        config.cycle.endgameDustFraction = 1.0; // any remaining dust is spent
        config.cycle.collapseDurationSeconds = 0.5;
        World world = World::generate(topology, seed, config);
        Recorder recorder;
        for (int i = 0; i < 600 && recorder.count(EventKind::BigBang) == 0; ++i) {
            world.step();
            recorder.pump(world);
        }
        CHECK(recorder.count(EventKind::EndgameReached) == 1);
        CHECK(recorder.count(EventKind::BigBang) == 1);
        CHECK(world.cycleIndex() == 1);
        CHECK(world.seed() == deriveCycleSeed(seed, 1));
        CHECK(world.cyclePhase() == CyclePhase::DustFilled);
        CHECK(world.initialDust() > 0.0);
        CHECK_NEAR(world.dustRemaining(), world.initialDust(), 1e-9);
        CHECK(world.starCount() > 0);
        CHECK(world.tick() > 0); // the authority clock keeps running
    }

    // --- Endgame is triggered by dust depletion (#26) ---------------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000000.0;
        config.dust.starFormationDustCost = 1.0;
        config.dust.starFormationMeanIntervalSeconds = 0.5;
        config.cycle.cycleDurationSeconds = 12.0;
        config.cycle.formationStartFraction = 0.05;
        config.cycle.depletionStartFraction = 0.15;
        config.cycle.blackHoleStartFraction = 0.10;
        config.cycle.collapseDurationSeconds = 0.5;
        // Any single black hole dominating is enough (the share threshold is
        // zero), but at least one must exist.
        config.cycle.blackHoleDominanceFraction = 0.0;

        std::uint64_t bhSeed = seed;
        {
            World probe = World::generate(topology, bhSeed, config);
            while (!hasBlackHole(probe) && bhSeed < seed + 100) {
                ++bhSeed;
                probe = World::generate(topology, bhSeed, config);
            }
            CHECK(hasBlackHole(probe));
        }

        World world = World::generate(topology, bhSeed, config);
        Recorder recorder;

        bool sawDustDepleted = false;
        bool endgameDustDepleted = false;
        bool restartObserved = false;
        double dustAtDepletion = -1.0;
        std::size_t blackHolesAtEndgame = 0;
        double endgameAt = -1.0;
        std::uint64_t restartTick = 0;

        for (int i = 0; i < 2400; ++i) { // up to 20 s
            const std::size_t endgameBefore = recorder.count(EventKind::EndgameReached);
            const std::size_t bangBefore = recorder.count(EventKind::BigBang);
            world.step();
            recorder.pump(world);

            const bool depleted = world.initialDust() > 0.0
                && world.dustRemaining() <= config.cycle.endgameDustFraction * world.initialDust();
            if (depleted && !sawDustDepleted) {
                sawDustDepleted = true;
                dustAtDepletion = world.dustRemaining();
            }

            if (recorder.count(EventKind::EndgameReached) > endgameBefore) {
                // Snapshot the inputs at the moment the endgame is declared.
                endgameDustDepleted = depleted;
                endgameAt = world.cycle().elapsedInCycle();
                blackHolesAtEndgame = 0;
                for (const Galaxy &galaxy : world.galaxies()) {
                    if (galaxy.central.type == CentralMassType::BlackHole) {
                        ++blackHolesAtEndgame;
                    }
                }
            }

            if (recorder.count(EventKind::BigBang) > bangBefore) {
                restartObserved = true;
                restartTick = world.tick();
                break;
            }
        }

        CHECK(recorder.count(EventKind::DustDepleted) == 1);
        CHECK(sawDustDepleted);
        CHECK(recorder.count(EventKind::EndgameReached) == 1);
        CHECK(endgameDustDepleted); // dust must be gone before the endgame
        CHECK(endgameAt > 0.0);
        CHECK(recorder.count(EventKind::BigBang) == 1);
        CHECK(restartObserved);
        CHECK(restartTick > 0);
        CHECK(blackHolesAtEndgame > 0);

        // The collapse lasted the configured duration, not the whole cycle.
        const Event *endgame = recorder.first(EventKind::EndgameReached);
        CHECK(endgame != nullptr);
        if (endgame) {
            CHECK(endgame->mass < config.cycle.cycleDurationSeconds);
            CHECK(endgame->radius >= 1.0); // black-hole count at the endgame
            const Event *bang = recorder.first(EventKind::BigBang);
            CHECK(bang != nullptr);
            if (bang) {
                CHECK(bang->tick > endgame->tick);
                CHECK_NEAR(static_cast<double>(bang->tick - endgame->tick) * (1.0 / 120.0),
                           0.5, 1.0 / 60.0);
            }
        }

        // The restarted universe is fresh: dust refilled, objects re-placed.
        CHECK(world.cycleIndex() == 1);
        CHECK(world.seed() == deriveCycleSeed(bhSeed, 1));
        CHECK_NEAR(world.dustRemaining(), world.initialDust(), 1e-9);
        CHECK(world.initialDust() > 0.0);
        CHECK(world.starCount() > 0);
        CHECK(world.cyclePhase() == CyclePhase::DustFilled);
    }

    // --- The endgame collapse pulls remaining matter inward ----------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000000.0;
        config.dust.starFormationDustCost = 1.0;
        config.dust.starFormationMeanIntervalSeconds = 0.5;
        config.cycle.cycleDurationSeconds = 12.0;
        config.cycle.blackHoleStartFraction = 0.10;
        config.cycle.collapseDurationSeconds = 0.5;
        config.cycle.blackHoleDominanceFraction = 0.0;

        std::uint64_t bhSeed = seed;
        while (!hasBlackHole(World::generate(topology, bhSeed, config)) && bhSeed < seed + 100) {
            ++bhSeed;
        }
        World world = World::generate(topology, bhSeed, config);
        Recorder recorder;

        for (int i = 0; i < 2400 && recorder.count(EventKind::EndgameReached) == 0; ++i) {
            world.step();
            recorder.pump(world);
        }
        CHECK(recorder.count(EventKind::EndgameReached) == 1);
        CHECK(world.cyclePhase() == CyclePhase::Collapse);
        const double atEndgame = meanStarDistanceToBlackHole(world);
        CHECK(atEndgame > 0.0);

        double beforeRestart = atEndgame;
        double previous = atEndgame;
        std::uint64_t consumed = world.starsConsumed();
        for (int i = 0; i < 2400 && recorder.count(EventKind::BigBang) == 0; ++i) {
            world.step();
            recorder.pump(world);
            if (recorder.count(EventKind::BigBang) == 0) {
                const double distance = meanStarDistanceToBlackHole(world);
                // Horizon capture removes the nearest Stars, which can raise
                // the mean distance of those that remain; on ticks without a
                // removal, collapse still pulls every Star inward.
                if (world.starsConsumed() == consumed) {
                    CHECK(distance <= previous + 1e-9);
                }
                consumed = world.starsConsumed();
                previous = distance;
                beforeRestart = distance;
            }
        }
        CHECK(recorder.count(EventKind::BigBang) == 1);
        // Matter has fallen toward the black hole over the collapse.
        CHECK(beforeRestart < atEndgame);
    }

    // --- Same seed => identical phase/endgame/restart sequence --------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000000.0;
        config.dust.starFormationDustCost = 1.0;
        config.dust.starFormationMeanIntervalSeconds = 0.5;
        config.cycle.cycleDurationSeconds = 6.0;
        config.cycle.blackHoleStartFraction = 0.2;
        config.cycle.collapseDurationSeconds = 0.5;
        config.cycle.blackHoleDominanceFraction = 0.0;

        std::uint64_t s = 4242;
        while (!hasBlackHole(World::generate(topology, s, config))) {
            ++s;
        }

        World a = World::generate(topology, s, config);
        World b = World::generate(topology, s, config);
        Recorder ra;
        Recorder rb;
        for (int i = 0; i < 2400; ++i) { // two compressed cycles
            a.step();
            b.step();
            ra.pump(a);
            rb.pump(b);
        }
        CHECK(a.stateDigest() == b.stateDigest());
        CHECK(ra.events.size() == rb.events.size());
        CHECK(ra.count(EventKind::BigBang) == rb.count(EventKind::BigBang));
        CHECK(ra.count(EventKind::BigBang) >= 1);
        CHECK(a.cycleIndex() == b.cycleIndex());
        CHECK(a.seed() == b.seed());
        for (std::size_t i = 0; i < ra.events.size() && i < rb.events.size(); ++i) {
            CHECK(ra.events[i].kind == rb.events[i].kind);
            CHECK(ra.events[i].tick == rb.events[i].tick);
            CHECK(ra.events[i].objectId == rb.events[i].objectId);
            CHECK_NEAR(ra.events[i].mass, rb.events[i].mass, 0.0);
        }
        // Sequence of cycle events is the same non-empty list.
        CHECK(ra.count(EventKind::CyclePhaseChanged) == rb.count(EventKind::CyclePhaseChanged));
        CHECK(ra.count(EventKind::EndgameReached) == rb.count(EventKind::EndgameReached));
    }

    // --- A fresh service lifetime starts a fresh universe -------------------
    {
        World run = World::generate(topology, seed);
        for (int i = 0; i < 500; ++i) {
            run.step();
        }
        // A new lifetime (new World for the service) does not inherit state.
        World fresh = World::generate(topology, seed);
        CHECK(fresh.tick() == 0);
        CHECK_NEAR(fresh.elapsedSeconds(), 0.0, 0.0);
        CHECK(fresh.cycleIndex() == 0);
        CHECK(fresh.cyclePhase() == CyclePhase::DustFilled);
        CHECK_NEAR(fresh.dustRemaining(), fresh.initialDust(), 0.0);
        CHECK(fresh.starsFormed() == 0);
        World freshAgain = World::generate(topology, seed);
        CHECK(fresh.stateDigest() == freshAgain.stateDigest());
    }

    // --- Seed derivation is deterministic and distinct per cycle ------------
    {
        CHECK(deriveCycleSeed(seed, 0) == seed);
        CHECK(deriveCycleSeed(seed, 1) == deriveCycleSeed(seed, 1));
        CHECK(deriveCycleSeed(seed, 1) != deriveCycleSeed(seed, 2));
        CHECK(deriveCycleSeed(seed, 1) != seed);
        CHECK(deriveCycleSeed(seed + 1, 1) != deriveCycleSeed(seed, 1));
    }

    return gctest::report("core-cycle-endgame");
}
