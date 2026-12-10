// Ticket #4: galaxy swarm, star and central-mass model.
#include "core/world.h"
#include "test_support.h"

#include <cmath>
#include <set>

using namespace galactic;

namespace {

Topology fourDisplays()
{
    return Topology({DisplayRect{"DP-1", 0, 0, 1920, 1080, 1.0},
                     DisplayRect{"DP-2", 1920, 0, 1920, 1080, 1.0},
                     DisplayRect{"DP-3", 0, 1080, 1920, 1080, 1.0},
                     DisplayRect{"DP-4", 1920, 1080, 1920, 1080, 1.5}});
}

} // namespace

int main()
{
    const Topology topology = fourDisplays();
    const WorldConfig config;
    const World world = World::generate(topology, 7, config);

    // --- Galaxy and star counts -------------------------------------------
    CHECK(world.galaxies().size() == world.sizing().expectedGalaxies);
    CHECK(!world.galaxies().empty());
    CHECK(world.starCount() == world.sizing().expectedStars);
    CHECK(world.starCount() > 0);

    // One central mass per galaxy.
    CHECK(world.centralMassCount() == world.galaxies().size());

    std::set<std::uint64_t> objectIds;
    std::set<CentralMassType> seenTypes;
    bool everyGalaxyHasStars = true;
    bool everyStarHasMassAndAge = true;
    bool everySwarmBound = true;
    bool centralMassTypesValid = true;

    const WorldBounds bounds = world.sizing().bounds;

    for (const Galaxy &galaxy : world.galaxies()) {
        CHECK(galaxy.stars.size() > 0);
        everyGalaxyHasStars = everyGalaxyHasStars && !galaxy.stars.empty();
        CHECK(galaxy.radius > 0.0);

        // Exactly one central mass, with a valid varying type.
        const CentralMass &central = galaxy.central;
        CHECK(central.mass > 0.0);
        CHECK(central.position.x == galaxy.center.x);
        CHECK(central.position.y == galaxy.center.y);
        CHECK(objectIds.insert(central.id).second);
        const auto typeValue = static_cast<std::uint8_t>(central.type);
        centralMassTypesValid = centralMassTypesValid && typeValue <= 2;
        seenTypes.insert(central.type);

        // Galaxy center lies inside the World.
        CHECK(bounds.contains(galaxy.center.x, galaxy.center.y));

        const double gm = kGravitationalConstant * central.mass;

        for (const Star &star : galaxy.stars) {
            // Every star carries mass and age.
            CHECK(star.mass > 0.0);
            CHECK(star.age >= 0.0);
            everyStarHasMassAndAge = everyStarHasMassAndAge && star.mass > 0.0 && star.age >= 0.0;
            CHECK(std::isfinite(star.position.x) && std::isfinite(star.position.y));
            CHECK(std::isfinite(star.velocity.x) && std::isfinite(star.velocity.y));
            CHECK(objectIds.insert(star.id).second);

            // Binding invariant: inside the swarm radius and slower than the
            // local escape velocity at the star's own radius.
            const double distance = (star.position - central.position).length();
            const double speed = star.velocity.length();
            const double localEscape = std::sqrt(2.0 * gm / std::max(distance, 1e-9));
            const bool inside = distance <= galaxy.radius * 1.001;
            const bool slowerThanEscape = speed > 0.0 && speed < localEscape;
            CHECK(inside);
            CHECK(slowerThanEscape);
            everySwarmBound = everySwarmBound && inside && slowerThanEscape;
        }
    }

    CHECK(everyGalaxyHasStars);
    CHECK(everyStarHasMassAndAge);
    CHECK(everySwarmBound);
    CHECK(centralMassTypesValid);
    // With several galaxies the seeded types vary.
    CHECK(seenTypes.size() >= 2);
    // Every galaxy gets the minimum swarm size when the budget allows.
    CHECK(world.sizing().expectedStars >= world.galaxies().size() * config.density.minStarsPerGalaxy);

    // --- Procedural determinism -------------------------------------------
    const World same = World::generate(topology, 7, config);
    const World different = World::generate(topology, 8, config);
    CHECK(same.stateDigest() == world.stateDigest());
    CHECK(different.stateDigest() != world.stateDigest());

    // A different topology yields a different expected galaxy count when the
    // area changes enough (one display versus four).
    const Topology one({DisplayRect{"DP-1", 0, 0, 1920, 1080, 1.0}});
    const World oneWorld = World::generate(one, 7, config);
    CHECK(oneWorld.galaxies().size() < world.galaxies().size());

    // --- Swarms stay bound while stepping ---------------------------------
    World moving = World::generate(topology, 7, config);
    for (int i = 0; i < 240; ++i) {
        moving.step();
    }
    bool stillBound = true;
    for (const Galaxy &galaxy : moving.galaxies()) {
        const double gm = kGravitationalConstant * galaxy.central.mass;
        for (const Star &star : galaxy.stars) {
            const double distance = (star.position - galaxy.central.position).length();
            const double speed = star.velocity.length();
            // Specific orbital energy < 0 means the orbit is bound.
            const double energy = 0.5 * speed * speed - gm / std::max(distance, 1e-9);
            stillBound = stillBound && distance < galaxy.radius * 2.0 && energy < 0.0;
        }
    }
    CHECK(stillBound);

    return gctest::report("core-galaxy-swarm");
}
