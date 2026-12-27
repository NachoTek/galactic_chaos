// Ticket #11 (service side): the runtime speed multiplier only changes pacing.
//
// The SimulationHost is the WorldService's simulation adapter. Driving it at
// 0.25x, 1x, 8x and 60x over the same real time must run different numbers of
// fixed logical steps, and after the same number of logical steps the World
// state digest must be identical.
#include "core/world.h"
#include "test_support.h"
#include "worldservice/simhost.h"

#include <cstdint>
#include <vector>

using namespace galactic;

namespace {

Topology twoDisplays()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0}});
}

// Feed `realSeconds` of real time in small increments and return the World tick
// reached. The digest is compared later at an equal logical step count.
std::uint64_t runHost(gc::SimulationHost &host, double speed, double realSeconds)
{
    CHECK(host.setSpeed(speed));
    CHECK(host.speed() == speed);
    const double dt = 1.0 / 600.0;
    for (double t = 0.0; t + dt <= realSeconds + 1e-12; t += dt) {
        host.advanceTo(t + dt, 1.0);
    }
    return host.world().tick();
}

} // namespace

int main()
{
    const Topology topology = twoDisplays();
    const std::uint64_t seed = 0x5EEDULL;
    const double realSeconds = 0.5;
    const std::uint64_t targetSteps = 4200;

    gc::SimulationHost host025(topology, seed);
    gc::SimulationHost host1(topology, seed);
    gc::SimulationHost host8(topology, seed);
    gc::SimulationHost host60(topology, seed);
    CHECK_NEAR(gc::SimulationHost(topology, seed).speed(), 1.0, 0.0);

    const std::uint64_t ticks025 = runHost(host025, 0.25, realSeconds);
    const std::uint64_t ticks1 = runHost(host1, 1.0, realSeconds);
    const std::uint64_t ticks8 = runHost(host8, 8.0, realSeconds);
    const std::uint64_t ticks60 = runHost(host60, 60.0, realSeconds);

    // Pacing: the tick count reached in the same real time scales with speed.
    CHECK(ticks1 > ticks025);
    CHECK(ticks8 > ticks1);
    CHECK(ticks60 > ticks8);
    CHECK(ticks60 <= targetSteps);

    // Normalise every host to exactly the same logical step count.
    for (gc::SimulationHost *host : {&host025, &host1, &host8, &host60}) {
        while (host->world().tick() < targetSteps) {
            host->stepOnce();
        }
    }

    const std::uint64_t digest = host1.world().stateDigest();
    CHECK(host025.world().stateDigest() == digest);
    CHECK(host8.world().stateDigest() == digest);
    CHECK(host60.world().stateDigest() == digest);

    // A plain World stepped directly the same number of times agrees too.
    {
        World direct = World::generate(topology, seed);
        for (std::uint64_t i = 0; i < targetSteps; ++i) {
            direct.step();
        }
        CHECK(direct.stateDigest() == digest);
    }

    // Changing speed at runtime changes only the number of steps per real
    // second; the same logical step count still lands on the same state.
    {
        gc::SimulationHost host(topology, seed);
        CHECK(host.setSpeed(1.0));
        host.advanceTo(1.0, 5.0);
        const std::uint64_t afterOne = host.world().tick();
        CHECK(afterOne >= 120 && afterOne <= 128);

        CHECK(host.setSpeed(8.0));
        host.advanceTo(2.0, 10.0);
        CHECK(host.world().tick() > afterOne + 800);

        CHECK(!host.setSpeed(0.0));
        CHECK(!host.setSpeed(-3.0));
        CHECK(host.speed() == 8.0);
    }

    // The real settings-page transition (4x -> 20x) must scale pacing on the
    // sparse reference workload; dense capacity limits are handled separately
    // by the staged pace matrix.
    {
        gc::SimulationHost host(topology, seed);
        CHECK(host.setSpeed(4.0));
        host.advanceTo(1.0, 30.0);
        const std::uint64_t tick4 = host.world().tick();
        CHECK(tick4 >= 479 && tick4 <= 481);
        CHECK(host.setSpeed(20.0));
        host.advanceTo(2.0, 30.0);
        const std::uint64_t delta20 = host.world().tick() - tick4;
        CHECK(delta20 >= 2380 && delta20 <= 2402);
        CHECK(delta20 > tick4 * 2);
        CHECK(host.world().elapsedSeconds() > 23.0);
    }

    // Slow containment grabs cannot accumulate simulation time between held Frames.
    {
        gc::SimulationHost host(topology, seed);
        host.advanceTo(0.1, 0.25, 3);
        CHECK(host.world().tick() == 3);
        host.advanceTo(5.0, 0.25, 3);
        CHECK(host.world().tick() == 3);
        host.advanceTo(5.004, 0.25, 4);
        CHECK(host.world().tick() == 3);
        host.advanceTo(5.012, 0.25, 4);
        CHECK(host.world().tick() == 4);
        host.advanceTo(11.0, 0.25, 4);
        CHECK(host.world().tick() == 4);
        host.advanceTo(11.020, 0.25, 5);
        CHECK(host.world().tick() == 5);
    }

    return gctest::report("worldservice-speed");
}
