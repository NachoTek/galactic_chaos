// Ticket #9: black hole growth, shrinkage, drift and galaxy consumption.
//
// Feeding is scaled and capped, idleness bleeds mass away, a hole drifts
// through the World, and a hole that reaches another galaxy's core swallows it
// whole (stars absorbed, galaxy removed, event emitted).
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

Topology fourDisplays()
{
    return Topology({DisplayRect{"A", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"B", 1920.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"C", 0.0, 1080.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"D", 1920.0, 1080.0, 1920.0, 1080.0, 1.5}});
}

std::size_t countKind(const World &world, EventKind kind)
{
    std::size_t count = 0;
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            ++count;
        }
    }
    return count;
}

bool sameEventSequence(const std::vector<Event> &a, const std::vector<Event> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].kind != b[i].kind || a[i].tick != b[i].tick || a[i].objectId != b[i].objectId) {
            return false;
        }
        if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].mass != b[i].mass) {
            return false;
        }
    }
    return true;
}

// Massive swarms so a formed hole has neighbours to eat.
WorldConfig feedingConfig()
{
    WorldConfig config;
    config.minStarMass = 30.0;
    config.maxStarMass = 30.0;
    config.massiveStarMassThreshold = 10.0;
    config.massiveStarLifespan = 2.0;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.density.starsPerLogicalPixelSquared = 1.0 / 3000.0;
    config.blackHoleStarMassThreshold = 18.0;
    config.blackHoleCaptureScale = 25.0;
    config.blackHoleInitialDriftSpeed = 20.0;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    return config;
}

} // namespace

