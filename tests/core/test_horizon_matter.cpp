// Ticket #79: dense cores and Nebula dust are consumed only at the horizon.
//
// A close pass outside the horizon leaves a dense core and its Stars intact.
// Crossing the horizon consumes the dense core while the surviving swarm
// remains individually simulated. An extended Nebula loses only the material
// that crosses the horizon; its remaining dust stays in the finite budget.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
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

const Event *firstKind(const World &world, EventKind kind)
{
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            return &event;
        }
    }
    return nullptr;
}

WorldConfig controlledConfig()
{
    WorldConfig config;
    config.density.starsPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.galaxiesPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.minStarsPerGalaxy = 1;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.enableGalaxyDynamics = false;
    config.galaxyMergeRadiusFactor = 0.0;
    config.galaxyMaxSpeed = 1.0e6;
    config.enableStarMergers = false;
    config.enableBlackHoles = true;
    config.massiveStarMassThreshold = 1.0e9;
    config.blackHoleStarMassThreshold = 1.0e9;
    config.blackHoleHorizonScale = 1.0;
    config.blackHoleFeedGain = 0.08;
    config.blackHoleMaxGainPerMeal = 0.5;
    config.blackHoleMaxGainPerGalaxy = 4.0;
    config.blackHoleInitialDriftSpeed = 0.0;
    config.blackHoleGalaxyPull = 0.0;
    config.blackHoleMaxSpeed = 1.0e6;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    return config;
}

void resetToGalaxy(World &world, bool centralBlackHole, double centralMass, const Vec2 &center,
                   const Vec2 &velocity = {})
{
    world.galaxies().resize(1);
    Galaxy &galaxy = world.galaxies().front();
    galaxy.stars.clear();
    galaxy.remnants.clear();
    galaxy.center = center;
    galaxy.velocity = velocity;
    galaxy.radius = 2000.0;
    galaxy.central.position = center;
    galaxy.central.mass = centralMass;
    galaxy.central.type = centralBlackHole ? CentralMassType::BlackHole : CentralMassType::DenseCore;
    world.blackHoles().clear();
}

void addGalaxy(World &world, std::uint64_t id, CentralMassType type, double centralMass,
               const Vec2 &center, const Vec2 &velocity)
{
    Galaxy galaxy;
    galaxy.id = id;
    galaxy.name = "planted-" + std::to_string(id);
    galaxy.center = center;
    galaxy.velocity = velocity;
    galaxy.radius = 2000.0;
    galaxy.central.id = id * 1000 + 1;
    galaxy.central.type = type;
    galaxy.central.mass = centralMass;
    galaxy.central.position = center;
    world.galaxies().push_back(std::move(galaxy));
}

void plantStar(World &world, std::size_t galaxyIndex, std::uint64_t id, const Vec2 &position,
               const Vec2 &velocity)
{
    Star star;
    star.id = id;
    star.mass = 2.0;
    star.position = position;
    star.velocity = velocity;
    world.galaxies()[galaxyIndex].stars.push_back(star);
}

WorldConfig nebulaConfig(const Vec2 &focus)
{
    WorldConfig config = controlledConfig();
    config.dust.dustPerLogicalPixelSquared = 1.0 / 1000.0;
    config.dust.nebulaePerLogicalPixelSquared = 0.0;
    config.dust.minNebulae = 1;
    config.dust.maxNebulae = 1;
    config.dust.nebulaFocus = focus;
    config.dust.nebulaRadiusFactor = 0.05;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    return config;
}

void plantHole(World &world, std::uint64_t id, double mass, const Vec2 &position,
               const Vec2 &velocity)
{
    BlackHole hole;
    hole.id = id;
    hole.mass = mass;
    hole.position = position;
    hole.velocity = velocity;
    hole.hostGalaxyId = world.galaxies().front().id;
    hole.originGalaxyId = world.galaxies().front().id;
    world.blackHoles().push_back(hole);
}

bool hasStar(const World &world, std::size_t galaxyIndex, std::uint64_t id)
{
    for (const Star &star : world.galaxies()[galaxyIndex].stars) {
        if (star.id == id) {
            return true;
        }
    }
    return false;
}

} // namespace

