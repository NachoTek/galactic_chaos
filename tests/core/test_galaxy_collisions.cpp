// Ticket #10: galaxy collisions and interactions.
//
// Galaxies feel each other's gravity and move, encounters fling stars outward
// by exchanging energy, close pairs merge their central masses, and a galaxy
// that misses another passes straight through it. Everything stays
// deterministic.
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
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

WorldConfig encounterConfig()
{
    WorldConfig config;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.enableBlackHoles = false; // isolate galaxy-galaxy physics
    config.galaxyInitialSpeedMax = 40.0;
    config.galaxyMaxSpeed = 80.0;
    config.galaxyMergeRadiusFactor = 0.0; // pass through
    config.galaxyEncounterBoost = 40.0;
    return config;
}

} // namespace

int main()
{
    // --- Galaxies exert gravity on each other and move --------------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.enableBlackHoles = false;
        config.galaxyInitialSpeedMax = 0.0; // no seeded motion: gravity only
        World world = World::generate(fourDisplays(), 80, config);
        std::vector<Vec2> before;
        for (const Galaxy &galaxy : world.galaxies()) {
            before.push_back(galaxy.center);
        }
        for (int i = 0; i < 2000; ++i) {
            world.step();
        }
        bool someMoved = false;
        for (std::size_t i = 0; i < world.galaxies().size() && i < before.size(); ++i) {
            const Galaxy &galaxy = world.galaxies()[i];
            someMoved = someMoved || (galaxy.center - before[i]).length() > 0.1;
            CHECK(std::isfinite(galaxy.center.x) && std::isfinite(galaxy.center.y));
            // The central mass always rides at the galaxy centre.
            CHECK(galaxy.central.position.x == galaxy.center.x);
            CHECK(galaxy.central.position.y == galaxy.center.y);
            CHECK(galaxy.velocity.length() <= config.galaxyMaxSpeed + 1e-9);
        }
        CHECK(someMoved);
    }

    // --- Encounters fling stars while galaxies pass through ---------------
    {
        const WorldConfig config = encounterConfig();
        World world = World::generate(fourDisplays(), 81, config);
        const std::size_t initialGalaxies = world.galaxies().size();
        const std::uint64_t initialStars = world.starCount();
        CHECK(initialGalaxies >= 4);

        for (int i = 0; i < 6000; ++i) {
            world.step();
        }

        CHECK(countKind(world, EventKind::GalaxyCollision) > 0);
        CHECK(world.galaxyMerges() == 0);
        // Passing through: nothing is destroyed when merging is disabled.
        CHECK(world.galaxies().size() == initialGalaxies);
        CHECK(world.starCount() == initialStars);

        // Energy exchange: stars were thrown clean out of their orbits.
        CHECK(countKind(world, EventKind::StarFlung) > 0);
        std::size_t unbound = 0;
        for (const Galaxy &galaxy : world.galaxies()) {
            const double gm = kGravitationalConstant * galaxy.central.mass;
            for (const Star &star : galaxy.stars) {
                const double distance = std::max((star.position - galaxy.central.position).length(), 1e-9);
                const double energy = 0.5 * star.velocity.lengthSquared() - gm / distance;
                unbound += energy >= 0.0 ? 1 : 0;
            }
        }
        CHECK(unbound > 0);

        // Every collision event is a real, finite location.
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::GalaxyCollision) {
                CHECK(std::isfinite(event.x) && std::isfinite(event.y));
                CHECK(event.radius > 0.0);
            }
        }
    }

    // --- Close pairs merge their central masses ---------------------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.enableBlackHoles = false;
        config.galaxyInitialSpeedMax = 60.0;
        config.galaxyMaxSpeed = 120.0;
        config.galaxyMergeRadiusFactor = 0.8;

        World world = World::generate(fourDisplays(), 91, config);
        const std::size_t initialGalaxies = world.galaxies().size();
        const std::uint64_t initialStars = world.starCount();
        std::set<std::uint64_t> initialIds;
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                initialIds.insert(star.id);
            }
        }
        CHECK(initialGalaxies >= 4);

        for (int i = 0; i < 6000; ++i) {
            world.step();
        }

        CHECK(world.galaxyMerges() > 0);
        CHECK(world.galaxyMerges() == countKind(world, EventKind::GalaxyMerged));
        CHECK(world.galaxies().size() < initialGalaxies);
        // Merging conserves the swarm: no star is destroyed, they change galaxy.
        CHECK(world.starCount() == initialStars);
        for (const Galaxy &galaxy : world.galaxies()) {
            CHECK(galaxy.central.mass > 0.0);
            CHECK(!galaxy.stars.empty());
            for (const Star &star : galaxy.stars) {
                CHECK(initialIds.count(star.id) > 0);
            }
        }
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::GalaxyMerged) {
                CHECK(event.mass > 0.0);
                CHECK(event.radius > 0.0);
            }
        }
    }

    // --- Seeded runs collide, fling and merge identically -----------------
    {
        WorldConfig config = encounterConfig();
        config.galaxyInitialSpeedMax = 35.0;

        World a = World::generate(fourDisplays(), 92, config);
        World b = World::generate(fourDisplays(), 92, config);
        CHECK(a.stateDigest() == b.stateDigest());
        for (int i = 0; i < 3000; ++i) {
            a.step();
            b.step();
        }
        CHECK(a.stateDigest() == b.stateDigest());
        CHECK(countKind(a, EventKind::GalaxyCollision) == countKind(b, EventKind::GalaxyCollision));
        CHECK(countKind(a, EventKind::GalaxyCollision) > 0);
        CHECK(a.galaxyMerges() == b.galaxyMerges());
        CHECK(sameEventSequence(a.events(), b.events()));
    }

    // --- A smaller, one-display World still behaves -----------------------
    {
        WorldConfig config = encounterConfig();
        config.galaxyInitialSpeedMax = 30.0;
        World world = World::generate(oneDisplay(), 93, config);
        CHECK(!world.galaxies().empty());
        for (int i = 0; i < 1000; ++i) {
            world.step();
        }
        bool finite = true;
        for (const Galaxy &galaxy : world.galaxies()) {
            finite = finite && std::isfinite(galaxy.center.x) && std::isfinite(galaxy.center.y);
            for (const Star &star : galaxy.stars) {
                finite = finite && std::isfinite(star.position.x) && std::isfinite(star.position.y);
            }
        }
        CHECK(finite);
    }

    return gctest::report("core-galaxy-collisions");
}
