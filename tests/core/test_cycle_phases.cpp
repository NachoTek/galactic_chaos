// Ticket #12: one-hour cycle timing, dust-depletion signal, endgame detection.
// Compressed durations keep the run at seconds. Restart is ticket #13.
#include "core/cycle.h"
#include "core/world.h"
#include "test_support.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

struct Recorder {
    std::vector<Event> events;
    std::size_t seen = 0;

    void pump(World &world)
    {
        const std::vector<Event> &all = world.events();
        for (; seen < all.size(); ++seen) {
            events.push_back(all[seen]);
        }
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

bool hasBlackHole(const World &world)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.central.type == CentralMassType::BlackHole) {
            return true;
        }
    }
    return false;
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();
    const std::uint64_t seed = 0xB16B00B5ULL;

    // --- Default cycle is about one hour -----------------------------------
    {
        const CycleConfig defaults;
        CHECK_NEAR(defaults.cycleDurationSeconds, 3600.0, 0.0);
        CHECK_NEAR(defaults.formationStartFraction, 0.10, 0.0);
        CHECK_NEAR(defaults.depletionStartFraction, 0.45, 0.0);
        CHECK_NEAR(defaults.blackHoleStartFraction, 0.70, 0.0);
        CHECK(defaults.collapseDurationSeconds > 0.0);
        CHECK(CyclePhase::DustFilled != CyclePhase::Formation);
        CHECK(std::string(cyclePhaseName(CyclePhase::BlackHoleDominance)) == "black-hole-dominance");

        const World world = World::generate(topology, seed);
        CHECK_NEAR(world.cycle().config().cycleDurationSeconds, 3600.0, 0.0);
        CHECK(world.cyclePhase() == CyclePhase::DustFilled);
        CHECK(world.cycleIndex() == 0);

        const CycleStatus status = world.cycle().status(world);
        CHECK_NEAR(status.dustFraction, 1.0, 1e-9);
        CHECK(!status.dustDepleted);
        CHECK(!status.endgame);
    }

    // --- Compressed phases advance in the documented order -----------------
    {
        WorldConfig config;
        config.cycle.cycleDurationSeconds = 4.0;
        config.cycle.formationStartFraction = 0.25;
        config.cycle.depletionStartFraction = 0.50;
        config.cycle.blackHoleStartFraction = 0.75;
        config.cycle.collapseDurationSeconds = 0.5;
        config.dust.starFormationMeanIntervalSeconds = 0.0; // no dust consumed
        config.cycle.blackHoleDominanceFraction = 1.0;      // condition cannot fire
        // No dust consumption means the drain never triggers; use the safety
        // fallback to exercise the documented backup path in compressed time.
        config.cycle.endgameSafetyHorizonSeconds = 4.0;

        World world = World::generate(topology, seed, config);
        Recorder recorder;

        for (int i = 0; i < 600 && recorder.count(EventKind::EndgameReached) == 0; ++i) {
            world.step();
            recorder.pump(world);
        }

        std::vector<CyclePhase> sequence;
        std::vector<double> times;
        for (const Event &event : recorder.events) {
            if (event.kind != EventKind::CyclePhaseChanged) {
                continue;
            }
            const auto phase = static_cast<CyclePhase>(static_cast<int>(event.mass));
            if (sequence.empty() || sequence.back() != phase) {
                sequence.push_back(phase);
                times.push_back(event.radius);
            }
        }
        CHECK(sequence.size() == 4);
        if (sequence.size() == 4) {
            CHECK(sequence[0] == CyclePhase::Formation);
            CHECK(sequence[1] == CyclePhase::Depletion);
            CHECK(sequence[2] == CyclePhase::BlackHoleDominance);
            CHECK(sequence[3] == CyclePhase::Collapse);
            CHECK_NEAR(times[0], 1.0, 0.02); // 0.25 * 4 s
            CHECK_NEAR(times[1], 2.0, 0.02); // 0.50 * 4 s
            CHECK_NEAR(times[2], 3.0, 0.02); // 0.75 * 4 s
            CHECK_NEAR(times[3], 4.0, 0.02); // horizon
        }

        // No dust consumption => no depletion signal; the horizon ends it.
        CHECK(recorder.count(EventKind::DustDepleted) == 0);
        CHECK(recorder.count(EventKind::EndgameReached) == 1);
        const Event *endgame = recorder.first(EventKind::EndgameReached);
        CHECK(endgame != nullptr);
        if (endgame) {
            CHECK_NEAR(endgame->mass, 4.0, 0.02);
        }
        CHECK(world.cyclePhase() == CyclePhase::Collapse);
        CHECK(world.cycle().endgameReached());
        CHECK(!world.cycle().status(world).dustDepleted);
    }

    // --- Endgame is triggered purely by dust depletion (#26) ---------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000000.0;
        config.dust.starFormationDustCost = 1.0;
        config.dust.starFormationMeanIntervalSeconds = 0.5;
        config.cycle.cycleDurationSeconds = 12.0;
        config.cycle.blackHoleStartFraction = 0.10;
        config.cycle.collapseDurationSeconds = 0.5;
        // Black-hole dominance is no longer required to end the cycle.
        config.cycle.blackHoleDominanceFraction = 1.0;

        std::uint64_t bhSeed = seed;
        while (!hasBlackHole(World::generate(topology, bhSeed, config)) && bhSeed < seed + 100) {
            ++bhSeed;
        }
        World world = World::generate(topology, bhSeed, config);
        CHECK(hasBlackHole(world));

        Recorder recorder;
        bool dustDepletedAtEndgame = false;
        bool endgameBeforeDust = false;
        std::size_t blackHolesAtEndgame = 0;
        double endgameAt = -1.0;
        double dustWhenDepleted = -1.0;
        bool sawDepletion = false;

        for (int i = 0; i < 1200 && recorder.count(EventKind::EndgameReached) == 0; ++i) {
            const std::size_t before = recorder.count(EventKind::EndgameReached);
            world.step();
            recorder.pump(world);
            const bool depleted = world.initialDust() > 0.0
                && world.dustRemaining() <= config.cycle.endgameDustFraction * world.initialDust();
            if (depleted && !sawDepletion) {
                sawDepletion = true;
                dustWhenDepleted = world.dustRemaining();
            }
            if (recorder.count(EventKind::EndgameReached) > before) {
                dustDepletedAtEndgame = depleted;
                endgameAt = world.cycle().elapsedInCycle();
                for (const Galaxy &galaxy : world.galaxies()) {
                    if (galaxy.central.type == CentralMassType::BlackHole) {
                        ++blackHolesAtEndgame;
                    }
                }
            }
            if (!depleted && recorder.count(EventKind::EndgameReached) > 0) {
                endgameBeforeDust = true;
            }
        }

        CHECK(recorder.count(EventKind::DustDepleted) == 1);
        CHECK(sawDepletion);
        CHECK_NEAR(dustWhenDepleted, 0.0, 1e-9);
        CHECK(recorder.count(EventKind::EndgameReached) == 1);
        CHECK(dustDepletedAtEndgame);
        CHECK(!endgameBeforeDust);
        // Ended on the dust condition, before the nominal 12 s target.
        CHECK(endgameAt > 0.0);
        CHECK(endgameAt < config.cycle.cycleDurationSeconds);
        CHECK(blackHolesAtEndgame > 0);

        const Event *endgame = recorder.first(EventKind::EndgameReached);
        CHECK(endgame != nullptr);
        if (endgame) {
            CHECK_NEAR(endgame->mass, endgameAt, 1.0 / 120.0 + 1e-9);
            CHECK(endgame->radius >= 1.0);
            // Dust depletion was signalled before the endgame was declared.
            const Event *depleted = recorder.first(EventKind::DustDepleted);
            CHECK(depleted != nullptr);
            if (depleted) {
                CHECK(depleted->tick <= endgame->tick);
            }
        }
        CHECK(world.cyclePhase() == CyclePhase::Collapse);
    }

    // --- Passing the nominal clock above the dust threshold does NOT collapse
    {
        WorldConfig config;
        config.cycle.cycleDurationSeconds = 4.0;
        config.cycle.collapseDurationSeconds = 0.5;
        // Formation disabled: dust never drains, so the condition stays false.
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        // The safety fallback stays far beyond the window under test.
        config.cycle.endgameSafetyHorizonSeconds = 100.0;

        World world = World::generate(topology, seed, config);
        Recorder recorder;
        for (int i = 0; i < 600; ++i) { // 5 s, past the 4 s nominal clock
            world.step();
            recorder.pump(world);
        }
        CHECK(world.cycle().elapsedInCycle() > config.cycle.cycleDurationSeconds);
        CHECK(world.initialDust() > 0.0);
        CHECK(!world.cycle().status(world).dustDepleted);
        CHECK(recorder.count(EventKind::EndgameReached) == 0);
        CHECK(recorder.count(EventKind::BigBang) == 0);
        CHECK(world.cyclePhase() != CyclePhase::Collapse);

        // With the safety horizon disabled entirely, it still does not end.
        WorldConfig noFallback = config;
        noFallback.cycle.endgameSafetyHorizonSeconds = 0.0;
        World world2 = World::generate(topology, seed, noFallback);
        for (int i = 0; i < 600; ++i) {
            world2.step();
        }
        CHECK(!world2.cycle().endgameReached());
        CHECK(world2.cyclePhase() != CyclePhase::Collapse);
    }

    // --- Dominance threshold is a share of galaxies, not just "any hole" ---
    {
        WorldConfig config;
        config.cycle.blackHoleDominanceFraction = 1.0;
        World world = World::generate(topology, seed, config);
        const CycleStatus status = world.cycle().status(world);
        CHECK(status.galaxyCount > 1);
        CHECK(status.blackHoleCount < status.galaxyCount);
        CHECK(!status.blackHolesDominate);
    }

    return gctest::report("core-cycle-phases");
}
