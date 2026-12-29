// Ticket #10: galaxy collisions and interactions.
//
// Galaxies feel each other's gravity and move, encounters fling stars outward
// by exchanging energy, close pairs merge their central masses, and a galaxy
// that misses another passes straight through it. Everything stays
// deterministic.
#include "core/visualscene.h"
#include "scripted_scene_fixture.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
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
    config.enableStarMergers = false;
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

    // A seeded passage across two outputs can exchange Stars without a merge.
    {
        const Topology seam({DisplayRect{"A", 0, 0, 1920, 1080, 1},
                             DisplayRect{"B", 1920, 0, 1920, 1080, 1}});
        World world = gc_fixture::makeScriptedWorld(
            seam, 24301, 12, gc_fixture::ScriptedScene::Passage);
        std::map<std::uint64_t, std::uint64_t> originalHosts;
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                originalHosts.emplace(star.id, galaxy.id);
            }
        }
        for (int i = 0; i < 3000; ++i) {
            world.step();
        }
        CHECK(world.galaxies().size() == 2);
        CHECK(world.starCount() == originalHosts.size());
        CHECK(countKind(world, EventKind::StarCaptured) > 0);
        bool changedHosts = false;
        std::set<std::uint64_t> survivingIds;
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                CHECK(survivingIds.insert(star.id).second);
                CHECK(originalHosts.count(star.id) == 1);
                changedHosts |= originalHosts.at(star.id) != galaxy.id;
            }
        }
        CHECK(changedHosts);
    }

    // The same close passage triggers extra formation only with local dust.
    {
        WorldConfig config = encounterConfig();
        config.dust.maxNebulae = 1;
        config.dust.starFormationMeanIntervalSeconds = 1e12;
        config.galaxyInitialSpeedMax = 0.0;
        config.density.galaxiesPerLogicalPixelSquared = 2.0 / oneDisplay().coveredArea();
        const auto encounter = [&](double dustDensity, bool nearDust) {
            config.dust.dustPerLogicalPixelSquared = dustDensity;
            World world = World::generate(oneDisplay(), 24301, config);
            const Vec2 nebula = world.nebulae().front().position;
            const Vec2 midpoint = nearDust ? nebula
                : Vec2{nebula.x < 960.0 ? 1720.0 : 200.0, 540.0};
            for (std::size_t i = 0; i < world.galaxies().size(); ++i) {
                Galaxy &galaxy = world.galaxies()[i];
                const double side = i == 0 ? -1.0 : 1.0;
                const Vec2 center = midpoint + Vec2{side * 40.0, 0.0};
                for (Star &star : galaxy.stars) {
                    star.position += center - galaxy.center;
                }
                galaxy.center = center;
                galaxy.central.position = center;
            }
            return world;
        };
        World rich = encounter(1.0 / 2000.0, true);
        World poor = encounter(1.0 / 100000.0, true);
        World remote = encounter(1.0 / 2000.0, false);
        World repeat = rich;

        // A final partial-cost birth spends the last dust and starts collapse.
        config.dust.starburstIntervalSeconds = 0.5;
        config.cycle.endgameDustFraction = 0.0;
        World depleting = encounter(401.0 / oneDisplay().coveredArea(), true);

        for (int i = 0; i < 12 * 120; ++i) {
            rich.step();
            poor.step();
            remote.step();
            repeat.step();
            depleting.step();
        }
        CHECK(countKind(rich, EventKind::GalaxyCollision) == 1);
        CHECK(countKind(poor, EventKind::GalaxyCollision) == 1);
        CHECK(countKind(remote, EventKind::GalaxyCollision) == 1);
        CHECK(rich.galaxyMerges() == 0);
        CHECK(rich.starsFormed() >= 3);
        CHECK(poor.starsFormed() == 0);
        CHECK(remote.starsFormed() == 0);
        CHECK_NEAR(rich.dustConsumed(), rich.starsFormed() * config.dust.starFormationDustCost, 1e-9);
        CHECK(rich.dustRemaining() > 0.0);
        CHECK_NEAR(poor.dustRemaining(), poor.initialDust(), 0.0);
        CHECK_NEAR(remote.dustRemaining(), remote.initialDust(), 0.0);
        CHECK(rich.stateDigest() == repeat.stateDigest());
        CHECK(depleting.starsFormed() == 9);
        CHECK_NEAR(depleting.dustConsumed(), 401.0, 1e-9);
        CHECK_NEAR(depleting.dustRemaining(), 0.0, 0.0);
        CHECK(countKind(depleting, EventKind::DustDepleted) == 1);
        CHECK(countKind(depleting, EventKind::EndgameReached) == 1);
        CHECK(depleting.cyclePhase() == CyclePhase::Collapse);
        for (const Event &event : rich.events()) {
            if (event.kind == EventKind::StarFormed) {
                const Nebula &nebula = rich.nebulae().front();
                CHECK((Vec2{event.x, event.y} - nebula.position).length() < nebula.radius * 0.5);
                CHECK(event.tick <= 8 * 120);
            }
        }

        // The midpoint drifts into the Nebula after contact starts and stays
        // inside long enough that a repeat burst would produce extra births.
        World entering = encounter(1.0 / 1000.0, true);
        const Nebula &nebula = entering.nebulae().front();
        auto &pair = entering.galaxies();
        pair[1].central.mass = pair[0].central.mass;
        for (Galaxy &galaxy : pair) {
            const Vec2 offset{0.0, nebula.radius + 1.0};
            galaxy.center += offset;
            galaxy.central.position += offset;
            for (Star &star : galaxy.stars) {
                star.position += offset;
            }
            galaxy.velocity = Vec2{0.0, -10.0};
        }
        entering.step();
        CHECK(entering.activeEncounterCount() == 1);
        CHECK(entering.starsFormed() == 0);
        for (int i = 0; i < 120 && entering.starsFormed() == 0; ++i) {
            entering.step();
        }
        CHECK(entering.starsFormed() == 1);
        for (Galaxy &galaxy : pair) {
            galaxy.velocity = Vec2{};
        }
        const double burstEndsAt = nebula.starburstEndsAt;
        while (entering.elapsedSeconds() < burstEndsAt) {
            entering.step();
        }
        const auto burstBirths = entering.starsFormed();
        CHECK(burstBirths > 1);
        for (int i = 0; i < 120; ++i) {
            entering.step();
        }
        CHECK(entering.activeEncounterCount() == 1);
        CHECK(countKind(entering, EventKind::GalaxyCollision) == 1);
        const Vec2 midpoint = (pair[0].center + pair[1].center) * 0.5;
        CHECK((midpoint - nebula.position).length() < nebula.radius);
        CHECK(nebula.dust >= 8 * config.dust.starFormationDustCost);
        CHECK(nebula.starburstEndsAt == 0.0);
        CHECK(entering.starsFormed() == burstBirths);
        CHECK_NEAR(entering.dustConsumed(), burstBirths * config.dust.starFormationDustCost, 1e-9);
    }

    // A Star responds to a neighbouring field before either host enters
    // the encounter zone. World-space integration is independent of its label.
    {
        WorldConfig config;
        config.visualPrototype = true;
        config.enableGalaxyDynamics = false;
        World withNeighbour = World::generate(oneDisplay(), 24301, config);
        auto &galaxies = withNeighbour.galaxies();
        galaxies.resize(2);
        Galaxy &host = galaxies.front();
        Galaxy &neighbour = galaxies.back();
        CHECK(!host.stars.empty());
        neighbour.center = host.center + Vec2{4.0 * (host.radius + neighbour.radius), 0.0};
        neighbour.central.position = neighbour.center;
        World withoutNeighbour = withNeighbour;
        withoutNeighbour.galaxies().pop_back();
        withNeighbour.step();
        withoutNeighbour.step();
        const Vec2 extraVelocity = withNeighbour.galaxies()[0].stars[0].velocity
            - withoutNeighbour.galaxies()[0].stars[0].velocity;
        CHECK(extraVelocity.dot(neighbour.center - host.center) > 0.0);
    }

    // Both cores have to spiral into contact before relabelling the system.
    // The final mass includes both central masses and every retained Star.
    {
        WorldConfig config;
        // A massive swarm gives this controlled encounter sufficient orbital
        // friction to reach nuclear contact within the test window.
        config.minStarMass = 6.0;
        config.maxStarMass = 6.0;
        World world = gc_fixture::makeScriptedWorld(
            oneDisplay(), 24301, 1200, gc_fixture::ScriptedScene::Merger, config);
        const auto totalMass = [](const World &state) {
            double total = 0.0;
            for (const Galaxy &galaxy : state.galaxies()) {
                total += galaxy.central.mass;
                for (const Star &star : galaxy.stars)
                    total += star.mass;
            }
            return total;
        };
        const double startingMass = totalMass(world);
        const std::uint64_t startingStars = world.starCount();
        CHECK(startingStars == 42000);
        const double combinedCoreMass = world.galaxies()[0].central.mass + world.galaxies()[1].central.mass;
        double previousSeparation = 0.0;
        int overlappingTicks = 0;
        for (int i = 0; i < 6000 && world.galaxies().size() == 2; ++i) {
            const Galaxy &a = world.galaxies()[0];
            const Galaxy &b = world.galaxies()[1];
            previousSeparation = (a.center - b.center).length();
            overlappingTicks += previousSeparation < (a.radius + b.radius) * 0.4;
            world.step();
        }
        CHECK(overlappingTicks > 120);
        CHECK(previousSeparation < 5.0);
        CHECK(world.galaxies().size() == 1);
        CHECK(world.galaxyMerges() == 1);
        CHECK(world.starCount() == startingStars);
        CHECK_NEAR(world.galaxies().front().central.mass, combinedCoreMass, 1e-8);
        CHECK_NEAR(totalMass(world), startingMass, 1e-7);
    }

    // --- Close pairs merge their central masses ---------------------------
    {
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.enableBlackHoles = false;
        config.enableStarMergers = false;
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
