// Ticket #4: galaxy swarm, star and central-mass model.
#include "core/world.h"
#include "core/visualscene.h"
#include "core/viewmodel.h"
#include "core/stellar.h"
#include "test_support.h"

#include <algorithm>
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

    // An ordinary Survey starts with established, mixed-age swarms.
    const World survey = makeVisualWorld(one, 24301, kDefaultVisualDensity, VisualScene::Survey);
    const World replay = makeVisualWorld(one, 24301, kDefaultVisualDensity, VisualScene::Survey);
    CHECK(survey.stateDigest() == replay.stateDigest());
    std::size_t brownDwarfs = 0, redDwarfs = 0, sunLike = 0, massive = 0;
    std::size_t evolvedGiants = 0;
    Star seededWhiteDwarf;
    double youngest = 1e30, oldest = 0.0;
    for (const Galaxy &galaxy : survey.galaxies()) {
        for (const Star &star : galaxy.stars) {
            if (star.mass < 0.075) {
                ++brownDwarfs;
                CHECK(star.velocity.lengthSquared() > 0.0);
            } else if (star.mass < 0.65) {
                ++redDwarfs;
            } else if (star.mass < survey.config().massiveStarMassThreshold) {
                ++sunLike;
            } else {
                ++massive;
            }
            const auto properties = stellarProperties(star);
            evolvedGiants += properties.stage == StellarStage::Giant
                || properties.stage == StellarStage::Supergiant;
            if (seededWhiteDwarf.id == 0 && properties.stellarClass == StellarClass::WhiteDwarf)
                seededWhiteDwarf = star;
            youngest = std::min(youngest, star.age);
            oldest = std::max(oldest, star.age);
        }
    }
    CHECK(brownDwarfs > survey.starCount() / 20);
    CHECK(redDwarfs > survey.starCount() / 2);
    CHECK(sunLike > survey.starCount() / 20);
    CHECK(massive > 0);
    CHECK(massive < survey.starCount() / 100);
    CHECK(evolvedGiants > 0);
    CHECK(youngest < 5.0);
    CHECK(oldest > 3600.0);

    // A remnant in the ordinary opening population is an orbiting, capturable
    // Star. Plant a roaming hole on its path after observing that motion.
    CHECK(seededWhiteDwarf.id != 0);
    if (seededWhiteDwarf.id != 0) {
        const RenderFrame opening = buildViewModel(survey);
        const auto core = std::find_if(opening.objects.begin(), opening.objects.end(),
            [&](const RenderObject &object) { return object.id == seededWhiteDwarf.id; });
        CHECK(core != opening.objects.end());
        if (core != opening.objects.end()) {
            CHECK(core->radius >= 0.30);
            CHECK(core->radius < 0.45);
        }

        World moving = survey;
        moving.step();
        Star moved;
        for (const Galaxy &galaxy : moving.galaxies()) {
            for (const Star &star : galaxy.stars) {
                if (star.id == seededWhiteDwarf.id)
                    moved = star;
            }
        }
        CHECK(moved.id == seededWhiteDwarf.id);
        CHECK(moved.mass > 0.0);
        CHECK(moved.mass == seededWhiteDwarf.mass);
        CHECK((moved.position - seededWhiteDwarf.position).lengthSquared() > 0.0);

        BlackHole hole;
        hole.id = 1000000;
        hole.mass = 24.0;
        hole.position = moved.position;
        moving.blackHoles().push_back(hole);
        const auto cursor = moving.eventCursor();
        moving.step();
        const auto events = moving.eventsSince(cursor);
        CHECK(std::any_of(events.begin(), events.end(), [&](const Event &event) {
            return event.kind == EventKind::StarConsumed && event.objectId == moved.id
                && event.mass == moved.mass;
        }));
    }

    // Fixed-mass Worlds isolate size, temperature and luminosity from
    // morphology and the observer's View. A brown dwarf cools as it orbits.
    {
        auto fixedMass = [&](double mass) {
            WorldConfig settings;
            settings.minStarMass = mass;
            settings.maxStarMass = mass;
            settings.enableBlackHoles = false;
            settings.enableGalaxyDynamics = false;
            settings.enableStarMergers = false;
            settings.dust.starFormationMeanIntervalSeconds = 0.0;
            World fixed = World::generate(one, 24301, settings);
            for (Galaxy &galaxy : fixed.galaxies()) {
                for (Star &star : galaxy.stars)
                    star.age = 0.0;
            }
            return fixed;
        };
        auto firstDrawnStar = [](const World &world) {
            const RenderFrame frame = buildViewModel(world);
            const auto star = std::find_if(frame.objects.begin(), frame.objects.end(),
                [](const RenderObject &object) { return object.kind == RenderKind::Star; });
            return star == frame.objects.end() ? RenderObject{} : *star;
        };
        World brown = fixedMass(0.05);
        World red = fixedMass(0.4);
        const auto brownBefore = firstDrawnStar(brown);
        const auto redBefore = firstDrawnStar(red);
        const auto sun = firstDrawnStar(fixedMass(1.0));
        const auto hot = firstDrawnStar(fixedMass(10.0));
        CHECK(brownBefore.radius < redBefore.radius);
        CHECK(redBefore.radius < sun.radius);
        CHECK(sun.radius < hot.radius);
        CHECK(brownBefore.brightness < redBefore.brightness);
        CHECK(redBefore.brightness < sun.brightness);
        CHECK(sun.brightness < hot.brightness);
        CHECK(brownBefore.red > brownBefore.blue);
        CHECK(redBefore.red > redBefore.blue);
        CHECK(hot.blue > hot.red);

        const std::uint64_t redCount = red.starCount();
        for (int i = 0; i < 3600; ++i) {
            brown.step(1.0);
            red.step(1.0);
        }
        const auto brownAfter = firstDrawnStar(brown);
        CHECK(brownAfter.id == brownBefore.id);
        CHECK(brownAfter.x != brownBefore.x || brownAfter.y != brownBefore.y);
        CHECK(brownAfter.brightness < brownBefore.brightness);
        CHECK(red.starCount() == redCount);
        CHECK(red.supernovaCount() == 0);
    }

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
