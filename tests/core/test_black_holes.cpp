// Ticket #8: black hole formation inside galaxies and star consumption.
//
// A black hole is a World object: the most massive stars leave one behind when
// they collapse, it captures stars inside a mass-scaled radius, the swarm
// shrinks, and every capture is reported as an event. The D-Bus lifecycle
// propagation is a separate ticket (#24); this only proves the core model.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <set>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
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

WorldConfig collapseConfig()
{
    WorldConfig config;
    config.minStarMass = 40.0;
    config.maxStarMass = 40.0;
    config.includeAnchors = false;
    config.minCentralMass = 20.0;
    config.maxCentralMass = 20.0;
    config.blackHoleHorizonScale = 0.5;
    config.massiveStarMassThreshold = 10.0;
    config.massiveStarLifespan = 2.0;
    config.dust.dustPerLogicalPixelSquared = 0.0; // isolate the collapse
    config.density.starsPerLogicalPixelSquared = 1.0 / 5000.0; // dense swarms
    config.blackHoleStarMassThreshold = 18.0;
    config.enableStarMergers = false;
    config.blackHoleInitialDriftSpeed = 0.0;
    config.blackHoleGalaxyPull = 0.0;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    return config;
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();

    // --- The event horizon radius is proportional to mass -----------------
    {
        const WorldConfig config;
        const double r1 = blackHoleHorizonRadius(1.0, config);
        const double r8 = blackHoleHorizonRadius(8.0, config);
        const double r64 = blackHoleHorizonRadius(64.0, config);
        CHECK(r1 > 0.0);
        CHECK(r8 > r1);
        CHECK(r64 > r8);
        // Linear scaling: 8x the mass is 8x the radius.
        CHECK_NEAR(r8, r1 * 8.0, 1e-12);
        CHECK_NEAR(r64, r8 * 8.0, 1e-12);
        CHECK_NEAR(r1, config.blackHoleHorizonScale, 1e-15);
        CHECK(blackHoleHorizonRadius(0.0, config) == 0.0);
        CHECK(blackHoleHorizonRadius(-4.0, config) == 0.0);
    }

    // --- A default World (stars below the collapse threshold) makes none --
    {
        World world = World::generate(topology, 40, WorldConfig{});
        CHECK(world.blackHoleCount() == 0);
        for (int i = 0; i < 300; ++i) {
            world.step();
        }
        CHECK(world.blackHoleCount() == 0);
        CHECK(world.blackHolesFormed() == 0);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
        // Seeded central black holes may consume a Star on their own horizon,
        // but no roaming hole forms and every capture is accounted once.
        CHECK(world.starsConsumed() == countKind(world, EventKind::StarConsumed));
    }

    // --- Black holes form inside galaxies and eat their stars -------------
    {
        WorldConfig config = collapseConfig();
        World world = World::generate(topology, 41, config);
        const std::uint64_t initialStars = world.starCount();
        const std::size_t initialGalaxies = world.galaxies().size();
        CHECK(initialStars > 0);
        CHECK(world.blackHoleCount() == 0); // nothing exists at t=0

        // Keep this fixture focused on roaming collapse and capture.
        std::set<std::uint64_t> initialIds;
        for (Galaxy &galaxy : world.galaxies()) {
            galaxy.central.type = CentralMassType::DenseCore;
            CHECK(galaxy.central.position.x == galaxy.center.x);
            for (const Star &star : galaxy.stars) {
                initialIds.insert(star.id);
            }
        }

        std::set<std::uint64_t> consumedIds;
        for (int i = 0; i < 2000; ++i) {
            world.step();
            for (const Event &event : world.events()) {
                if (event.kind == EventKind::StarConsumed && event.tick == world.tick()) {
                    consumedIds.insert(event.objectId);
                }
            }
        }

        CHECK(world.blackHolesFormed() > 0);
        CHECK(world.blackHoleCount() > 0);
        CHECK(world.blackHoleCount() <= config.maxBlackHoles);
        CHECK(world.blackHolesFormed() == countKind(world, EventKind::BlackHoleFormed));
        CHECK(world.starsConsumed() > 0);
        CHECK(world.starsConsumed() == countKind(world, EventKind::StarConsumed));
        CHECK(world.starsConsumed() == consumedIds.size());

        // Every consumed star is one that existed; captures are real removals.
        bool everyConsumedExisted = true;
        for (std::uint64_t id : consumedIds) {
            everyConsumedExisted = everyConsumedExisted && initialIds.count(id) > 0;
        }
        CHECK(everyConsumedExisted);

        // The swarm shrinks: initial minus supernovae minus captures.
        CHECK(world.starCount() + world.supernovaCount() + world.starsConsumed() == initialStars);
        CHECK(world.starCount() < initialStars);
        CHECK(world.galaxies().size() == initialGalaxies);

        // Every hole knows a live origin Galaxy. Coalescence can free the
        // roaming cap and drift products beyond their birth swarm (#80), so
        // only origin ownership and valid geometry are invariants here.
        std::set<std::uint64_t> galaxyIds;
        for (const Galaxy &galaxy : world.galaxies()) {
            galaxyIds.insert(galaxy.id);
        }
        bool everyHoleHasValidOrigin = true;
        for (const BlackHole &hole : world.blackHoles()) {
            CHECK(hole.mass > 0.0);
            CHECK(hole.originGalaxyId != 0);
            CHECK(galaxyIds.count(hole.originGalaxyId) > 0);
            CHECK(std::isfinite(hole.position.x) && std::isfinite(hole.position.y));
            everyHoleHasValidOrigin = everyHoleHasValidOrigin
                && galaxyIds.count(hole.originGalaxyId) > 0;
        }
        CHECK(everyHoleHasValidOrigin);

        // A hole that ate reports the mass it took; the event carries it.
        bool everyConsumedMassPositive = true;
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::StarConsumed) {
                everyConsumedMassPositive = everyConsumedMassPositive && event.mass > 0.0 && event.radius > 0.0;
            }
        }
        CHECK(everyConsumedMassPositive);

        // Black holes are objects, never clouds: they ride the object stream.
        const RenderFrame frame = buildViewModel(world);
        std::size_t renderedHoles = 0;
        for (const RenderObject &object : frame.objects) {
            if (object.kind == RenderKind::BlackHole) {
                ++renderedHoles;
                CHECK(object.radius > 0.0);
                CHECK(object.brightness > 0.0);
            }
        }
        CHECK(renderedHoles > 0);
        for (const RenderObject &cloud : frame.clouds) {
            CHECK(cloud.kind != RenderKind::BlackHole);
        }
    }

    // --- Seeded runs form and feed identically ----------------------------
    {
        const WorldConfig config = collapseConfig();
        World a = World::generate(topology, 42, config);
        World b = World::generate(topology, 42, config);
        CHECK(a.stateDigest() == b.stateDigest());
        for (int i = 0; i < 1200; ++i) {
            a.step();
            b.step();
        }
        CHECK(a.stateDigest() == b.stateDigest());
        CHECK(a.blackHolesFormed() == b.blackHolesFormed());
        CHECK(a.blackHolesFormed() > 0);
        CHECK(a.starsConsumed() == b.starsConsumed());
        CHECK(a.starsConsumed() > 0);
        CHECK(sameEventSequence(a.events(), b.events()));
    }

    return gctest::report("core-black-holes");
}
