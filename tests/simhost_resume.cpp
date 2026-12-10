// Ticket #22 (resume/suspend): a system suspend is a clock gap, not a pause
// request.
//
// The WorldService drives SimulationHost from a QElapsedTimer
// (src/worldservice/service.cpp), which is monotonic on Linux and therefore
// excludes suspend time: the service normally wakes with a small elapsed delta.
// But the host must still be safe if a caller ever hands it a large jump (a
// different clock backend, a debugger stop, a VM pause, or a future change from
// QElapsedTimer to a wall clock): advanceTo() clamps the backlog to
// `maxBacklogSeconds` (default 0.25 s) so a jump can never turn into a tick
// flood or a cycle-time leap.
//
// These tests pin that contract against the real galactic::World and the real
// gc::SimulationHost. Deterministic seed; no test-only seam in product code.
#include "core/world.h"
#include "test_support.h"
#include "worldservice/simhost.h"

#include <cstdint>
#include <cstdio>

using namespace galactic;

namespace {

Topology twoDisplays()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0}});
}

constexpr std::uint64_t kSeed = 0xC0FFEEULL;
// Service timer cadence (src/worldservice/service.cpp): a 4 ms PreciseTimer.
constexpr double kServiceCadence = 0.004;

// Feed real time in service-sized increments, from `fromSeconds` to
// `toSeconds`, and return the resulting World tick.
std::uint64_t feedCadence(gc::SimulationHost &host, double fromSeconds, double toSeconds)
{
    for (double t = fromSeconds; t + kServiceCadence <= toSeconds + 1e-12;
         t += kServiceCadence) {
        host.advanceTo(t + kServiceCadence);
    }
    return host.world().tick();
}

} // namespace

int main()
{
    const Topology topology = twoDisplays();
    const double step = kFixedTimestepSeconds;
    // 0.25 s of backlog is 30 fixed steps. Allow one extra step of floating
    // slack; anything above that is a catch-up flood.
    constexpr std::uint64_t kClampSteps = 30;
    constexpr std::uint64_t kClampSlack = 1;

    // --- 1. A large elapsed jump advances at most the backlog clamp ---------
    {
        gc::SimulationHost host(topology, kSeed);

        // One second of ordinary service cadence: ~120 fixed steps, ~1 s of
        // simulation and cycle time.
        const std::uint64_t tickBefore = feedCadence(host, 0.0, 1.0);
        CHECK(tickBefore >= 119 && tickBefore <= 121);
        const double elapsedBefore = host.world().elapsedSeconds();
        const double cycleBefore = host.world().cycle().elapsedInCycle();
        const std::uint64_t cycleIndexBefore = host.world().cycleIndex();
        CHECK_NEAR(elapsedBefore, 1.0, 0.02);

        // Six hours of wall time arrive in a single advanceTo() call. This is
        // deliberately far beyond both the backlog clamp and the one-hour
        // cycle: a host that replayed it would run 2.59 M steps and cross six
        // cycle boundaries.
        const double jumpedTo = 1.0 + 6.0 * 3600.0;
        host.advanceTo(jumpedTo, 0.25);

        const std::uint64_t advanced = host.world().tick() - tickBefore;
        CHECK(advanced <= kClampSteps + kClampSlack);
        CHECK(advanced >= kClampSteps - kClampSlack);
        // Not a tick flood: the jump is bounded to the clamp, not to the jump.
        CHECK(advanced < 1000);

        // Cycle time and World time did not leap by the jumped amount.
        const double elapsedAfter = host.world().elapsedSeconds();
        const double cycleAfter = host.world().cycle().elapsedInCycle();
        CHECK_NEAR(elapsedAfter - elapsedBefore, 0.25, step + 1e-9);
        CHECK_NEAR(cycleAfter - cycleBefore, 0.25, step + 1e-9);
        CHECK(cycleAfter < 2.0);
        CHECK(host.world().cycleIndex() == cycleIndexBefore);
        CHECK(host.world().cyclePhase() == CyclePhase::DustFilled);

        std::printf("suspend gap 6h: +%llu fixed steps, +%.6f s World time, "
                    "+%.6f s cycle time, cycleIndex=%llu\n",
                    static_cast<unsigned long long>(advanced), elapsedAfter - elapsedBefore,
                    cycleAfter - cycleBefore,
                    static_cast<unsigned long long>(host.world().cycleIndex()));
    }

    // --- 2. The default clamp is the same 0.25 s bound ----------------------
    {
        gc::SimulationHost host(topology, kSeed);
        host.advanceTo(3600.0); // default maxBacklogSeconds
        CHECK(host.world().tick() <= kClampSteps + kClampSlack);
        CHECK(host.world().tick() >= kClampSteps - kClampSlack);
        CHECK_NEAR(host.world().elapsedSeconds(), 0.25, step + 1e-9);
        CHECK(host.world().cycleIndex() == 0);
    }

    // --- 3. Normal cadence is unchanged ------------------------------------
    {
        gc::SimulationHost host(topology, kSeed);
        const std::uint64_t afterOne = feedCadence(host, 0.0, 1.0);
        const std::uint64_t afterTwo = feedCadence(host, 1.0, 2.0);
        CHECK(afterOne >= 119 && afterOne <= 121);
        CHECK(afterTwo - afterOne >= 119 && afterTwo - afterOne <= 121);
        CHECK_NEAR(host.world().elapsedSeconds(), 2.0, 0.02);
        CHECK_NEAR(host.world().cycle().elapsedInCycle(), 2.0, 0.02);
    }

    // --- 4. After the clamped resume, real-time stepping continues normally -
    {
        gc::SimulationHost host(topology, kSeed);
        host.advanceTo(1.0, 0.25); // warm-up: 0.25 s of backlog, clamped
        const std::uint64_t resumedTick = host.world().tick();
        const double resumedElapsed = host.world().elapsedSeconds();
        CHECK(resumedTick <= kClampSteps + kClampSlack);

        // A further 10 minutes of wall time, delivered normally at the 4 ms
        // service cadence, behaves exactly like any other real-time interval:
        // one simulated second per wall second, no residual burst.
        const double jumpedSeconds = 600.0;
        const double from = 1.0;
        const double to = from + jumpedSeconds;
        const std::uint64_t afterResume = feedCadence(host, from, to);
        const std::uint64_t advanced = afterResume - resumedTick;
        CHECK(advanced >= 119 * 600 && advanced <= 121 * 600);
        CHECK_NEAR(host.world().elapsedSeconds() - resumedElapsed, jumpedSeconds, 0.05);
        // The 10 minutes were simulated one second at a time, not replayed as
        // 600 s in a burst after the resume.
        CHECK(host.world().cycle().elapsedInCycle() > 500.0);

        // A second multi-hour gap clamps again rather than compounding.
        const std::uint64_t beforeSecondGap = host.world().tick();
        host.advanceTo(to + 3.0 * 3600.0, 0.25);
        CHECK(host.world().tick() - beforeSecondGap <= kClampSteps + kClampSlack);
        CHECK_NEAR(host.world().elapsedSeconds() - (resumedElapsed + jumpedSeconds), 0.25,
                   step + 1e-9);
    }

    return gctest::report("worldservice-resume");
}
