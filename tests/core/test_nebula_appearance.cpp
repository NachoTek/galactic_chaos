// Seeded Nebula count, procedural appearance identity, entrance timing and
// Big Bang repetition.
#include "core/cycle.h"
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

using namespace galactic;

namespace {

constexpr double kArea = 1920.0 * 1080.0;

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

WorldConfig lightConfig()
{
    WorldConfig config;
    config.density.starsPerLogicalPixelSquared = 1.0 / kArea;
    config.density.galaxiesPerLogicalPixelSquared = 1.0 / kArea;
    config.density.minStarsPerGalaxy = 1;
    config.density.maxStars = 8;
    config.includeAnchors = false;
    config.enableBlackHoles = false;
    config.enableGalaxyDynamics = false;
    config.enableStarMergers = false;
    config.maxStarMass = 7.0;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    return config;
}

WorldConfig visualConfig()
{
    WorldConfig config = lightConfig();
    config.visualPrototype = true;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    return config;
}

void checkCountRange()
{
    WorldConfig config = lightConfig();
    int tally[4] = {0, 0, 0, 0};
    const int samples = 900;
    for (int i = 0; i < samples; ++i) {
        const std::uint64_t seed = static_cast<std::uint64_t>(i) * 0x9e3779b97f4a7c15ULL
            + 12345ULL;
        World world = World::generate(oneDisplay(), seed, config);
        const std::size_t count = world.nebulae().size();
        CHECK(count >= 1 && count <= 3);
        if (count >= 1 && count <= 3) {
            ++tally[count];
        }
        // The count is deterministic for the same seed and does not depend on
        // display area beyond the dust-bearing condition.
        World repeat = World::generate(oneDisplay(), seed, config);
        CHECK(repeat.nebulae().size() == count);
    }
    // Equal probability: 1/3 each. A generous band keeps the test stable
    // while still detecting a missing category or a sequential cycle.
    for (int count = 1; count <= 3; ++count) {
        CHECK(tally[count] > samples / 5);
        CHECK(tally[count] < samples / 2);
    }

    // Empty dust means no Nebula regardless of the count range.
    WorldConfig dry = config;
    dry.dust.dustPerLogicalPixelSquared = 0.0;
    World none = World::generate(oneDisplay(), 77, dry);
    CHECK(none.initialDust() == 0.0);
    CHECK(none.nebulae().empty());
}

void checkExplicitFixturesAndDust()
{
    const Topology topology = oneDisplay();
    WorldConfig config = lightConfig();
    const double expectedDust = std::lround(kArea * config.dust.dustPerLogicalPixelSquared);
    const std::uint64_t seed = 424242ULL;

    for (std::uint64_t requested : {std::uint64_t{1}, std::uint64_t{2},
                                    std::uint64_t{3}, std::uint64_t{5}}) {
        WorldConfig fixed = config;
        fixed.dust.minNebulae = requested;
        fixed.dust.maxNebulae = requested;
        World world = World::generate(topology, seed, fixed);
        CHECK(world.nebulae().size() == requested);
        CHECK_NEAR(world.initialDust(), expectedDust, 1e-9);
        double sum = 0.0;
        for (const Nebula &nebula : world.nebulae()) {
            sum += nebula.dust;
            CHECK(nebula.initialDust > 0.0);
            CHECK(nebula.radius > 0.0);
            CHECK(world.sizing().bounds.contains(nebula.position.x, nebula.position.y));
        }
        CHECK_NEAR(sum, world.initialDust(), 1e-6);
        CHECK_NEAR(world.nebulae().front().initialDust,
                   world.initialDust() / static_cast<double>(requested), 1e-6);
    }

    // Explicit max=1 with the default min keeps the single requested Nebula.
    WorldConfig maxOnly = config;
    maxOnly.dust.maxNebulae = 1;
    CHECK(World::generate(topology, seed, maxOnly).nebulae().size() == 1);

    // Total dust and distribution rules do not depend on the draw count.
    WorldConfig one = config;
    one.dust.minNebulae = 1;
    one.dust.maxNebulae = 1;
    WorldConfig three = config;
    three.dust.minNebulae = 3;
    three.dust.maxNebulae = 3;
    World worldOne = World::generate(topology, seed, one);
    World worldThree = World::generate(topology, seed, three);
    CHECK_NEAR(worldOne.initialDust(), worldThree.initialDust(), 0.0);
    CHECK_NEAR(worldThree.nebulae().front().initialDust,
               worldThree.initialDust() / 3.0, 1e-6);

    // Explicit two-Nebula fixtures preserve their shared placement across
    // dust-rich and dust-poor budgets.
    const WorldGeometry geometry = WorldGeometry::rectangle(1920, 1080);
    WorldConfig richConfig = visualConfig();
    richConfig.dust.minNebulae = 2;
    richConfig.dust.maxNebulae = 2;
    richConfig.dust.dustPerLogicalPixelSquared = 1.0 / 2000.0;
    WorldConfig poorConfig = richConfig;
    poorConfig.dust.dustPerLogicalPixelSquared = 32.0 / geometry.coveredArea;
    World rich = World::generate(geometry, 24301, richConfig);
    World poor = World::generate(geometry, 24301, poorConfig);
    CHECK(rich.nebulae().size() == 2);
    CHECK(poor.nebulae().size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK_NEAR(rich.nebulae()[i].position.x, poor.nebulae()[i].position.x, 0.0);
        CHECK_NEAR(rich.nebulae()[i].position.y, poor.nebulae()[i].position.y, 0.0);
    }
}

void checkAppearanceDerivation()
{
    const Topology topology = oneDisplay();
    WorldConfig config = lightConfig();
    config.dust.minNebulae = 3;
    config.dust.maxNebulae = 3;
    const std::uint64_t seed = 24301ULL;
    World a = World::generate(topology, seed, config);
    World b = World::generate(topology, seed, config);
    CHECK(a.nebulae().size() == 3);
    for (std::size_t i = 0; i < a.nebulae().size(); ++i) {
        const Nebula &na = a.nebulae()[i];
        const Nebula &nb = b.nebulae()[i];
        CHECK(na.id == nb.id);
        CHECK(na.appearanceSeed == nb.appearanceSeed);
        CHECK(na.appearanceType == nb.appearanceType);
        CHECK(na.entranceDelay == nb.entranceDelay);
        CHECK(na.appearanceSeed != 0);
    }

    // Full-width seed: changing only the top bit changes the derived
    // appearance identities.
    const std::uint64_t highSeed = seed | (std::uint64_t{1} << 63);
    World high = World::generate(topology, highSeed, config);
    CHECK(high.nebulae().size() == 3);
    bool anyHighDifference = false;
    for (std::size_t i = 0; i < 3; ++i) {
        anyHighDifference = anyHighDifference
            || high.nebulae()[i].appearanceSeed != a.nebulae()[i].appearanceSeed;
    }
    CHECK(anyHighDifference);

    // Appearance derives from the Cycle seed and Nebula identity, not from the
    // physics RNG stream: generating the same World through a different
    // physics visual path (which consumes a different number of RNG draws)
    // keeps every Nebula's appearance seed/type/delay.
    WorldConfig alternate = config;
    alternate.visualPrototype = true;
    World other = World::generate(topology, seed, alternate);
    CHECK(other.nebulae().size() == a.nebulae().size());
    for (std::size_t i = 0; i < a.nebulae().size(); ++i) {
        CHECK(other.nebulae()[i].id == a.nebulae()[i].id);
        CHECK(other.nebulae()[i].appearanceSeed == a.nebulae()[i].appearanceSeed);
        CHECK(other.nebulae()[i].appearanceType == a.nebulae()[i].appearanceType);
        CHECK(other.nebulae()[i].entranceDelay == a.nebulae()[i].entranceDelay);
    }

    // Every type is eligible and repeated types are allowed within one Cycle.
    int typeCounts[3] = {0, 0, 0};
    bool sawRepeat = false;
    for (int i = 0; i < 120; ++i) {
        World world = World::generate(topology, 5000ULL + static_cast<std::uint64_t>(i), config);
        bool seen[3] = {false, false, false};
        bool repeated = false;
        for (const Nebula &nebula : world.nebulae()) {
            const int type = static_cast<int>(nebula.appearanceType);
            CHECK(type >= 0 && type < 3);
            ++typeCounts[type];
            if (seen[type]) {
                repeated = true;
            }
            seen[type] = true;
        }
        sawRepeat = sawRepeat || repeated;
    }
    CHECK(typeCounts[0] > 80);
    CHECK(typeCounts[1] > 80);
    CHECK(typeCounts[2] > 80);
    CHECK(sawRepeat);
}

void checkEntranceTiming()
{
    const Topology topology = oneDisplay();
    WorldConfig config = visualConfig();
    config.dust.minNebulae = 3;
    config.dust.maxNebulae = 3;
    const std::uint64_t seed = 8080ULL;
    World world = World::generate(topology, seed, config);
    CHECK(world.nebulae().size() == 3);
    CHECK(world.nebulae()[0].entranceDelay == 0.0);
    for (std::size_t i = 1; i < world.nebulae().size(); ++i) {
        const double delay = world.nebulae()[i].entranceDelay;
        CHECK(delay > 0.0);
        CHECK(delay <= kNebulaMaxEntranceDelaySeconds + 1e-12);
        for (std::size_t j = 1; j < i; ++j) {
            CHECK(std::fabs(delay - world.nebulae()[j].entranceDelay) > 1e-9);
        }
    }

    const double duration = kNebulaEntranceDurationSeconds;
    const int finishTick = static_cast<int>(std::ceil(duration * 120.0));
    std::vector<double> previousBrightness(world.nebulae().size(), -1.0);
    std::vector<double> previousRadius(world.nebulae().size(), -1.0);
    std::vector<bool> started(world.nebulae().size(), false);

    for (int tick = 0; tick <= finishTick; ++tick) {
        if (tick > 0) {
            world.step();
        }
        const RenderFrame frame = buildViewModel(world);
        CHECK(frame.clouds.size() == world.nebulae().size());
        const double elapsed = world.cycle().elapsedInCycle();
        for (std::size_t i = 0; i < world.nebulae().size() && i < frame.clouds.size(); ++i) {
            const Nebula &nebula = world.nebulae()[i];
            const RenderObject &cloud = frame.clouds[i];
            const double developedRadius = nebula.radius * 2.4;
            // In-place at the seeded World position, never pulled to midpoint.
            CHECK_NEAR(cloud.x, nebula.position.x, 1e-12);
            CHECK_NEAR(cloud.y, nebula.position.y, 1e-12);
            CHECK(cloud.nebulaType == static_cast<int>(nebula.appearanceType));
            CHECK(cloud.nebulaSeed == nebula.appearanceSeed);
            CHECK(std::isfinite(cloud.nebulaRotation));
            if (elapsed < nebula.entranceDelay) {
                CHECK(cloud.brightness == 0.0);
                // Matching the start of the entrance keeps the footprint
                // continuous across the seeded stagger.
                CHECK_NEAR(cloud.radius, developedRadius * 0.92, 1e-9);
            } else {
                CHECK(cloud.brightness >= 0.0);
                CHECK(cloud.radius > 0.0);
                if (!started[i]) {
                    started[i] = true;
                    if (tick == 0) {
                        // The first Nebula starts at the opening Tick from zero.
                        CHECK(i == 0);
                    }
                    // The previous frame had zero opacity (or was the delay
                    // instant itself): no discontinuous brightness step.
                    if (previousBrightness[i] >= 0.0) {
                        CHECK(previousBrightness[i] == 0.0);
                    }
                    CHECK(cloud.brightness <= 0.001);
                }
                if (previousBrightness[i] >= 0.0) {
                    CHECK(cloud.brightness >= previousBrightness[i] - 1e-12);
                    CHECK(cloud.radius >= previousRadius[i] - 1e-12);
                    CHECK(cloud.brightness - previousBrightness[i] <= 0.01);
                    CHECK(cloud.radius - previousRadius[i]
                          <= developedRadius * 0.005);
                }
                const double span = std::max(
                    kNebulaEntranceDurationSeconds - nebula.entranceDelay, 1e-6);
                const double t = std::clamp(
                    (elapsed - nebula.entranceDelay) / span, 0.0, 1.0);
                const double eased = t * t * (3.0 - 2.0 * t);
                CHECK_NEAR(cloud.radius,
                           developedRadius * (0.92 + 0.08 * eased), 1e-9);
            }
            previousBrightness[i] = cloud.brightness;
            previousRadius[i] = cloud.radius;
        }
        if (tick == finishTick - 1) {
            for (const RenderObject &cloud : frame.clouds) {
                CHECK(cloud.brightness < 1.0 - 1e-6);
            }
        }
        if (tick == finishTick) {
            for (std::size_t i = 0; i < frame.clouds.size(); ++i) {
                const Nebula &nebula = world.nebulae()[i];
                CHECK_NEAR(frame.clouds[i].brightness, 1.0, 1e-9);
                CHECK_NEAR(frame.clouds[i].radius, nebula.radius * 2.4, 1e-9);
            }
        }
    }

    // Every Big Bang restores a fresh seeded opening.
    WorldConfig cycling = config;
    cycling.cycle.cycleDurationSeconds = 3600.0;
    cycling.cycle.collapseDurationSeconds = 0.5;
    cycling.cycle.endgameDustFraction = 1.0; // any dust level triggers the endgame
    World cyclic = World::generate(topology, seed, cycling);
    const std::vector<std::uint64_t> oldAppearance = {
        cyclic.nebulae()[0].appearanceSeed,
        cyclic.nebulae()[1].appearanceSeed,
        cyclic.nebulae()[2].appearanceSeed,
    };
    int guard = 0;
    while (cyclic.cycleIndex() == 0 && guard++ < 1000) {
        cyclic.step();
    }
    CHECK(cyclic.cycleIndex() == 1);
    CHECK(cyclic.cycle().elapsedInCycle() == 0.0);
    CHECK(cyclic.nebulae().size() == 3);
    CHECK(cyclic.nebulae()[0].entranceDelay == 0.0);
    CHECK(cyclic.nebulae()[1].entranceDelay > 0.0);
    CHECK(cyclic.nebulae()[1].entranceDelay <= kNebulaMaxEntranceDelaySeconds + 1e-12);
    CHECK(cyclic.nebulae()[2].entranceDelay > cyclic.nebulae()[1].entranceDelay);
    CHECK(cyclic.nebulae()[0].appearanceSeed != oldAppearance[0]
          || cyclic.nebulae()[1].appearanceSeed != oldAppearance[1]
          || cyclic.nebulae()[2].appearanceSeed != oldAppearance[2]);

    const RenderFrame opening = buildViewModel(cyclic);
    CHECK(opening.clouds.size() == 3);
    CHECK(opening.clouds[0].brightness == 0.0);
    CHECK(opening.clouds[1].brightness == 0.0);
    CHECK(opening.clouds[2].brightness == 0.0);
    for (int i = 0; i < 20; ++i) {
        cyclic.step();
    }
    const RenderFrame later = buildViewModel(cyclic);
    CHECK(later.clouds[0].brightness > opening.clouds[0].brightness);
    CHECK(later.clouds[1].brightness <= 0.001);
    CHECK(later.clouds[2].brightness <= 0.001);
    if (cyclic.cycle().elapsedInCycle() > cyclic.nebulae()[1].entranceDelay) {
        CHECK(later.clouds[1].brightness > 0.0);
    }
    CHECK(later.clouds[0].x == cyclic.nebulae()[0].position.x);

    World replay = World::generate(topology, deriveCycleSeed(seed, 1), cycling);
    CHECK(replay.nebulae().size() == cyclic.nebulae().size());
    for (std::size_t i = 0; i < replay.nebulae().size(); ++i) {
        CHECK(replay.nebulae()[i].appearanceSeed
              == cyclic.nebulae()[i].appearanceSeed);
        CHECK(replay.nebulae()[i].appearanceType == cyclic.nebulae()[i].appearanceType);
        CHECK(replay.nebulae()[i].entranceDelay == cyclic.nebulae()[i].entranceDelay);
    }
}

void checkFixedSizeDepletion()
{
    const Topology topology = oneDisplay();
    WorldConfig config = visualConfig();
    config.dust.minNebulae = 3;
    config.dust.maxNebulae = 3;
    config.dust.starFormationMeanIntervalSeconds = 1.0;
    // Isolate ordinary star formation; the galaxies stay alive as hosts.
    config.dust.galaxyFormationMinInitialDust = 1.0e12;
    config.density.galaxiesPerLogicalPixelSquared = 2.0 / kArea;
    config.cycle.endgameDustFraction = 0.0;
    const std::uint64_t seed = 8080ULL;
    World world = World::generate(topology, seed, config);
    CHECK(world.nebulae().size() == 3);
    CHECK(!world.galaxies().empty());

    const int finishTick = static_cast<int>(
        std::ceil(kNebulaEntranceDurationSeconds * 120.0));
    for (int tick = 0; tick < finishTick; ++tick) {
        world.step();
    }
    const RenderFrame settled = buildViewModel(world);
    CHECK(settled.clouds.size() == 3);
    std::vector<double> radius(3, 0.0);
    std::vector<double> brightness(3, 0.0);
    std::vector<double> dust(3, 0.0);
    for (std::size_t i = 0; i < 3 && i < world.nebulae().size(); ++i) {
        radius[i] = settled.clouds[i].radius;
        brightness[i] = settled.clouds[i].brightness;
        dust[i] = world.nebulae()[i].dust;
        CHECK(brightness[i] >= 0.92 - 1e-12);
        CHECK(brightness[i] <= 1.0 + 1e-12);
        CHECK_NEAR(radius[i], world.nebulae()[i].radius * 2.4, 1e-9);
    }

    bool sawConsumption = false;
    bool sawDepleted = false;
    double maxEventDrop = 0.0;
    const int maxSteps = 6000;
    for (int step = 0; step < maxSteps; ++step) {
        if (world.cycleIndex() != 0) {
            break;
        }
        world.step();
        const RenderFrame frame = buildViewModel(world);
        CHECK(frame.clouds.size() == 3);
        for (std::size_t i = 0; i < 3 && i < frame.clouds.size(); ++i) {
            const Nebula &nebula = world.nebulae()[i];
            const RenderObject &cloud = frame.clouds[i];
            // Footprint stays steady through every dust change and at depletion.
            CHECK_NEAR(cloud.radius, radius[i], 1e-9);
            CHECK(cloud.brightness <= brightness[i] + 1e-12);
            CHECK(cloud.brightness >= 0.92 - 1e-12);
            CHECK(cloud.brightness <= 1.0 + 1e-12);
            if (nebula.dust < dust[i] - 1e-12) {
                sawConsumption = true;
                const double drop = brightness[i] - cloud.brightness;
                maxEventDrop = std::max(maxEventDrop, drop);
                // A single formation event must not produce a visible step.
                CHECK(drop >= 0.0);
                CHECK(drop <= 0.02);
            }
            if (nebula.dust <= 1e-9) {
                sawDepleted = true;
                CHECK_NEAR(cloud.brightness, 0.92, 1e-9);
            }
            brightness[i] = cloud.brightness;
            dust[i] = nebula.dust;
        }
        if (sawDepleted) {
            break;
        }
    }
    CHECK(sawConsumption);
    CHECK(sawDepleted);
    CHECK(maxEventDrop <= 0.02);
    CHECK(world.dustRemaining() < world.initialDust() * 0.85);
}

} // namespace

int main()
{
    checkCountRange();
    checkExplicitFixturesAndDust();
    checkAppearanceDerivation();
    checkEntranceTiming();
    checkFixedSizeDepletion();
    return gctest::report("core-nebula-appearance");
}
