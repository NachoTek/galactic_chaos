// Ticket #78: the visible event horizon is the stellar capture boundary.
//
// One mass-proportional horizon radius in World units defines both the dark
// edge published in Frames and where a Star is consumed. The same rule covers
// central and roaming black holes; glow may extend beyond the edge.
#include "core/horizon.h"
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

Topology twoDisplays()
{
    return Topology({DisplayRect{"L", 0.0, 0.0, 1920.0, 1080.0, 1.0},
                     DisplayRect{"R", 1920.0, 0.0, 1920.0, 1080.0, 1.0}});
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

bool hasStar(const World &world, std::uint64_t id)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            if (star.id == id) {
                return true;
            }
        }
    }
    return false;
}

WorldConfig controlledConfig(bool galaxyDynamics = false)
{
    WorldConfig config;
    config.density.starsPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.galaxiesPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.minStarsPerGalaxy = 1;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.enableGalaxyDynamics = galaxyDynamics;
    config.galaxyMaxSpeed = 1.0e6;
    config.enableStarMergers = false;
    config.enableBlackHoles = true;
    config.massiveStarMassThreshold = 1.0e9;
    config.blackHoleStarMassThreshold = 1.0e9;
    config.blackHoleHorizonScale = 1.0;
    config.blackHoleInitialDriftSpeed = 0.0;
    config.blackHoleGalaxyPull = 0.0;
    config.blackHoleMaxSpeed = 1.0e6;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    return config;
}

