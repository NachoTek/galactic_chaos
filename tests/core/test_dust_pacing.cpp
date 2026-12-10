// Ticket #28: the arc length must be density-invariant.
//
// The dust budget is seeded from the covered display area, so the amount of
// dust to spend scales with how many pixels the user sees. Star formation used
// to attempt at a fixed wall-clock rate, so its consumption stayed constant
// while the budget grew: a one-output scene depleted roughly twice as fast as
// the two-output default, and three outputs took ~1.5x as long.
//
// This probe measures the economy across four topologies (one, two and three
// 1920x1080 outputs plus a 640x480 layout) at five seeds each on the shipped
// defaults. It prints the per-run table and asserts the #28 acceptance:
//   * systematic bias |mean(N) - mean(2)| / mean(2) <= 0.20 for N = 1 and 3;
//   * the tiny layout still reaches the dust threshold within 2x mean(2);
//   * every run ends on the dust condition (never a stall / safety horizon);
//   * same seed + topology reproduces the end time and stateDigest.
#include "core/cycle.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace galactic;

namespace {

Topology oneOutputs()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

Topology twoOutputs()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0}});
}

Topology threeOutputs()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"DP-3", 3840.0, 0.0, 1920.0, 1080.0, 1.0}});
}

Topology tinyOutput()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 640.0, 480.0, 1.0}});
}

struct Layout {
    const char *name;
    Topology topology;
};

struct RunRow {
    std::uint64_t seed = 0;
    double endSeconds = 0.0;
    double dustFractionAtEnd = 0.0;
    const char *endCause = "horizon"; // "dust" | "stalled" | "horizon"
    std::size_t holes = 0;
    std::uint64_t mergers = 0;
    std::size_t galaxies = 0;
    std::uint64_t galaxiesFormed = 0;
    std::uint64_t digest = 0;
};

struct RunResult {
    bool reachedEndgame = false;
    RunRow row;
    World world;
};

RunResult runToEnd(const Topology &topology, std::uint64_t seed, const WorldConfig &config, double maxSeconds)
{
    RunResult result;
    World world = World::generate(topology, seed, config);
    result.row.seed = seed;

    const int maxSteps = static_cast<int>(maxSeconds * 120.0);
    for (int i = 0; i < maxSteps; ++i) {
        world.step();
        if (world.cycle().endgameReached()) {
            result.reachedEndgame = true;
            break;
        }
        const CycleStatus probe = world.cycle().status(world);
        if (probe.stalled) {
            result.row.endCause = "stalled";
            break;
        }
    }

    const CycleStatus status = world.cycle().status(world);
    result.row.endSeconds = world.cycle().elapsedInCycle();
    result.row.dustFractionAtEnd = status.dustFraction;
    if (result.reachedEndgame) {
        result.row.endCause = "dust";
    } else if (!status.stalled) {
        result.row.endCause = "horizon";
    }
    result.row.holes = world.blackHoleCount();
    result.row.mergers = world.starMergers();
    result.row.galaxies = world.galaxies().size();
    result.row.galaxiesFormed = world.galaxiesFormedDuringRun();
    result.row.digest = world.stateDigest();
    result.world = std::move(world);
    return result;
}

double meanOf(const std::vector<RunRow> &rows)
{
    double sum = 0.0;
    for (const RunRow &row : rows) {
        sum += row.endSeconds;
    }
    return rows.empty() ? 0.0 : sum / static_cast<double>(rows.size());
}

} // namespace

int main()
{
    const Layout layouts[] = {
        {"1x1920x1080", oneOutputs()},
        {"2x1920x1080", twoOutputs()},
        {"3x1920x1080", threeOutputs()},
        {"640x480", tinyOutput()},
    };
    const std::uint64_t seeds[5] = {0x5EEDULL, 104729ULL, 20261210ULL, 8675309ULL, 424242ULL};
    const WorldConfig config; // shipped defaults
    const double maxSeconds = config.cycle.endgameSafetyHorizonSeconds;

    std::vector<std::vector<RunRow>> byLayout;

    for (const Layout &layout : layouts) {
        std::vector<RunRow> rows;
        rows.reserve(5);
        std::printf("\n== %s (initial dust %.1f) ==\n", layout.name,
                    World::generate(layout.topology, seeds[0], config).initialDust());
        std::printf("seed            end_s  dust_end  cause    holes  mergers  galaxies  +formed  digest\n");
        for (std::uint64_t seed : seeds) {
            const RunResult run = runToEnd(layout.topology, seed, config, maxSeconds);
            rows.push_back(run.row);
            std::printf("%-14llu %6.1f  %8.5f  %-7s  %5zu  %7llu  %8zu  %7llu  0x%016llx\n",
                        static_cast<unsigned long long>(run.row.seed), run.row.endSeconds,
                        run.row.dustFractionAtEnd, run.row.endCause, run.row.holes,
                        static_cast<unsigned long long>(run.row.mergers), run.row.galaxies,
                        static_cast<unsigned long long>(run.row.galaxiesFormed),
                        static_cast<unsigned long long>(run.row.digest));

            // Trigger purity and determinism per run.
            CHECK(run.reachedEndgame);
            CHECK(std::string(run.row.endCause) == "dust");
            CHECK(run.row.dustFractionAtEnd <= config.cycle.endgameDustFraction + 1e-9);
            CHECK(run.row.endSeconds < config.cycle.endgameSafetyHorizonSeconds);
        }

        // Determinism: same seed + topology reproduces end time and digest.
        const RunResult again = runToEnd(layout.topology, seeds[0], config, maxSeconds);
        CHECK(again.reachedEndgame);
        if (!rows.empty() && again.reachedEndgame) {
            CHECK_NEAR(again.row.endSeconds, rows[0].endSeconds, 0.0);
            CHECK(again.row.digest == rows[0].digest);
        }
        byLayout.push_back(std::move(rows));
    }

    // Systematic-bias tolerance. Overlapping ranges are not enough: compare
    // the means, so a consistent one-monitor offset cannot hide inside noise.
    const double mean2 = meanOf(byLayout[1]);
    const double mean1 = meanOf(byLayout[0]);
    const double mean3 = meanOf(byLayout[2]);
    const double meanTiny = meanOf(byLayout[3]);
    const double bias1 = std::fabs(mean1 - mean2) / mean2;
    const double bias3 = std::fabs(mean3 - mean2) / mean2;

    std::printf("\n== #28 density-invariance ==\n");
    std::printf("mean(1x) = %.1f s\n", mean1);
    std::printf("mean(2x) = %.1f s\n", mean2);
    std::printf("mean(3x) = %.1f s\n", mean3);
    std::printf("mean(640x480) = %.1f s\n", meanTiny);
    std::printf("bias(1x vs 2x) = %.3f (tolerance 0.20)\n", bias1);
    std::printf("bias(3x vs 2x) = %.3f (tolerance 0.20)\n", bias3);

    CHECK(bias1 <= 0.20);
    CHECK(bias3 <= 0.20);
    // Threshold reachability on the smallest layout: the dust trigger must
    // still fire within twice the default-topology mean. We never widen this.
    std::printf("tiny reachability: %.1f s vs 2x mean(2x) = %.1f s\n", meanTiny, 2.0 * mean2);
    CHECK(meanTiny <= 2.0 * mean2);

    return gctest::report("core-dust-pacing");
}