int main()
{
    // --- Roaming hole: a near miss leaves core and Stars intact ------------
    {
        World world = World::generate(oneDisplay(), 790, controlledConfig());
        resetToGalaxy(world, false, 300.0, {100.0, 100.0});
        plantStar(world, 0, 901, {300.0, 100.0}, {});
        // The swept path stays outside the 5-unit horizon.
        plantHole(world, 801, 5.0, {80.0, 106.0}, {2400.0, 0.0});
        world.step();

        CHECK(world.denseCoresConsumed() == 0);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 0);
        CHECK(countKind(world, EventKind::GalaxyConsumed) == 0);
        CHECK(world.galaxies().size() == 1);
        const Galaxy &galaxy = world.galaxies().front();
        CHECK(galaxy.central.type == CentralMassType::DenseCore);
        CHECK_NEAR(galaxy.central.mass, 300.0, 0.0);
        CHECK(hasStar(world, 0, 901));
        CHECK(world.blackHoles()[0].consumedCores == 0);

        const RenderFrame frame = buildViewModel(world);
        bool coreRendered = false;
        for (const RenderObject &object : frame.objects) {
            if (object.id == galaxy.central.id) {
                coreRendered = object.kind == RenderKind::CentralMass;
            }
        }
        CHECK(coreRendered);
    }

    // --- Roaming hole: crossing consumes the core, not the Galaxy ----------
    {
        const WorldConfig config = controlledConfig();
        World world = World::generate(oneDisplay(), 791, config);
        resetToGalaxy(world, false, 300.0, {100.0, 100.0});
        const std::uint64_t galaxyId = world.galaxies().front().id;
        const std::uint64_t coreId = world.galaxies().front().central.id;
        const std::set<std::uint64_t> starIds = {901, 902};
        plantStar(world, 0, 901, {300.0, 100.0}, {1.0, 0.0});
        plantStar(world, 0, 902, {100.0, 300.0}, {0.0, 1.0});
        plantHole(world, 802, 5.0, {80.0, 100.0}, {2400.0, 0.0});

        const double holeMassBefore = world.blackHoles().front().mass;
        world.step();

        CHECK(world.denseCoresConsumed() == 1);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        CHECK(countKind(world, EventKind::GalaxyConsumed) == 0);
        CHECK(world.galaxiesConsumed() == 0);
        CHECK(world.galaxies().size() == 1);
        const Galaxy &galaxy = world.galaxies().front();
        CHECK(galaxy.id == galaxyId);
        CHECK(galaxy.central.id == coreId);
        CHECK(galaxy.central.type == CentralMassType::Consumed);
        CHECK(galaxy.central.mass == 0.0);
        CHECK(galaxy.stars.size() == starIds.size());
        CHECK(hasStar(world, 0, 901));
        CHECK(hasStar(world, 0, 902));

        const Event *event = firstKind(world, EventKind::DenseCoreConsumed);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK(event->tick == world.tick());
            CHECK(event->objectId == coreId);
            CHECK_NEAR(event->mass, 300.0, 1e-9);
            CHECK_NEAR(event->radius, 5.0, 1e-12);
            CHECK(std::isfinite(event->x) && std::isfinite(event->y));
        }

        // The feeding hole grew and recorded the core meal.
        CHECK(world.blackHoles().front().consumedCores == 1);
        CHECK(world.blackHoles().front().mass > holeMassBefore);
        CHECK(world.blackHoles().front().mass <= config.blackHoleMaxMass);

        // Frames: the dense-core object is gone, exterior Stars remain.
        CHECK(world.centralMassCount() == 0);
        const RenderFrame frame = buildViewModel(world);
        bool coreRendered = false;
        std::set<std::uint64_t> renderedStars;
        for (const RenderObject &object : frame.objects) {
            if (object.id == coreId) {
                coreRendered = true;
            }
            if (object.kind == RenderKind::Star) {
                renderedStars.insert(object.id);
            }
        }
        CHECK(!coreRendered);
        CHECK(renderedStars == starIds);

        // Stepping again does not consume the core twice or remove Stars.
        world.step();
        CHECK(world.denseCoresConsumed() == 1);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        CHECK(world.galaxies().front().stars.size() == starIds.size());
    }

    // --- Central hole: relative swept crossing consumes another core ------
    {
        WorldConfig config = controlledConfig();
        config.enableGalaxyDynamics = true;
        World world = World::generate(oneDisplay(), 792, config);
        world.galaxies().clear();
        world.blackHoles().clear();
        addGalaxy(world, 10, CentralMassType::BlackHole, 5.0, {100.0, 100.0}, {1200.0, 0.0});
        addGalaxy(world, 20, CentralMassType::DenseCore, 300.0, {120.0, 100.0}, {-1200.0, 0.0});
        plantStar(world, 1, 911, {500.0, 300.0}, {});
        const std::uint64_t coreId = world.galaxies()[1].central.id;
        const double centralMassBefore = world.galaxies()[0].central.mass;

        world.step();

        CHECK(world.denseCoresConsumed() == 1);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        CHECK(world.galaxies().size() == 2);
        CHECK(world.galaxies()[0].central.type == CentralMassType::BlackHole);
        CHECK(world.galaxies()[0].central.mass > centralMassBefore);
        CHECK(world.galaxies()[1].central.type == CentralMassType::Consumed);
        CHECK(world.galaxies()[1].central.mass == 0.0);
        CHECK(hasStar(world, 1, 911));
        const Event *event = firstKind(world, EventKind::DenseCoreConsumed);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK(event->objectId == coreId);
            CHECK_NEAR(event->radius, 5.0, 1e-12);
        }
    }

    // --- Nebula overlapping the horizon loses only the overlap area --------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        World world = World::generate(oneDisplay(), 794, config);
        resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
        CHECK(world.nebulae().size() == 1);
        const Nebula &cloud = world.nebulae().front();
        const double cloudRadius = cloud.radius;
        const double initialDust = cloud.initialDust;
        const double horizon = cloudRadius * 0.5;
        plantHole(world, 804, horizon, cloudCenter, {});

        world.step();

        // A horizon fully inside the cloud captures exactly its area share.
        const double expectedFraction = (horizon * horizon) / (cloudRadius * cloudRadius);
        const double expectedCaptured = initialDust * expectedFraction;
        const Nebula &after = world.nebulae().front();
        CHECK_NEAR(world.dustCaptured(), expectedCaptured, 1e-6);
        CHECK_NEAR(after.dust, initialDust - expectedCaptured, 1e-6);
        CHECK_NEAR(world.dustRemaining(), after.dust, 1e-9);
        CHECK_NEAR(world.initialDust(), initialDust, 0.0);
        CHECK_NEAR(world.dustConsumed(), expectedCaptured, 1e-6);
        CHECK(after.dust > 0.0);
        CHECK_NEAR(after.brightness(), 1.0 - expectedFraction, 1e-9);
        CHECK(after.radius > 0.0);
        CHECK(world.blackHoles()[0].consumedDust > 0.0);
        CHECK(world.blackHoles()[0].mass == horizon);

        CHECK(countKind(world, EventKind::DustCaptured) == 1);
        const Event *event = firstKind(world, EventKind::DustCaptured);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK(event->tick == world.tick());
            CHECK(event->objectId == after.id);
            CHECK_NEAR(event->mass, expectedCaptured, 1e-6);
            CHECK_NEAR(event->radius, horizon, 1e-12);
            CHECK(std::isfinite(event->x) && std::isfinite(event->y));
        }

        // The Frame keeps the cloud outside the horizon with its updated fade.
        const RenderFrame frame = buildViewModel(world);
        CHECK_NEAR(frame.initialDust, initialDust, 0.0);
        CHECK_NEAR(frame.dustRemaining, after.dust, 1e-9);
        CHECK(frame.clouds.size() == 1);
        if (!frame.clouds.empty()) {
            CHECK(frame.clouds.front().id == after.id);
            CHECK(frame.clouds.front().kind == RenderKind::Nebula);
            CHECK(frame.clouds.front().radius > 0.0);
            CHECK(frame.clouds.front().brightness < 1.0);
            CHECK(frame.clouds.front().brightness > 0.0);
        }

        // The same static overlap does not drain the remaining cloud again.
        const double dustAfterOne = after.dust;
        const double holeMassAfterOne = world.blackHoles().front().mass;
        world.step();
        world.step();
        CHECK_NEAR(world.nebulae().front().dust, dustAfterOne, 1e-9);
        CHECK_NEAR(world.blackHoles().front().mass, holeMassAfterOne, 1e-9);
        CHECK(countKind(world, EventKind::DustCaptured) == 1);
    }

    // --- Nebula near miss loses no dust ------------------------------------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        World world = World::generate(oneDisplay(), 795, config);
        resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
        const Nebula &cloud = world.nebulae().front();
        const double horizon = cloud.radius * 0.25;
        plantHole(world, 805, horizon, cloudCenter + Vec2{cloud.radius + horizon + 2.0, 0.0}, {});

        world.step();

        CHECK(world.dustCaptured() == 0.0);
        CHECK_NEAR(world.nebulae().front().dust, cloud.initialDust, 0.0);
        CHECK(countKind(world, EventKind::DustCaptured) == 0);
        CHECK(world.blackHoles()[0].consumedDust == 0.0);
    }

    // --- Partial edge overlap removes only the intersecting lens -----------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        World world = World::generate(oneDisplay(), 796, config);
        resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
        const Nebula &cloud = world.nebulae().front();
        const double initialDust = cloud.initialDust;
        const double radius = cloud.radius;
        // Equal-radius circles with centres one radius apart overlap by
        // (2*pi/3 - sqrt(3)/2) R^2, a fraction 0.391002 of the cloud disc.
        plantHole(world, 806, radius, cloudCenter + Vec2{radius, 0.0}, {});

        world.step();

        const double expectedFraction = (2.0 * 3.14159265358979323846 / 3.0
                                         - 0.86602540378443864676)
            / 3.14159265358979323846;
        const double expectedCaptured = initialDust * expectedFraction;
        const Nebula &after = world.nebulae().front();
        CHECK_NEAR(world.dustCaptured(), expectedCaptured, 1e-3 * initialDust);
        CHECK_NEAR(after.dust, initialDust - expectedCaptured, 1e-3 * initialDust);
        CHECK(after.dust > 0.5 * initialDust);
        CHECK(after.brightness() > 0.5 && after.brightness() < 1.0);
        CHECK_NEAR(world.dustRemaining(), after.dust, 1e-9);
        CHECK_NEAR(world.dustConsumed(), world.dustCaptured(), 1e-9);
    }

    // --- A cloud passed through by a horizon loses a partial stream --------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        const auto run = [&](World &world) {
            resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
            const Nebula &cloud = world.nebulae().front();
            const double horizon = cloud.radius * 0.125;
            plantHole(world, 807, horizon,
                      cloudCenter - Vec2{cloud.radius + horizon + 10.0, 0.0},
                      {600.0, 0.0});
            for (int i = 0; i < 90; ++i) {
                world.step();
            }
        };
        World world = World::generate(oneDisplay(), 797, config);
        const double initialDust = world.nebulae().front().initialDust;
        run(world);

        const Nebula &after = world.nebulae().front();
        CHECK(world.dustCaptured() > 0.02 * initialDust);
        CHECK(world.dustCaptured() < 0.5 * initialDust);
        CHECK(after.dust > 0.0);
        CHECK(after.dust < initialDust);
        CHECK_NEAR(world.dustRemaining(), after.dust, 1e-9);
        CHECK_NEAR(world.initialDust() - world.dustRemaining(), world.dustCaptured(), 1e-6);
        CHECK(after.brightness() > 0.0 && after.brightness() < 1.0);
        CHECK(countKind(world, EventKind::DustCaptured) > 0);

        // Determinism: same inputs reproduce the partial loss and events.
        World repeat = World::generate(oneDisplay(), 797, config);
        run(repeat);
        CHECK(world.stateDigest() == repeat.stateDigest());
        CHECK(world.dustCaptured() == repeat.dustCaptured());
        CHECK(world.nebulae().front().dust == repeat.nebulae().front().dust);
    }

    // --- A cloud wholly inside the horizon is fully captured ---------------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        World world = World::generate(oneDisplay(), 798, config);
        resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
        const Nebula &cloud = world.nebulae().front();
        const double initialDust = cloud.initialDust;
        plantHole(world, 808, cloud.radius * 2.0, cloudCenter, {});

        world.step();

        const Nebula &after = world.nebulae().front();
        CHECK_NEAR(world.dustCaptured(), initialDust, 1e-6);
        CHECK(after.dust == 0.0);
        CHECK(world.dustRemaining() == 0.0);
        CHECK_NEAR(world.dustConsumed(), initialDust, 1e-6);
        CHECK(after.depletedReported);
        CHECK(countKind(world, EventKind::DustCaptured) == 1);
        CHECK(countKind(world, EventKind::NebulaDepleted) == 1);
    }

    // --- Central hole: a near miss leaves the other core and its Stars ------
    {
        WorldConfig config = controlledConfig();
        config.enableGalaxyDynamics = true;
        World world = World::generate(oneDisplay(), 799, config);
        world.galaxies().clear();
        world.blackHoles().clear();
        addGalaxy(world, 30, CentralMassType::BlackHole, 5.0, {100.0, 100.0}, {1200.0, 0.0});
        addGalaxy(world, 40, CentralMassType::DenseCore, 300.0, {120.0, 106.0}, {-1200.0, 0.0});
        plantStar(world, 1, 912, {500.0, 300.0}, {});

        world.step();

        CHECK(world.denseCoresConsumed() == 0);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 0);
        CHECK(world.galaxies()[1].central.type == CentralMassType::DenseCore);
        CHECK_NEAR(world.galaxies()[1].central.mass, 300.0, 0.0);
        CHECK(hasStar(world, 1, 912));
    }

    // --- Central black hole also captures only the cloud overlap ----------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        World world = World::generate(oneDisplay(), 800, config);
        const Nebula &cloud = world.nebulae().front();
        const double initialDust = cloud.initialDust;
        const double horizon = cloud.radius * 0.5;
        resetToGalaxy(world, true, horizon, cloudCenter);

        world.step();

        const Nebula &after = world.nebulae().front();
        CHECK_NEAR(world.dustCaptured(),
                   initialDust * (horizon * horizon) / (cloud.radius * cloud.radius),
                   1e-6);
        CHECK(after.dust > 0.0);
        CHECK_NEAR(world.dustRemaining(), after.dust, 1e-9);
        CHECK(countKind(world, EventKind::DustCaptured) == 1);
        CHECK(world.galaxies().front().central.type == CentralMassType::BlackHole);
        CHECK(world.galaxies().front().central.mass == horizon);
    }

    // --- Simultaneous crossing is deterministic ----------------------------
    {
        const auto run = []() {
            World world = World::generate(oneDisplay(), 793, controlledConfig());
            resetToGalaxy(world, false, 300.0, {100.0, 100.0});
            plantStar(world, 0, 921, {400.0, 100.0}, {});
            plantHole(world, 803, 5.0, {80.0, 100.0}, {2400.0, 0.0});
            world.step();
            std::vector<Event> events;
            for (const Event &event : world.events()) {
                if (event.kind == EventKind::DenseCoreConsumed) {
                    events.push_back(event);
                }
            }
            return std::make_pair(world.stateDigest(), events);
        };
        const auto first = run();
        const auto second = run();
        CHECK(first.first == second.first);
        CHECK(first.second.size() == 1);
        CHECK(second.second.size() == 1);
        if (!first.second.empty() && !second.second.empty()) {
            CHECK(first.second[0].objectId == second.second[0].objectId);
            CHECK(first.second[0].tick == second.second[0].tick);
            CHECK(first.second[0].x == second.second[0].x);
            CHECK(first.second[0].y == second.second[0].y);
        }
    }

    // --- Earliest swept contact consumes a dense core at the right horizon -
    {
        const double dt = kFixedTimestepSeconds;
        World world = World::generate(oneDisplay(), 815, controlledConfig());
        resetToGalaxy(world, false, 300.0, {500.0, 500.0});
        plantHole(world, 821, 20.0, {200.0, 500.0}, {500.0 / dt, 0.0});
        plantHole(world, 822, 10.0, {400.0, 500.0}, {400.0 / dt, 0.0});
        world.step();
        CHECK(world.denseCoresConsumed() == 1);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        const Event *event = firstKind(world, EventKind::DenseCoreConsumed);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK_NEAR(event->radius, 10.0, 1e-12);
            CHECK_NEAR(event->x, 500.0, 1e-9);
            CHECK_NEAR(event->y, 500.0, 1e-9);
        }
        CHECK(world.blackHoles().size() == 2);
        CHECK(world.blackHoles()[0].id == 821);
        CHECK(world.blackHoles()[0].consumedCores == 0);
        CHECK(world.blackHoles()[1].id == 822);
        CHECK(world.blackHoles()[1].consumedCores == 1);
    }

    // --- Dust grazing with the horizon centre outside the cloud ------------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        const auto run = [&]() {
            World world = World::generate(oneDisplay(), 823, config);
            resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
            const Nebula &cloud = world.nebulae().front();
            const double radius = cloud.radius;
            const double horizon = 0.25 * radius;
            const double offset = radius + 0.5 * horizon;
            const double reach = radius + horizon + 5.0;
            const double dt = kFixedTimestepSeconds;
            plantHole(world, 823, horizon,
                      {cloudCenter.x - reach, cloudCenter.y + offset},
                      {2.0 * reach / dt, 0.0});
            world.step();
            return world;
        };
        World world = run();
        const double initialDust = world.nebulae().front().initialDust;
        const Nebula &after = world.nebulae().front();
        CHECK(world.dustCaptured() > 0.0);
        CHECK(world.dustCaptured() < 0.35 * initialDust);
        CHECK(after.dust > 0.0 && after.dust < initialDust);
        CHECK_NEAR(world.dustRemaining(), after.dust, 1e-9);
        CHECK_NEAR(world.initialDust() - world.dustRemaining(), world.dustCaptured(), 1e-6);
        World repeat = run();
        CHECK(world.stateDigest() == repeat.stateDigest());
        CHECK(world.dustCaptured() == repeat.dustCaptured());
    }

    // --- Retraced dust strip is charged once, including reversal -----------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        World world = World::generate(oneDisplay(), 824, config);
        resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
        const Nebula &cloud = world.nebulae().front();
        const double radius = cloud.radius;
        const double horizon = 0.2 * radius;
        const double dt = kFixedTimestepSeconds;
        const Vec2 start{cloudCenter.x - 0.3 * radius, cloudCenter.y};
        const double distance = 0.6 * radius;
        const double speed = distance / dt;
        plantHole(world, 824, horizon, start, {speed, 0.0});
        world.step();
        const double capturedForward = world.dustCaptured();
        const double dustForward = world.nebulae().front().dust;
        CHECK(capturedForward > 0.0);
        BlackHole &hole = world.blackHoles().front();
        hole.velocity = (start - hole.position) / dt;
        const double holeBeforeReverse = hole.position.x;
        world.step();
        CHECK(hole.position.x < holeBeforeReverse);
        CHECK_NEAR(world.dustCaptured(), capturedForward, 1e-12);
        CHECK_NEAR(world.nebulae().front().dust, dustForward, 1e-9);
        CHECK(countKind(world, EventKind::DustCaptured) == 1);
    }

    // --- Overlapping dust sweeps charge only newly covered subregions ------
    {
        const Vec2 cloudCenter{500.0, 500.0};
        const WorldConfig config = nebulaConfig(cloudCenter);
        World world = World::generate(oneDisplay(), 825, config);
        resetToGalaxy(world, false, 1.0, {1700.0, 900.0});
        const Nebula &cloud = world.nebulae().front();
        const double radius = cloud.radius;
        const double horizon = 0.2 * radius;
        const double dt = kFixedTimestepSeconds;
        const Vec2 start{cloudCenter.x - 0.3 * radius, cloudCenter.y};
        const double distance = 0.6 * radius;
        const double speed = distance / dt;
        plantHole(world, 825, horizon, start, {speed, 0.0});
        world.step();
        const double first = world.dustCaptured();
        CHECK(first > 0.0);

        BlackHole &hole = world.blackHoles().front();
        hole.position = {start.x, start.y + 0.08 * radius};
        hole.velocity = {speed, 0.0};
        world.step();
        const double second = world.dustCaptured() - first;
        CHECK(second > 0.0);
        CHECK(second < first);
        CHECK(world.dustCaptured() < 2.0 * first);
        const Nebula &after = world.nebulae().front();
        CHECK(after.dust > 0.0);
        CHECK_NEAR(world.dustRemaining(), after.dust, 1e-9);
        CHECK_NEAR(world.initialDust() - world.dustRemaining(), world.dustCaptured(), 1e-6);
    }

    return gctest::report("core-horizon-matter");
}