int main()
{
    // --- Growth: feeding adds mass, scaled per meal and bounded -----------
    {
        const WorldConfig config = feedingConfig();
        World world = World::generate(oneDisplay(), 51, config);
        CHECK(world.blackHoleCount() == 0);
        for (int i = 0; i < 3000; ++i) {
            world.step();
        }

        CHECK(world.blackHolesFormed() > 0);
        CHECK(world.starsConsumed() > 0);
        CHECK(world.blackHoleCount() > 0);
        CHECK(world.blackHoleCount() <= config.maxBlackHoles);

        const double seedMass = config.maxStarMass * config.blackHoleSeedMassFactor;
        bool someHoleGrew = false;
        bool everyMassSane = true;
        bool everyGrowthScaled = true;
        for (const BlackHole &hole : world.blackHoles()) {
            CHECK(hole.mass > 0.0);
            CHECK(hole.mass <= config.blackHoleMaxMass);
            CHECK(hole.consumedStars == 0 || hole.mass > seedMass);
            someHoleGrew = someHoleGrew || hole.mass > seedMass + 1e-9;
            // A meal can never add more than the per-meal cap, so growth stays
            // linear in the number of meals eaten: no absurd singularity.
            const double ceiling = seedMass + static_cast<double>(hole.consumedStars)
                * config.blackHoleMaxGainPerMeal + 1e-9;
            everyMassSane = everyMassSane && hole.mass <= ceiling && hole.mass >= seedMass - 1e-9;
            everyGrowthScaled = everyGrowthScaled && hole.mass <= ceiling;
        }
        CHECK(someHoleGrew);
        CHECK(everyMassSane);
        CHECK(everyGrowthScaled);

        // --- Drift: holes move through the World at a bounded speed -------
        std::map<std::uint64_t, Vec2> before;
        for (const BlackHole &hole : world.blackHoles()) {
            before[hole.id] = hole.position;
        }
        for (int i = 0; i < 600; ++i) {
            world.step();
        }
        bool someHoleMoved = false;
        bool everySpeedBounded = true;
        for (const BlackHole &hole : world.blackHoles()) {
            const auto it = before.find(hole.id);
            if (it != before.end() && (hole.position - it->second).length() > 1.0) {
                someHoleMoved = true;
            }
            everySpeedBounded = everySpeedBounded && hole.velocity.length() <= config.blackHoleMaxSpeed + 1e-9;
        }
        CHECK(someHoleMoved);
        CHECK(everySpeedBounded);
    }

    // --- Shrinkage: an idle hole bleeds mass, then dissipates -------------
    {
        WorldConfig config;
        config.minStarMass = 40.0;
        config.maxStarMass = 40.0;
        config.massiveStarMassThreshold = 10.0;
        config.massiveStarLifespan = 1.0;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.blackHoleStarMassThreshold = 18.0;
        config.blackHoleCaptureScale = 0.0; // no feeding at all
        config.blackHoleCaptureRadiusMin = 0.0;
        config.blackHoleInitialDriftSpeed = 0.0;
        config.blackHoleGalaxyPull = 0.0;
        config.blackHoleIdleSeconds = 0.5;
        config.blackHoleShrinkPerSecond = 5.0;
        config.blackHoleMinMass = 1.0;
        config.blackHoleDissipateIdleSeconds = 4.0;

        World world = World::generate(oneDisplay(), 61, config);
        for (int i = 0; i < 200; ++i) {
            world.step();
        }
        CHECK(world.blackHoleCount() > 0);
        const double fedMass = world.blackHoles().front().mass;
        CHECK(fedMass > config.blackHoleMinMass);

        for (int i = 0; i < 300; ++i) {
            world.step();
        }
        bool shrank = false;
        for (const BlackHole &hole : world.blackHoles()) {
            shrank = shrank || hole.mass < fedMass;
            CHECK(hole.mass >= config.blackHoleMinMass);
        }
        CHECK(shrank);

        for (int i = 0; i < 800; ++i) {
            world.step();
        }
        CHECK(world.blackHoleCount() == 0);
        CHECK(countKind(world, EventKind::BlackHoleDissipated) == world.blackHolesFormed());
        CHECK(world.blackHolesFormed() > 0);
        CHECK(world.starsConsumed() == 0); // never fed: shrinkage only
    }

    // --- A hole that reaches another galaxy's core consumes it ------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.galaxyInitialSpeedMax = 60.0;
        config.blackHoleCentralCollapseSeconds = 5.0;
        config.blackHoleCentralCollapseRequiresBlackHoleType = false;
        config.blackHoleInitialDriftSpeed = 120.0;
        config.blackHoleGalaxyPull = 0.2;
        config.blackHoleMaxSpeed = 400.0;
        config.blackHoleGalaxySwallowFactor = 1.0;
        config.maxBlackHoles = 64;

        World world = World::generate(fourDisplays(), 71, config);
        const std::size_t initialGalaxies = world.galaxies().size();
        CHECK(initialGalaxies >= 4);

        int ticks = 0;
        while (world.galaxiesConsumed() == 0 && ticks < 12000) {
            world.step();
            ++ticks;
        }

        CHECK(world.galaxiesConsumed() > 0);
        CHECK(world.galaxiesConsumed() == countKind(world, EventKind::GalaxyConsumed));
        CHECK(world.galaxies().size() < initialGalaxies);
        CHECK(world.blackHoleCount() > 0);

        // The swallowed galaxy is gone and some hole claims the meal.
        std::uint64_t consumedId = 0;
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::GalaxyConsumed) {
                consumedId = event.objectId;
                CHECK(event.mass > 0.0);
                CHECK(event.radius > 0.0);
                break;
            }
        }
        CHECK(consumedId != 0);
        bool gone = true;
        for (const Galaxy &galaxy : world.galaxies()) {
            gone = gone && galaxy.id != consumedId;
        }
        CHECK(gone);

        bool someoneAte = false;
        for (const BlackHole &hole : world.blackHoles()) {
            someoneAte = someoneAte || hole.consumedGalaxies > 0;
            CHECK(hole.mass <= config.blackHoleMaxMass);
        }
        CHECK(someoneAte);
    }

    // --- Seeded runs grow, shrink, drift and consume identically ----------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.galaxyInitialSpeedMax = 25.0;
        config.blackHoleCentralCollapseSeconds = 4.0;
        config.blackHoleCentralCollapseRequiresBlackHoleType = false;
        config.blackHoleInitialDriftSpeed = 80.0;
        config.blackHoleGalaxyPull = 0.2;
        config.blackHoleGalaxySwallowFactor = 1.0;

        World a = World::generate(fourDisplays(), 77, config);
        World b = World::generate(fourDisplays(), 77, config);
        CHECK(a.stateDigest() == b.stateDigest());
        for (int i = 0; i < 3000; ++i) {
            a.step();
            b.step();
        }
        CHECK(a.stateDigest() == b.stateDigest());
        CHECK(a.galaxiesConsumed() == b.galaxiesConsumed());
        CHECK(a.galaxiesConsumed() > 0);
        CHECK(a.blackHolesFormed() == b.blackHolesFormed());
        CHECK(a.starsConsumed() == b.starsConsumed());
        CHECK(sameEventSequence(a.events(), b.events()));
    }

    return gctest::report("core-black-hole-growth");
}