void resetToSingleGalaxy(World &world, bool centralBlackHole, double centralMass,
                         const Vec2 &center, const Vec2 &velocity = {})
{
    CHECK(!world.galaxies().empty());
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

void plantStarWithMass(World &world, std::uint64_t id, double mass,
                       const Vec2 &position, const Vec2 &velocity)
{
    Star star;
    star.id = id;
    star.mass = mass;
    star.age = 0.0;
    star.position = position;
    star.velocity = velocity;
    star.lifeExpectancy = 0.0;
    world.galaxies().front().stars.push_back(star);
}

void plantStar(World &world, std::uint64_t id, const Vec2 &position, const Vec2 &velocity)
{
    plantStarWithMass(world, id, 2.0, position, velocity);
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

const Event *singleConsumedEvent(const World &world)
{
    const Event *found = nullptr;
    for (const Event &event : world.events()) {
        if (event.kind != EventKind::StarConsumed) {
            continue;
        }
        if (found != nullptr) {
            return nullptr;
        }
        found = &event;
    }
    return found;
}

World roamingWorld()
{
    World world = World::generate(oneDisplay(), 910, controlledConfig());
    resetToSingleGalaxy(world, false, 1.0e-9, {100.0, 100.0});
    return world;
}

World centralWorld(const Vec2 &center, const Vec2 &velocity = {}, bool dynamics = false)
{
    World world = World::generate(oneDisplay(), 910, controlledConfig(dynamics));
    resetToSingleGalaxy(world, true, 5.0, center, velocity);
    return world;
}

} // namespace

int main()
{
    // --- Horizon radius: linear in mass for central and roaming holes -----
    {
        const WorldConfig config;
        const double galaxyRadius = 0.08 * 1080.0;
        const double centralMass = 4000.0;
        const double starHoleMass = 24.0;
        const double centralHorizon = blackHoleHorizonRadius(centralMass, config);
        const double starHoleHorizon = blackHoleHorizonRadius(starHoleMass, config);

        CHECK(blackHoleHorizonRadius(10.0, config) > 0.0);
        CHECK_NEAR(blackHoleHorizonRadius(2.0 * centralMass, config),
                   2.0 * centralHorizon, 1e-12);
        CHECK_NEAR(blackHoleHorizonRadius(centralMass / 4.0, config),
                   centralHorizon / 4.0, 1e-12);
        CHECK(blackHoleHorizonRadius(0.0, config) == 0.0);
        CHECK(blackHoleHorizonRadius(-1.0, config) == 0.0);
        // Representative scale: a galaxy-scale central hole is compact inside
        // its swarm, while a stellar-scale hole is smaller than a Star.
        CHECK(centralHorizon > 1.0);
        CHECK(centralHorizon < 0.2 * galaxyRadius);
        CHECK(starHoleHorizon > 0.0);
        CHECK(starHoleHorizon < 1.0);
    }

    // --- Frame geometry publishes that same World radius ------------------
    {
        WorldConfig config;
        config.enableBlackHoles = false;
        config.enableStarMergers = false;
        config.enableGalaxyDynamics = false;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        World world = World::generate(twoDisplays(), 781, config);
        CHECK(!world.galaxies().empty());

        Galaxy &galaxy = world.galaxies().front();
        galaxy.central.type = CentralMassType::BlackHole;
        galaxy.central.mass = 3200.0;
        galaxy.central.position = galaxy.center;
        const double centralHorizon = blackHoleHorizonRadius(galaxy.central.mass, world.config());

        RenderFrame frame = buildViewModel(world);
        bool sawCentral = false;
        for (const RenderObject &object : frame.objects) {
            if (object.id != galaxy.central.id) {
                continue;
            }
            sawCentral = true;
            CHECK(object.kind == RenderKind::BlackHole);
            CHECK_NEAR(object.radius, centralHorizon, 0.0);
        }
        CHECK(sawCentral);

        // A roaming hole with the same mass publishes the same radius; the
        // unclipped Frame is independent of which View shows it.
        BlackHole hole;
        hole.id = 999999;
        hole.mass = galaxy.central.mass;
        hole.position = {300.0, 400.0};
        hole.originGalaxyId = galaxy.id;
        config.enableBlackHoles = true;
        World withHole = World::generate(twoDisplays(), 781, config);
        withHole.galaxies().resize(1);
        withHole.galaxies()[0].stars.clear();
        withHole.galaxies()[0].central.type = CentralMassType::DenseCore;
        withHole.blackHoles().clear();
        hole.originGalaxyId = withHole.galaxies()[0].id;
        withHole.blackHoles().push_back(hole);
        const RenderFrame holeFrame = buildViewModel(withHole);
        bool sawHole = false;
        for (const RenderObject &object : holeFrame.objects) {
            if (object.id != hole.id) {
                continue;
            }
            sawHole = true;
            CHECK(object.kind == RenderKind::BlackHole);
            CHECK_NEAR(object.radius, centralHorizon, 0.0);
        }
        CHECK(sawHole);
    }

    // --- Roaming hole: near miss, exact contact, inside, fast crossing -----
    {
        const double dt = kFixedTimestepSeconds;
        const Vec2 holePos{960.0, 540.0};
        const double horizon = 5.0;

        // Near miss: the relative path passes just outside the horizon.
        {
            World world = roamingWorld();
            plantHole(world, 801, horizon, holePos, {});
            plantStar(world, 901, {holePos.x - 20.0, holePos.y + horizon + 0.5},
                      {2400.0, 0.0});
            world.step();
            CHECK(world.starsConsumed() == 0);
            CHECK(hasStar(world, 901));
            CHECK(countKind(world, EventKind::StarConsumed) == 0);
        }

        // Moving away: the infinite line crosses the hole behind the Star,
        // but the swept segment does not, so it survives.
        {
            World world = roamingWorld();
            plantHole(world, 808, horizon, holePos, {});
            plantStar(world, 908, {holePos.x + horizon + 2.0, holePos.y},
                      {2400.0, 0.0});
            world.step();
            CHECK(world.starsConsumed() == 0);
            CHECK(hasStar(world, 908));
            CHECK(countKind(world, EventKind::StarConsumed) == 0);
        }

        // Exact contact: a Star starting on the horizon is consumed.
        {
            World world = roamingWorld();
            plantHole(world, 802, horizon, holePos, {});
            plantStar(world, 902, {holePos.x + horizon, holePos.y}, {});
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(!hasStar(world, 902));
            const Event *event = singleConsumedEvent(world);
            CHECK(event != nullptr);
            if (event != nullptr) {
                CHECK(event->objectId == 902);
                CHECK_NEAR(event->radius, horizon, 1e-12);
                CHECK_NEAR((Vec2{event->x, event->y} - holePos).length(), horizon, 1e-6);
            }
        }

        // Inside start: the Star is already within the horizon.
        {
            World world = roamingWorld();
            plantHole(world, 803, horizon, holePos, {});
            plantStar(world, 903, {holePos.x + horizon * 0.5, holePos.y}, {});
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(!hasStar(world, 903));
            CHECK(singleConsumedEvent(world) != nullptr);
        }

        // Fast crossing whose endpoints are both outside the horizon.
        {
            World world = roamingWorld();
            plantHole(world, 804, horizon, holePos, {});
            const double speed = 40.0 / dt; // 40 World units in one step
            plantStar(world, 904, {holePos.x - 20.0, holePos.y}, {speed, 0.0});
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(!hasStar(world, 904));
            const Event *event = singleConsumedEvent(world);
            CHECK(event != nullptr);
            if (event != nullptr) {
                CHECK(event->objectId == 904);
                CHECK_NEAR(event->mass, 2.0, 0.0);
                CHECK_NEAR(event->radius, horizon, 1e-12);
                CHECK_NEAR((Vec2{event->x, event->y} - holePos).length(), horizon, 1e-5);
                CHECK(event->x < holePos.x); // entered from the near side
            }
            // Removal is once: stepping again neither re-reports nor counts it.
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(countKind(world, EventKind::StarConsumed) == 1);
            CHECK(!hasStar(world, 904));
        }

        // Relative motion: both the hole and Star move between steps.
        {
            World world = roamingWorld();
            const double speed = 20.0 / dt; // each moves 20 units in one step
            plantHole(world, 805, horizon, holePos, {speed, 0.0});
            plantStar(world, 905, {holePos.x + 30.0, holePos.y}, {-speed, 0.0});
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(!hasStar(world, 905));
            const Event *event = singleConsumedEvent(world);
            CHECK(event != nullptr);
            if (event != nullptr) {
                CHECK_NEAR(event->x, holePos.x + 17.5, 0.05);
                CHECK_NEAR(event->y, holePos.y, 1e-6);
            }
        }

        // Overlapping horizons coalesce first (#80); the single product then
        // consumes the Star once at its combined horizon.
        {
            World world = roamingWorld();
            plantHole(world, 806, horizon, holePos, {});
            plantHole(world, 807, horizon, holePos, {});
            plantStar(world, 906, holePos, {});
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(countKind(world, EventKind::StarConsumed) == 1);
            CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
            CHECK(world.blackHoles().size() == 1);
            CHECK(world.blackHoles()[0].id == 806);
            CHECK_NEAR(world.blackHoles()[0].mass, 2.0 * horizon + 2.0 * 0.08, 1e-9);
            CHECK(world.blackHoles()[0].consumedStars == 1);
        }
    }

    // --- Central black hole uses the same horizon and swept rule ----------
    {
        const double dt = kFixedTimestepSeconds;
        const Vec2 center{960.0, 540.0};
        const double horizon = 5.0;

        // Near miss and an exterior Star both survive.
        {
            World world = centralWorld(center);
            plantStar(world, 921, {center.x - 20.0, center.y + horizon + 0.5},
                      {2400.0, 0.0});
            plantStar(world, 922, {center.x + 500.0, center.y}, {});
            world.step();
            CHECK(world.starsConsumed() == 0);
            CHECK(hasStar(world, 921));
            CHECK(hasStar(world, 922));
            CHECK(world.galaxies().front().central.mass == 5.0);
        }

        // Fast crossing between steps consumes the Star at the edge.
        {
            World world = centralWorld(center);
            const double speed = 40.0 / dt;
            plantStar(world, 923, {center.x - 20.0, center.y}, {speed, 0.0});
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(!hasStar(world, 923));
            const Event *event = singleConsumedEvent(world);
            CHECK(event != nullptr);
            if (event != nullptr) {
                CHECK_NEAR(event->radius, horizon, 1e-12);
                CHECK_NEAR((Vec2{event->x, event->y} - center).length(), horizon, 1e-5);
            }
            CHECK(world.galaxies().front().central.mass > 5.0);
        }

        // Relative motion: the Galaxy and its central hole move too.
        {
            const double relativeSpeed = 40.0 / dt; // 40 relative in one step
            const double galaxySpeed = 10.0 / dt;   // center moves 10 units
            World world = centralWorld(center, {galaxySpeed, 0.0}, true);
            plantStar(world, 924, {center.x + 30.0, center.y}, {-relativeSpeed, 0.0});
            world.step();
            CHECK(world.starsConsumed() == 1);
            CHECK(!hasStar(world, 924));
            CHECK(world.galaxies().front().center.x > center.x);
            const Event *event = singleConsumedEvent(world);
            CHECK(event != nullptr);
            if (event != nullptr) {
                CHECK_NEAR(event->x, center.x + 30.0 + (-relativeSpeed + galaxySpeed) * dt * 0.625,
                           0.05);
                CHECK_NEAR(event->y, center.y, 1e-6);
            }
        }
    }

    // --- Exact tangency is a hit; a real near miss remains a miss --------
    {
        const HorizonCrossing tangent =
            horizonCrossing(Vec2{-0.04, 0.1}, Vec2{0.04, 0.1}, 0.1);
        CHECK(tangent.hit);
        CHECK_NEAR(tangent.t, 0.5, 1e-9);
        CHECK_NEAR(tangent.point.x, 0.0, 1e-9);
        CHECK_NEAR(tangent.point.y, 0.1, 1e-9);

        const HorizonCrossing nearMiss =
            horizonCrossing(Vec2{-0.04, 0.1 + 1e-6}, Vec2{0.04, 0.1 + 1e-6}, 0.1);
        CHECK(!nearMiss.hit);

        const HorizonCrossing crossingAway =
            horizonCrossing(Vec2{-0.04, 0.1}, Vec2{-0.04, 0.1}, 0.1);
        CHECK(!crossingAway.hit);
    }

    // --- Intra-tick growth consumes newly covered matter in the same tick --
    {
        World world = roamingWorld();
        plantHole(world, 833, 5.0, {500.0, 500.0}, {});
        plantStar(world, 931, {504.0, 500.0}, {});
        plantStar(world, 932, {505.1, 500.0}, {});
        world.step();
        CHECK(world.starsConsumed() == 2);
        CHECK(!hasStar(world, 931));
        CHECK(!hasStar(world, 932));
        CHECK(countKind(world, EventKind::StarConsumed) == 2);
        CHECK(world.blackHoles().size() == 1);
        CHECK_NEAR(world.blackHoles().front().mass, 5.32, 1e-9);
        const Event *second = nullptr;
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::StarConsumed && event.objectId == 932) {
                second = &event;
            }
        }
        CHECK(second != nullptr);
        if (second != nullptr) {
            CHECK_NEAR(second->radius, 5.16, 1e-9);
        }
    }

    // --- Earliest swept contact wins regardless of horizon storage order ---
    {
        const double dt = kFixedTimestepSeconds;
        World world = roamingWorld();
        plantHole(world, 831, 20.0, {300.0, 500.0}, {});
        plantHole(world, 832, 10.0, {100.0, 500.0}, {});
        plantStar(world, 950, {50.0, 500.0}, {300.0 / dt, 0.0});
        world.step();
        CHECK(world.starsConsumed() == 1);
        CHECK(!hasStar(world, 950));
        const Event *event = singleConsumedEvent(world);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK(event->objectId == 950);
            CHECK_NEAR(event->radius, 10.0, 1e-12);
            CHECK_NEAR(event->x, 90.0, 0.1);
            CHECK_NEAR(event->y, 500.0, 0.1);
        }
        CHECK(world.blackHoles().size() == 2);
        CHECK(world.blackHoles()[0].id == 831);
        CHECK(world.blackHoles()[0].consumedStars == 0);
        CHECK(world.blackHoles()[1].id == 832);
        CHECK(world.blackHoles()[1].consumedStars == 1);

        World repeat = roamingWorld();
        plantHole(repeat, 831, 20.0, {300.0, 500.0}, {});
        plantHole(repeat, 832, 10.0, {100.0, 500.0}, {});
        plantStar(repeat, 950, {50.0, 500.0}, {300.0 / dt, 0.0});
        repeat.step();
        CHECK(world.stateDigest() == repeat.stateDigest());
    }

    // --- Newborn Stars never survive inside a published horizon -------------
    {
        const Vec2 holePos{960.0, 540.0};
        const auto dustyConfig = [&](const WorldConfig &base, const Vec2 &focus,
                                     double radiusFactor, double dustPerPixel) {
            WorldConfig config = base;
            config.dust.dustPerLogicalPixelSquared = dustPerPixel;
            config.dust.nebulaePerLogicalPixelSquared = 0.0;
            config.dust.minNebulae = 1;
            config.dust.maxNebulae = 1;
            config.dust.nebulaFocus = focus;
            config.dust.nebulaRadiusFactor = radiusFactor;
            config.dust.starFormationMeanIntervalSeconds = 0.0;
            config.dust.starFormationDustCost = 50.0;
            return config;
        };

        // Ordinary formation: a horizon nested inside a larger cloud leaves
        // dust outside the horizon, and every sampled birth offset stays
        // inside it. The Star is formed, then consumed in the same tick.
        {
            WorldConfig config = dustyConfig(controlledConfig(), holePos, 0.01, 1.0 / 1000.0);
            config.dust.starFormationMeanIntervalSeconds = kFixedTimestepSeconds;
            config.dust.starFormationReferenceArea = 1920.0 * 1080.0;
            config.dust.galaxyFormationMinInitialDust = 1.0e15;
            const auto build = [&]() {
                World world = World::generate(oneDisplay(), 912, config);
                resetToSingleGalaxy(world, false, 1.0e-9, {100.0, 100.0});
                plantHole(world, 861, 6.0, holePos, {});
                return world;
            };
            World world = build();
            CHECK(world.nebulae().size() == 1);
            world.step();
            CHECK(world.starsFormed() == 1);
            CHECK(world.starCount() == 0);
            CHECK(countKind(world, EventKind::StarFormed) == 1);
            CHECK(countKind(world, EventKind::StarConsumed) == 1);
            CHECK(world.starsConsumed() == 1);
            CHECK(world.blackHoles().size() == 1);
            const Event *formed = firstKind(world, EventKind::StarFormed);
            const Event *consumed = firstKind(world, EventKind::StarConsumed);
            CHECK(formed != nullptr);
            CHECK(consumed != nullptr);
            if (formed != nullptr && consumed != nullptr) {
                CHECK(formed->objectId == consumed->objectId);
                CHECK_NEAR(consumed->mass, formed->mass, 1e-12);
                CHECK_NEAR(consumed->radius, 6.0, 1e-12);
                const double gain = std::min(formed->mass * config.blackHoleFeedGain,
                                             config.blackHoleMaxGainPerMeal);
                CHECK_NEAR(world.blackHoles().front().mass, 6.0 + gain, 1e-9);
            }
            CHECK(world.blackHoles().front().consumedStars == 1);
            CHECK(world.dustCaptured() > 0.0);
            CHECK_NEAR(world.initialDust() - world.dustRemaining(), world.dustConsumed(), 1e-9);
            CHECK_NEAR(world.dustConsumed(), world.dustCaptured() + 50.0, 1e-6);

            const std::uint64_t firstDigest = world.stateDigest();
            World repeat = build();
            repeat.step();
            CHECK(firstDigest == repeat.stateDigest());

            // A second birth may occur; every consumed id is still unique.
            world.step();
            std::vector<std::uint64_t> consumedIds;
            for (const Event &event : world.events()) {
                if (event.kind == EventKind::StarConsumed) {
                    CHECK(std::find(consumedIds.begin(), consumedIds.end(), event.objectId)
                          == consumedIds.end());
                    consumedIds.push_back(event.objectId);
                }
            }
            CHECK(world.starCount() == 0);
            CHECK(world.starsConsumed() == consumedIds.size());
        }

        // Starburst formation inside a newly triggered burst uses the same
        // reconciliation while ordinary formation is disabled.
        {
            WorldConfig config = dustyConfig(controlledConfig(false), holePos, 0.01, 1.0 / 500.0);
            config.enableGalaxyDynamics = true;
            config.galaxyMergeRadiusFactor = 0.0;
            config.galaxyEncounterRadiusFactor = 1.0;
            config.density.galaxiesPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
            config.density.starsPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
            config.density.minStarsPerGalaxy = 1;
            config.dust.galaxyFormationMinInitialDust = 1.0e15;
            config.dust.starburstIntervalSeconds = kFixedTimestepSeconds;
            World world = World::generate(oneDisplay(), 913, config);
            CHECK(world.galaxies().size() == 2);
            world.galaxies().resize(2);
            for (std::size_t i = 0; i < 2; ++i) {
                Galaxy &galaxy = world.galaxies()[i];
                galaxy.stars.clear();
                galaxy.remnants.clear();
                galaxy.center = {holePos.x + (i == 0 ? -250.0 : 250.0), holePos.y};
                galaxy.central.position = galaxy.center;
                galaxy.central.type = CentralMassType::DenseCore;
                galaxy.central.mass = 1.0e-9;
                galaxy.velocity = {};
                galaxy.radius = 300.0;
            }
            world.blackHoles().clear();
            plantHole(world, 862, 6.0, holePos, {});
            world.step();
            CHECK(countKind(world, EventKind::GalaxyCollision) == 1);
            CHECK(world.starsFormed() == 1);
            CHECK(world.starCount() == 0);
            CHECK(countKind(world, EventKind::StarFormed) == 1);
            CHECK(countKind(world, EventKind::StarConsumed) == 1);
            const Event *formed = firstKind(world, EventKind::StarFormed);
            CHECK(formed != nullptr);
            if (formed != nullptr) {
                const double gain = std::min(formed->mass * config.blackHoleFeedGain,
                                             config.blackHoleMaxGainPerMeal);
                CHECK_NEAR(world.blackHoles().front().mass, 6.0 + gain, 1e-9);
            }
            CHECK(world.blackHoles().front().consumedStars == 1);
            CHECK_NEAR(world.dustConsumed(), world.dustCaptured() + 50.0, 1e-6);
        }

        // Nebula condensation births a new Galaxy's starter Stars after the
        // black-hole pass. Its core and every starter inside the horizon are
        // consumed, with dust and mass accounting intact.
        {
            WorldConfig config = dustyConfig(controlledConfig(), holePos, 0.01, 1.0 / 1000.0);
            config.dust.starFormationMeanIntervalSeconds = kFixedTimestepSeconds;
            config.dust.starFormationReferenceArea = 1920.0 * 1080.0;
            config.dust.galaxyFormationDustFraction = 0.99;
            config.dust.galaxyFormationMinInitialDust = 1.0;
            config.dust.galaxyFormationDustCost = 40.0;
            config.dust.galaxyFormationCentralMass = 100.0;
            config.dust.galaxyFormationStarterStars = 3;
            config.dust.galaxyFormationRadiusFactor = 0.0;
            World world = World::generate(oneDisplay(), 914, config);
            resetToSingleGalaxy(world, false, 1.0e-9, {100.0, 100.0});
            plantHole(world, 863, 6.0, holePos, {});
            world.step();
            CHECK(countKind(world, EventKind::GalaxyFormed) == 1);
            CHECK(world.galaxiesFormedDuringRun() == 1);
            CHECK(world.galaxies().size() == 2);
            CHECK(world.starCount() == 0);
            CHECK(countKind(world, EventKind::StarFormed) == 0);
            CHECK(countKind(world, EventKind::StarConsumed) == 3);
            CHECK(world.starsConsumed() == 3);
            CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
            CHECK(world.denseCoresConsumed() == 1);
            const Galaxy &condensate = world.galaxies().back();
            CHECK(condensate.central.type == CentralMassType::Consumed);
            CHECK(condensate.central.mass == 0.0);
            CHECK(world.blackHoles().front().consumedCores == 1);
            CHECK(world.blackHoles().front().consumedStars == 3);
            double expectedGain = std::min(100.0 * config.blackHoleFeedGain,
                                           config.blackHoleMaxGainPerGalaxy);
            for (const Event &event : world.events()) {
                if (event.kind == EventKind::StarConsumed) {
                    expectedGain += std::min(event.mass * config.blackHoleFeedGain,
                                             config.blackHoleMaxGainPerMeal);
                }
            }
            CHECK_NEAR(world.blackHoles().front().mass, 6.0 + expectedGain, 1e-9);
            CHECK_NEAR(world.dustConsumed(), world.dustCaptured() + 40.0, 1e-6);
        }

        // Final-boundary growth: two horizons that grow to overlap while
        // feeding coalesce in the same tick (#80), then the enlarged product
        // contains the newborn. It is consumed once, with the product radius.
        {
            WorldConfig config = dustyConfig(controlledConfig(), {506.0, 500.0},
                                             0.0005, 1.0 / 1000.0);
            config.enableTidalStripping = false;
            config.dust.starFormationMeanIntervalSeconds = kFixedTimestepSeconds;
            config.dust.starFormationReferenceArea = 1920.0 * 1080.0;
            config.dust.galaxyFormationMinInitialDust = 1.0e15;
            World world = World::generate(oneDisplay(), 915, config);
            resetToSingleGalaxy(world, false, 1.0e-9, {1800.0, 900.0});
            plantHole(world, 871, 5.0, {500.0, 500.0}, {});
            plantHole(world, 872, 5.0, {512.0, 500.0}, {});
            for (int i = 0; i < 8; ++i) {
                plantStarWithMass(world, 8800 + std::uint64_t(i), 10.0,
                                  {496.0 + 0.5 * i, 500.0}, {});
                plantStarWithMass(world, 8900 + std::uint64_t(i), 10.0,
                                  {509.0 + 0.5 * i, 500.0}, {});
            }
            world.step();
            CHECK(world.starCount() == 0);
            CHECK(world.starsFormed() == 1);
            CHECK(countKind(world, EventKind::StarFormed) == 1);
            const Event *formed = firstKind(world, EventKind::StarFormed);
            CHECK(formed != nullptr);
            if (formed != nullptr) {
                int newbornConsumed = 0;
                for (const Event &event : world.events()) {
                    if (event.kind == EventKind::StarConsumed && event.objectId == formed->objectId) {
                        ++newbornConsumed;
                        CHECK_NEAR(event.radius, 18.0, 1e-12);
                    }
                }
                CHECK(newbornConsumed == 1);
            }
            CHECK(countKind(world, EventKind::StarConsumed) == 17);
            CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
            CHECK(world.blackHoleMergers() == 1);
            CHECK(world.blackHoles().size() == 1);
            CHECK(world.blackHoles()[0].id == 871);
            CHECK(world.blackHoles()[0].consumedStars == 17);
            CHECK_NEAR(world.blackHoles()[0].mass, 18.0 + (formed != nullptr
                        ? std::min(formed->mass * config.blackHoleFeedGain,
                                   config.blackHoleMaxGainPerMeal)
                        : 0.0), 1e-9);
            const Event *merged = firstKind(world, EventKind::BlackHoleMerged);
            CHECK(merged != nullptr);
            if (merged != nullptr) {
                CHECK(merged->objectId == 871);
                CHECK_NEAR(merged->mass, 18.0, 1e-12);
                CHECK_NEAR(merged->radius, 18.0, 1e-12);
                CHECK_NEAR(merged->x, 506.0, 1e-12);
                CHECK_NEAR(merged->y, 500.0, 1e-12);
            }
        }
    }

    return gctest::report("core-event-horizon");
}
