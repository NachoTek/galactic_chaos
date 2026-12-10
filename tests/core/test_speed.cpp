// Ticket #11: runtime debug speed control.
//
// Speed is a pacing multiplier: the same number of logical fixed steps must
// reach the same World state digest at 0.25x, 1x, 8x and 60x, while the number
// of steps run per second of real time scales with the multiplier.
#include "core/speed.h"
#include "core/world.h"
#include "test_support.h"

#include <cstdint>
#include <vector>

using namespace galactic;

namespace {

Topology twoDisplays()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0}});
}

// Drive a World with a SpeedControl at `speed` over `realSeconds` of real time,
// then finish with direct fixed steps until `targetSteps` logical steps have
// run. Returns the digest.
std::uint64_t runAtSpeed(double speed, double realSeconds, int targetSteps, std::uint64_t seed,
                         int &stepsFromController)
{
    World world = World::generate(twoDisplays(), seed);
    SpeedControl control(speed);
    CHECK(control.speed() == speed);

    // Uneven real-time chunks, like a real frame loop.
    const double chunks[] = {1.0 / 144.0, 1.0 / 37.0, 1.0 / 250.0, 1.0 / 60.0, 1.0 / 90.0};
    double elapsed = 0.0;
    int chunkIndex = 0;
    stepsFromController = 0;
    while (elapsed < realSeconds && world.tick() < static_cast<std::uint64_t>(targetSteps)) {
        const double dt = chunks[chunkIndex++ % 5];
        elapsed += dt;
        int steps = control.advance(dt);
        // Never exceed the target so every speed runs the same step count.
        if (world.tick() + static_cast<std::uint64_t>(steps) > static_cast<std::uint64_t>(targetSteps)) {
            steps = targetSteps - static_cast<int>(world.tick());
        }
        for (int i = 0; i < steps; ++i) {
            world.step();
        }
        stepsFromController += steps;
    }
    while (world.tick() < static_cast<std::uint64_t>(targetSteps)) {
        world.step();
    }
    return world.stateDigest();
}

} // namespace

int main()
{
    const Topology topology = twoDisplays();
    const std::uint64_t seed = 0x5EEDULL;
    const int targetSteps = 900; // 7.5 simulated seconds at 1/120 s

    // --- Same logical steps => same state at every speed --------------------
    std::uint64_t reference = 0;
    const double speeds[] = {0.25, 1.0, 8.0, 60.0};
    for (double speed : speeds) {
        int controllerSteps = 0;
        const std::uint64_t digest = runAtSpeed(speed, 30.0, targetSteps, seed, controllerSteps);
        if (reference == 0) {
            reference = digest;
        }
        CHECK(digest == reference);
        CHECK(controllerSteps > 0);
    }

    // A direct run (no speed control) with the same step count matches too.
    {
        World direct = World::generate(topology, seed);
        for (int i = 0; i < targetSteps; ++i) {
            direct.step();
        }
        CHECK(direct.stateDigest() == reference);
    }

    // --- Pacing scales with speed ------------------------------------------
    {
        SpeedControl slow(0.25);
        SpeedControl normal(1.0);
        SpeedControl fast(8.0);
        SpeedControl insane(60.0);
        const double oneSecond = 1.0;
        CHECK(slow.advance(oneSecond) == 30);   // 120 * 0.25
        CHECK(normal.advance(oneSecond) == 120);
        CHECK(fast.advance(oneSecond) == 960);
        CHECK(insane.advance(oneSecond) == 7200);
        CHECK(slow.totalSteps() == 30);
        CHECK(normal.totalSteps() == 120);
    }

    // Fractional real time is accumulated, never rounded per call: 8 calls of
    // 1/960 s at 1x still produce exactly one 1/120 s step.
    {
        SpeedControl control(1.0);
        int steps = 0;
        for (int i = 0; i < 8; ++i) {
            steps += control.advance(1.0 / 960.0);
        }
        CHECK(steps == 1);
    }

    // --- Runtime speed change takes effect on the next advance -------------
    {
        World changed = World::generate(topology, seed);
        SpeedControl control(1.0);
        int first = control.advance(1.0);
        for (int i = 0; i < first; ++i) {
            changed.step();
        }
        CHECK(changed.tick() == 120);

        CHECK(control.setSpeed(8.0));
        CHECK(control.speed() == 8.0);
        int second = control.advance(1.0);
        for (int i = 0; i < second; ++i) {
            changed.step();
        }
        CHECK(changed.tick() == 120U + 960U);

        // The state after 1080 logical steps does not depend on how the speed
        // was scheduled to get there.
        World direct = World::generate(topology, seed);
        for (int i = 0; i < 1080; ++i) {
            direct.step();
        }
        CHECK(changed.stateDigest() == direct.stateDigest());

        // Change back down at runtime, same rule.
        CHECK(control.setSpeed(0.5));
        int third = control.advance(1.0);
        CHECK(third == 60);
    }

    // --- Invalid speeds are rejected and leave pacing untouched ------------
    {
        SpeedControl control(2.0);
        CHECK(!control.setSpeed(0.0));
        CHECK(!control.setSpeed(-1.0));
        CHECK(!control.setSpeed(1.0e9));
        CHECK(control.speed() == 2.0);
        CHECK(control.advance(1.0) == 240);
    }

    // --- Timestep is fixed, never scaled by the multiplier -----------------
    {
        CHECK_NEAR(SpeedControl(60.0).fixedTimestepSeconds(), kFixedTimestepSeconds, 0.0);
        CHECK_NEAR(SpeedControl(0.25).fixedTimestepSeconds(), kFixedTimestepSeconds, 0.0);
    }

    // A catch-up burst is bounded by maxSteps instead of running forever.
    {
        SpeedControl control(60.0);
        CHECK(control.advance(10.0, 100) == 100);
        CHECK(control.advance(0.0) == 0);
    }

    return gctest::report("core-speed-control");
}
