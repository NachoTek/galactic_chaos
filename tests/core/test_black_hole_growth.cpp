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
    config.blackHoleHorizonScale = 0.5;
    config.blackHoleInitialDriftSpeed = 20.0;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    // One roaming hole isolates feeding from coalescence (#80) so the
    // per-meal growth ceiling stays directly observable.
    config.enableStarMergers = false;
    config.maxBlackHoles = 1;
    return config;
}

} // namespace

int main()
{
    // --- Growth: feeding adds mass, scaled per meal and bounded -----------
    {
        const WorldConfig config = feedingConfig();
        World world = World::generate(oneDisplay(), 51, config);
        // Isolate roaming-hole feeding from the already-seeded central black
        // holes, whose horizons would absorb every formed hole under #80.
        for (Galaxy &galaxy : world.galaxies()) {
            if (galaxy.central.type == CentralMassType::BlackHole) {
                galaxy.central.type = CentralMassType::DenseCore;
            }
        }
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
        config.blackHoleHorizonScale = 0.0; // no feeding at all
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

    // --- Crossing another galaxy's core consumes only the dense core ------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.massiveStarMassThreshold = 1.0e9;
        config.blackHoleStarMassThreshold = 1.0e9;
        config.blackHoleHorizonScale = 1.0;
        config.blackHoleInitialDriftSpeed = 0.0;
        config.blackHoleGalaxyPull = 0.0;
        config.blackHoleMaxSpeed = 1.0e6;
        config.blackHoleIdleSeconds = 1.0e9;
        config.blackHoleDissipateIdleSeconds = 1.0e9;
        config.maxBlackHoles = 64;

        World world = World::generate(fourDisplays(), 71, config);
        CHECK(world.galaxies().size() >= 4);
        world.galaxies().resize(2);
        Galaxy &a = world.galaxies()[0];
        Galaxy &b = world.galaxies()[1];
        a.stars.clear();
        b.stars.clear();
        a.center = {600.0, 500.0};
        a.central.position = a.center;
        a.central.type = CentralMassType::DenseCore;
        a.central.mass = 100.0;
        b.center = {900.0, 500.0};
        b.central.position = b.center;
        b.central.type = CentralMassType::DenseCore;
        b.central.mass = 3000.0;
        Star survivor;
        survivor.id = 901;
        survivor.mass = 2.0;
        survivor.position = {900.0, 700.0};
        survivor.velocity = {};
        b.stars.push_back(survivor);
        world.blackHoles().clear();
        BlackHole hole;
        hole.id = 71;
        hole.mass = 5.0;
        hole.position = {875.0, 500.0};
        hole.velocity = {2400.0, 0.0};
        hole.hostGalaxyId = b.id;
        hole.originGalaxyId = b.id;
        world.blackHoles().push_back(hole);

        world.step();

        CHECK(world.denseCoresConsumed() == 1);
        CHECK(world.galaxiesConsumed() == 0);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        CHECK(countKind(world, EventKind::GalaxyConsumed) == 0);
        CHECK(world.galaxies().size() == 2);
        CHECK(world.galaxies()[1].central.type == CentralMassType::Consumed);
        CHECK(world.galaxies()[1].central.mass == 0.0);
        CHECK(world.galaxies()[1].stars.size() == 1);
        CHECK(world.galaxies()[1].stars.front().id == 901);
        CHECK(world.blackHoleCount() == 1);
        CHECK(world.blackHoles().front().consumedCores == 1);
        CHECK(world.blackHoles().front().mass > 5.0);
        CHECK(world.blackHoles().front().mass <= config.blackHoleMaxMass);
        CHECK(world.blackHoles().front().consumedGalaxies == 0);
    }

    // --- Seeded runs grow, shrink, drift and consume identically ----------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.galaxyInitialSpeedMax = 25.0;
        config.enableStarMergers = false;
        config.minStarMass = 30.0;
        config.maxStarMass = 30.0;
        config.massiveStarMassThreshold = 10.0;
        config.massiveStarLifespan = 0.5;
        config.blackHoleStarMassThreshold = 18.0;
        config.blackHoleInitialDriftSpeed = 120.0;
        config.blackHoleGalaxyPull = 0.2;
        config.blackHoleMaxSpeed = 400.0;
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
        CHECK(a.galaxiesConsumed() == 0);
        CHECK(a.denseCoresConsumed() == b.denseCoresConsumed());
        CHECK(a.blackHolesFormed() == b.blackHolesFormed());
        CHECK(a.starsConsumed() == b.starsConsumed());
        CHECK(sameEventSequence(a.events(), b.events()));
    }

    return gctest::report("core-black-hole-growth");
}
