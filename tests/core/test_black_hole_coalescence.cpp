// Ticket #80: black holes coalesce when their event horizons touch.
//
// One horizon-contact rule covers roaming-roaming, central-roaming and
// central-central encounters. A gap leaves two black holes; contact merges
// them into one with the combined mass and corresponding horizon, including
// fast crossings whose endpoints are both outside the horizon in one step.
// Coalescence is distinct from a new formation through collapse.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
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

WorldConfig controlledConfig()
{
    WorldConfig config;
    config.density.starsPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.galaxiesPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
    config.density.minStarsPerGalaxy = 1;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.enableGalaxyDynamics = false;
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
    config.blackHoleGalaxySwallowFactor = 0.0;
    return config;
}

void resetToSingleGalaxy(World &world, bool centralBlackHole, double centralMass,
                         const Vec2 &center)
{
    CHECK(!world.galaxies().empty());
    world.galaxies().resize(1);
    Galaxy &galaxy = world.galaxies().front();
    galaxy.stars.clear();
    galaxy.remnants.clear();
    galaxy.center = center;
    galaxy.velocity = Vec2{};
    galaxy.radius = 2000.0;
    galaxy.central.position = center;
    galaxy.central.mass = centralMass;
    galaxy.central.type = centralBlackHole ? CentralMassType::BlackHole : CentralMassType::DenseCore;
    world.blackHoles().clear();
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

void plantStar(World &world, std::uint64_t id, double mass, const Vec2 &position,
               const Vec2 &velocity = {})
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

std::set<std::uint64_t> starIds(const World &world)
{
    std::set<std::uint64_t> ids;
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            CHECK(ids.insert(star.id).second);
        }
    }
    return ids;
}

double starMassTotal(const World &world)
{
    double mass = 0.0;
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            mass += star.mass;
        }
    }
    return mass;
}

double galaxyCentralMassTotal(const World &world)
{
    double mass = 0.0;
    for (const Galaxy &galaxy : world.galaxies()) {
        mass += galaxy.central.mass;
    }
    return mass;
}

double roamingHoleMassTotal(const World &world)
{
    double mass = 0.0;
    for (const BlackHole &hole : world.blackHoles()) {
        mass += hole.mass;
    }
    return mass;
}

bool hasStarInGalaxyId(const World &world, std::uint64_t galaxyId, std::uint64_t starId)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        if (galaxy.id != galaxyId) {
            continue;
        }
        for (const Star &star : galaxy.stars) {
            if (star.id == starId) {
                return true;
            }
        }
    }
    return false;
}

World centralWorld(double centralMass, const Vec2 &center)
{
    World world = World::generate(oneDisplay(), 910, controlledConfig());
    resetToSingleGalaxy(world, true, centralMass, center);
    return world;
}

WorldConfig centralPairConfig()
{
    WorldConfig config = controlledConfig();
    config.enableGalaxyDynamics = true;
    config.galaxyMergeRadiusFactor = 0.0; // isolate horizon-contact coalescence
    config.density.galaxiesPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
    config.density.starsPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
    config.density.minStarsPerGalaxy = 1;
    return config;
}

World centralPairWorld(const Vec2 &centerA, const Vec2 &centerB,
                       double massA, double massB,
                       const Vec2 &velocityA = {}, const Vec2 &velocityB = {},
                       const WorldConfig *configOverride = nullptr)
{
    World world = World::generate(oneDisplay(), 920,
                                  configOverride != nullptr ? *configOverride
                                                            : centralPairConfig());
    CHECK(world.galaxies().size() == 2);
    world.galaxies().resize(2);
    for (std::size_t i = 0; i < 2; ++i) {
        Galaxy &galaxy = world.galaxies()[i];
        galaxy.center = i == 0 ? centerA : centerB;
        galaxy.central.position = galaxy.center;
        galaxy.central.type = CentralMassType::BlackHole;
        galaxy.central.mass = i == 0 ? massA : massB;
        galaxy.velocity = i == 0 ? velocityA : velocityB;
        galaxy.radius = 200.0;
        galaxy.stars.clear();
    }
    plantStar(world, 711, 1.0, centerA + Vec2{300.0, 0.0});
    // Move the planted star into the second galaxy.
    world.galaxies()[1].stars.push_back(world.galaxies()[0].stars.back());
    world.galaxies()[0].stars.clear();
    plantStar(world, 712, 1.0, centerB + Vec2{-300.0, 0.0});
    return world;
}


void plantStarInGalaxy(Galaxy &galaxy, std::uint64_t id, double mass,
                       const Vec2 &position, const Vec2 &velocity = {})
{
    Star star;
    star.id = id;
    star.mass = mass;
    star.age = 0.0;
    star.position = position;
    star.velocity = velocity;
    star.lifeExpectancy = 0.0;
    galaxy.stars.push_back(star);
}

void configureGalaxy(Galaxy &galaxy, const Vec2 &center, CentralMassType type,
                     double mass)
{
    galaxy.stars.clear();
    galaxy.remnants.clear();
    galaxy.center = center;
    galaxy.velocity = Vec2{};
    galaxy.radius = 2000.0;
    galaxy.central.position = center;
    galaxy.central.type = type;
    galaxy.central.mass = mass;
}

void plantDebris(World &world, std::uint64_t id, double mass, const Vec2 &position,
                 const Vec2 &velocity = {})
{
    Debris piece;
    piece.id = id;
    piece.sourceId = 9000 + id;
    piece.mass = mass;
    piece.position = position;
    piece.velocity = velocity;
    piece.radius = 0.5 + std::sqrt(mass) * 0.2;
    piece.age = 0.0;
    piece.lifetime = 60.0;
    world.debris().push_back(piece);
}

WorldConfig finalBoundaryConfig()
{
    WorldConfig config = controlledConfig();
    config.enableTidalStripping = false;
    return config;
}

WorldConfig centralScenarioConfig()
{
    WorldConfig config = controlledConfig();
    config.enableGalaxyDynamics = true;
    config.galaxyMaxSpeed = 1.0e6;
    config.galaxyMergeRadiusFactor = 0.0;
    config.enableTidalStripping = false;
    config.density.galaxiesPerLogicalPixelSquared = 3.0 / (1920.0 * 1080.0);
    config.density.starsPerLogicalPixelSquared = 3.0 / (1920.0 * 1080.0);
    config.density.minStarsPerGalaxy = 1;
    return config;
}

// Three central black holes at x = 0, 30 and -9 about `base`. The middle
// radius-5 hole moves 21 units left in one step (30 -> 9), so the two radius-5
// holes touch late in the step while the stationary radius-1 hole at -9 stays
// outside their combined horizon.
World centralScenarioWorld(std::uint64_t seed, bool withRoaming,
                           std::uint64_t &survivorId, std::uint64_t &movingId,
                           std::uint64_t &outerId, std::uint64_t *roamingId,
                           const Vec2 &base = {500.0, 500.0})
{
    WorldConfig config = centralScenarioConfig();
    World world = World::generate(oneDisplay(), seed, config);
    CHECK(world.galaxies().size() == 3);
    world.galaxies().resize(3);
    const double dt = kFixedTimestepSeconds;
    for (std::size_t i = 0; i < 3; ++i) {
        Galaxy &galaxy = world.galaxies()[i];
        galaxy.stars.clear();
        galaxy.remnants.clear();
        galaxy.radius = 200.0;
        galaxy.central.type = CentralMassType::BlackHole;
        galaxy.central.position = i == 0 ? base
            : i == 1 ? base + Vec2{30.0, 0.0}
                      : base + Vec2{-9.0, 0.0};
        galaxy.center = galaxy.central.position;
        galaxy.central.mass = i == 2 ? 1.0 : 5.0;
        galaxy.velocity = i == 1 ? Vec2{-21.0 / dt, 0.0} : Vec2{};
        plantStarInGalaxy(galaxy, 7601 + i, 1.0,
                          galaxy.center + Vec2{0.0, 100.0});
    }
    world.blackHoles().clear();
    survivorId = world.galaxies()[0].central.id;
    movingId = world.galaxies()[1].central.id;
    outerId = world.galaxies()[2].central.id;
    if (withRoaming) {
        CHECK(roamingId != nullptr);
        const std::uint64_t id = 7610;
        BlackHole hole;
        hole.id = id;
        hole.mass = 1.0;
        hole.position = base + Vec2{22.0, 0.0};
        hole.velocity = Vec2{};
        hole.hostGalaxyId = world.galaxies()[0].id;
        hole.originGalaxyId = world.galaxies()[0].id;
        world.blackHoles().push_back(hole);
        *roamingId = id;
    }
    return world;
}

World roamingWorld()
{
    World world = World::generate(oneDisplay(), 910, controlledConfig());
    // Keep the host dense core away from the planted roaming holes so #79
    // horizon capture does not feed it to a coincident hole.
    resetToSingleGalaxy(world, false, 1.0e-9, {1800.0, 900.0});
    return world;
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

std::size_t eventIndex(const World &world, EventKind kind, std::size_t occurrence = 0)
{
    std::size_t seen = 0;
    for (std::size_t i = 0; i < world.events().size(); ++i) {
        if (world.events()[i].kind != kind) {
            continue;
        }
        if (seen == occurrence) {
            return i;
        }
        ++seen;
    }
    return world.events().size();
}

} // namespace

int main()
{
    const double dt = kFixedTimestepSeconds;

    // --- Roaming-roaming: a gap leaves two black holes ---------------------
    {
        World world = roamingWorld();
        const double horizon = 5.0;
        plantHole(world, 801, horizon, {100.0, 100.0}, {});
        plantHole(world, 802, horizon, {100.0 + 2.0 * horizon + 0.5, 100.0}, {});
        world.step();
        CHECK(world.blackHoles().size() == 2);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 0);
        CHECK(world.blackHoles()[0].mass == horizon);
        CHECK(world.blackHoles()[1].mass == horizon);
    }

    // --- Roaming-roaming: contact leaves one with the combined mass --------
    {
        World world = roamingWorld();
        const double horizon = 5.0;
        plantHole(world, 811, horizon, {100.0, 100.0}, {});
        plantHole(world, 812, horizon, {100.0 + 2.0 * horizon, 100.0}, {});
        world.step();
        CHECK(world.blackHoles().size() == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        const BlackHole &merged = world.blackHoles().front();
        CHECK(merged.id == 811);
        CHECK_NEAR(merged.mass, 2.0 * horizon, 1e-9);
        CHECK_NEAR(blackHoleHorizonRadius(merged, world.config()), 2.0 * horizon, 1e-9);
        const Event *event = firstKind(world, EventKind::BlackHoleMerged);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK(event->tick == world.tick());
            CHECK(event->objectId == merged.id);
            CHECK_NEAR(event->mass, 2.0 * horizon, 1e-9);
            CHECK_NEAR(event->radius, 2.0 * horizon, 1e-9);
            CHECK_NEAR(event->x, merged.position.x, 1e-9);
            CHECK_NEAR(event->y, merged.position.y, 1e-9);
        }
    }

    // --- A roaming merger preserves donor age, idle clock and consumed stats
    // and applies the survivor's idle-shrink rule once at the end of the tick.
    {
        WorldConfig config = controlledConfig();
        config.blackHoleIdleSeconds = 50.0;
        config.blackHoleShrinkPerSecond = 1.0;
        config.blackHoleMinMass = 1.0;
        config.blackHoleDissipateIdleSeconds = 1.0e9;
        World world = World::generate(oneDisplay(), 910, config);
        resetToSingleGalaxy(world, false, 1.0e-9, {1800.0, 900.0});
        plantHole(world, 811, 5.0, {100.0, 100.0}, {});
        plantHole(world, 812, 5.0, {110.0, 100.0}, {});
        BlackHole &keeper = world.blackHoles()[0];
        keeper.age = 101.0;
        keeper.secondsSinceMeal = 100.0;
        keeper.consumedStars = 0;
        keeper.consumedGalaxies = 1;
        keeper.consumedCores = 2;
        keeper.consumedDust = 1.5;
        BlackHole &donor = world.blackHoles()[1];
        donor.age = 120.0;
        donor.secondsSinceMeal = 0.0;
        donor.consumedStars = 3;
        donor.consumedGalaxies = 4;
        donor.consumedCores = 5;
        donor.consumedDust = 2.5;
        world.step();
        CHECK(world.blackHoles().size() == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(world.blackHoleMergers() == 1);
        const BlackHole &merged = world.blackHoles().front();
        CHECK(merged.id == 811);
        CHECK_NEAR(merged.mass, 10.0, 1e-9);
        CHECK_NEAR(merged.age, 120.0 + dt, 1e-9);
        CHECK_NEAR(merged.secondsSinceMeal, dt, 1e-9);
        CHECK(merged.consumedStars == 3);
        CHECK(merged.consumedGalaxies == 5);
        CHECK(merged.consumedCores == 7);
        CHECK_NEAR(merged.consumedDust, 4.0, 1e-9);

        // When the merged product is still idle past the threshold, shrink
        // applies immediately once to the combined mass, floored at min mass.
        World shrink = World::generate(oneDisplay(), 910, config);
        resetToSingleGalaxy(shrink, false, 1.0e-9, {1800.0, 900.0});
        plantHole(shrink, 813, 5.0, {100.0, 100.0}, {});
        plantHole(shrink, 814, 5.0, {110.0, 100.0}, {});
        shrink.blackHoles()[0].age = 101.0;
        shrink.blackHoles()[0].secondsSinceMeal = 100.0;
        shrink.blackHoles()[1].age = 120.0;
        shrink.blackHoles()[1].secondsSinceMeal = 100.0;
        shrink.step();
        CHECK(shrink.blackHoles().size() == 1);
        const BlackHole &shrunk = shrink.blackHoles().front();
        CHECK_NEAR(shrunk.mass, 10.0 - dt, 1e-9);
        CHECK_NEAR(shrunk.age, 120.0 + dt, 1e-9);
        CHECK_NEAR(shrunk.secondsSinceMeal, 100.0 + dt, 1e-9);
    }

    // --- Roaming-roaming: a fast crossing between steps is resolved --------
    {
        World world = roamingWorld();
        const double horizon = 5.0;
        const double speed = 40.0 / dt; // 40 World units in one step
        plantHole(world, 821, horizon, {100.0, 100.0}, {speed, 0.0});
        plantHole(world, 822, horizon, {130.0, 100.0}, {-speed, 0.0});
        world.step();
        CHECK(world.blackHoles().size() == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        const BlackHole &merged = world.blackHoles().front();
        CHECK(merged.id == 821);
        CHECK_NEAR(merged.mass, 2.0 * horizon, 1e-9);
        CHECK_NEAR(merged.position.x, 115.0, 0.5);
        CHECK_NEAR(merged.position.y, 100.0, 1e-9);
    }

    // --- Central-roaming: a gap leaves both, contact keeps central role ----
    {
        const Vec2 center{500.0, 500.0};
        const double centralMass = 20.0;
        const double roamingMass = 5.0;
        const double contact = centralMass + roamingMass; // horizon scale 1
        World gap = centralWorld(centralMass, center);
        plantStar(gap, 701, 1.0, {center.x + 300.0, center.y});
        const std::uint64_t centralId = gap.galaxies().front().central.id;
        plantHole(gap, 601, roamingMass, {center.x + contact + 0.5, center.y}, {});
        gap.step();
        CHECK(gap.blackHoles().size() == 1);
        CHECK(countKind(gap, EventKind::BlackHoleMerged) == 0);
        CHECK(gap.galaxies().front().central.type == CentralMassType::BlackHole);
        CHECK(gap.galaxies().front().central.id == centralId);
        CHECK(gap.galaxies().front().central.mass == centralMass);
        CHECK(hasStar(gap, 701));

        World contactWorld = centralWorld(centralMass, center);
        plantStar(contactWorld, 702, 1.0, {center.x + 300.0, center.y});
        const std::uint64_t contactCentralId = contactWorld.galaxies().front().central.id;
        plantHole(contactWorld, 602, roamingMass, {center.x + contact, center.y}, {});
        contactWorld.step();
        CHECK(contactWorld.blackHoles().empty());
        CHECK(countKind(contactWorld, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(contactWorld, EventKind::BlackHoleFormed) == 0);
        const Galaxy &galaxy = contactWorld.galaxies().front();
        CHECK(galaxy.central.type == CentralMassType::BlackHole);
        CHECK(galaxy.central.id == contactCentralId);
        CHECK_NEAR(galaxy.central.mass, contact, 1e-9);
        CHECK_NEAR(galaxy.central.position.x, center.x, 1e-9);
        CHECK_NEAR(galaxy.central.position.y, center.y, 1e-9);
        CHECK(hasStar(contactWorld, 702));
        const Event *event = firstKind(contactWorld, EventKind::BlackHoleMerged);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK(event->tick == contactWorld.tick());
            CHECK(event->objectId == contactCentralId);
            CHECK_NEAR(event->mass, contact, 1e-9);
            CHECK_NEAR(event->radius, contact, 1e-9);
            CHECK_NEAR(event->x, center.x, 1e-9);
            CHECK_NEAR(event->y, center.y, 1e-9);
        }
    }

    // --- Central-roaming: a fast crossing between steps is resolved --------
    {
        const Vec2 center{500.0, 500.0};
        World world = centralWorld(20.0, center);
        plantStar(world, 703, 1.0, {center.x + 300.0, center.y});
        plantHole(world, 603, 5.0, {center.x - 40.0, center.y}, {80.0 / dt, 0.0});
        world.step();
        CHECK(world.blackHoles().empty());
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        const Galaxy &galaxy = world.galaxies().front();
        CHECK(galaxy.central.type == CentralMassType::BlackHole);
        CHECK_NEAR(galaxy.central.mass, 25.0, 1e-9);
        CHECK(hasStar(world, 703));
    }

    // --- Central-central: gap, contact and fast crossing -------------------
    {
        const double mass = 20.0;
        const double contact = 2.0 * mass; // horizon scale 1
        const Vec2 centerA{800.0, 500.0};

        World gap = centralPairWorld(centerA, {centerA.x + contact + 1.0, centerA.y},
                                     mass, mass);
        gap.step();
        CHECK(gap.galaxies().size() == 2);
        CHECK(countKind(gap, EventKind::BlackHoleMerged) == 0);
        CHECK(countKind(gap, EventKind::BlackHoleFormed) == 0);
        CHECK(gap.galaxies()[0].central.type == CentralMassType::BlackHole);
        CHECK(gap.galaxies()[1].central.type == CentralMassType::BlackHole);
        CHECK(gap.galaxies()[0].central.mass == mass);
        CHECK(gap.galaxies()[1].central.mass == mass);
        CHECK(gap.blackHoles().empty());
        CHECK(hasStar(gap, 711));
        CHECK(hasStar(gap, 712));

        World contactWorld = centralPairWorld(centerA, {centerA.x + contact, centerA.y},
                                              mass, mass);
        const std::uint64_t survivorId = contactWorld.galaxies()[0].central.id;
        contactWorld.step();
        CHECK(contactWorld.galaxies().size() == 1);
        CHECK(countKind(contactWorld, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(contactWorld, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(contactWorld, EventKind::BlackHoleFormed) == 0);
        CHECK(contactWorld.blackHolesFormed() == 0);
        CHECK(contactWorld.blackHoleMergers() == 1);
        CHECK(contactWorld.blackHoles().empty());
        const Galaxy &merged = contactWorld.galaxies().front();
        CHECK(merged.central.type == CentralMassType::BlackHole);
        CHECK(merged.central.id == survivorId);
        CHECK_NEAR(merged.central.mass, contact, 1e-9);
        CHECK_NEAR(blackHoleHorizonRadius(merged.central.mass, contactWorld.config()),
                   contact, 1e-9);
        CHECK_NEAR(merged.central.position.x, centerA.x + contact * 0.5, 1e-9);
        CHECK_NEAR(merged.central.position.y, centerA.y, 1e-9);
        CHECK(hasStar(contactWorld, 711));
        CHECK(hasStar(contactWorld, 712));
        const Event *event = firstKind(contactWorld, EventKind::BlackHoleMerged);
        CHECK(event != nullptr);
        if (event != nullptr) {
            CHECK(event->tick == contactWorld.tick());
            CHECK(event->objectId == survivorId);
            CHECK_NEAR(event->mass, contact, 1e-9);
            CHECK_NEAR(event->radius, contact, 1e-9);
        }

        const double speed = 80.0 / dt; // each Galaxy moves 80 units in one step
        WorldConfig fastConfig = centralPairConfig();
        fastConfig.galaxyMaxSpeed = 2.0 * speed;
        World fast = centralPairWorld({800.0, 500.0}, {900.0, 500.0}, mass, mass,
                                      {speed, 0.0}, {-speed, 0.0}, &fastConfig);
        fast.step();
        CHECK(fast.galaxies().size() == 1);
        CHECK(countKind(fast, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(fast, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(fast, EventKind::BlackHoleFormed) == 0);
        const Galaxy &fastMerged = fast.galaxies().front();
        CHECK(fastMerged.central.type == CentralMassType::BlackHole);
        CHECK_NEAR(fastMerged.central.mass, contact, 1e-9);
        CHECK(hasStar(fast, 711));
        CHECK(hasStar(fast, 712));

        // The exact sweep uses the integrated capped trajectories. At the
        // default cap the pair moves only 2 * 8 / 120 = 0.133 units total, so
        // a 60-unit gap must stay a gap even with an over-cap input velocity.
        WorldConfig cappedConfig = centralPairConfig();
        CHECK(cappedConfig.galaxyMaxSpeed == 8.0);
        World capped = centralPairWorld({800.0, 500.0}, {860.0, 500.0}, mass, mass,
                                        {speed, 0.0}, {-speed, 0.0}, &cappedConfig);
        capped.step();
        CHECK(capped.galaxies().size() == 2);
        CHECK(countKind(capped, EventKind::GalaxyMerged) == 0);
        CHECK(countKind(capped, EventKind::BlackHoleMerged) == 0);
        CHECK(capped.galaxies()[0].central.type == CentralMassType::BlackHole);
        CHECK(capped.galaxies()[1].central.type == CentralMassType::BlackHole);
        CHECK(capped.galaxies()[0].central.mass == mass);
        CHECK(capped.galaxies()[1].central.mass == mass);
        const double separation = (capped.galaxies()[1].central.position
                                   - capped.galaxies()[0].central.position).length();
        CHECK_NEAR(separation, 60.0 - 2.0 * cappedConfig.galaxyMaxSpeed * dt, 1e-6);
        CHECK(hasStar(capped, 711));
        CHECK(hasStar(capped, 712));
    }

    // --- Simultaneous contacts resolve deterministically -------------------
    {
        auto build = []() {
            World world = roamingWorld();
            plantHole(world, 841, 5.0, {100.0, 100.0}, {});
            plantHole(world, 842, 5.0, {110.0, 100.0}, {});
            plantHole(world, 843, 7.0, {300.0, 300.0}, {});
            plantHole(world, 844, 3.0, {310.0, 300.0}, {});
            return world;
        };
        World first = build();
        World second = build();
        first.step();
        second.step();
        CHECK(first.stateDigest() == second.stateDigest());
        CHECK(first.events().size() == second.events().size());
        CHECK(first.events().size() >= 2);
        if (first.events().size() >= 2 && first.events().size() == second.events().size()) {
            for (std::size_t i = 0; i < first.events().size(); ++i) {
                CHECK(first.events()[i].kind == second.events()[i].kind);
                CHECK(first.events()[i].tick == second.events()[i].tick);
                CHECK(first.events()[i].objectId == second.events()[i].objectId);
                CHECK(first.events()[i].mass == second.events()[i].mass);
            }
        }
        CHECK(first.blackHoles().size() == 2);
        CHECK(countKind(first, EventKind::BlackHoleMerged) == 2);
        std::set<std::uint64_t> survivorIds;
        double totalMass = 0.0;
        for (const BlackHole &hole : first.blackHoles()) {
            survivorIds.insert(hole.id);
            totalMass += hole.mass;
        }
        CHECK(survivorIds == std::set<std::uint64_t>({841, 843}));
        CHECK_NEAR(totalMass, 20.0, 1e-9);
        CHECK(first.events()[0].kind == EventKind::BlackHoleMerged);
        CHECK(first.events()[0].objectId == 841);
        CHECK(first.events()[1].kind == EventKind::BlackHoleMerged);
        CHECK(first.events()[1].objectId == 843);

        // Three holes at one point chain into one deterministic product.
        auto buildPile = []() {
            World world = roamingWorld();
            plantHole(world, 851, 4.0, {500.0, 500.0}, {});
            plantHole(world, 852, 4.0, {500.0, 500.0}, {});
            plantHole(world, 853, 4.0, {500.0, 500.0}, {});
            return world;
        };
        World pileA = buildPile();
        World pileB = buildPile();
        pileA.step();
        pileB.step();
        CHECK(pileA.stateDigest() == pileB.stateDigest());
        CHECK(pileA.blackHoles().size() == 1);
        CHECK(pileA.blackHoles().front().id == 851);
        CHECK_NEAR(pileA.blackHoles().front().mass, 12.0, 1e-9);
        CHECK_NEAR(blackHoleHorizonRadius(pileA.blackHoles().front(), pileA.config()),
                   12.0, 1e-9);
        CHECK(countKind(pileA, EventKind::BlackHoleMerged) == 2);
    }

    // --- Dense-core collapse and a black-hole merger emit distinct events --
    {
        WorldConfig config = centralPairConfig();
        config.galaxyMergeRadiusFactor = 1.0;
        config.denseCoreCollapseMassThreshold = 5000.0;
        World collapse = World::generate(oneDisplay(), 930, config);
        CHECK(collapse.galaxies().size() == 2);
        collapse.galaxies().resize(2);
        for (std::size_t i = 0; i < 2; ++i) {
            Galaxy &galaxy = collapse.galaxies()[i];
            galaxy.center = {850.0 + 50.0 * double(i), 500.0};
            galaxy.central.position = galaxy.center;
            galaxy.central.type = CentralMassType::DenseCore;
            galaxy.central.mass = 2500.0;
            galaxy.velocity = Vec2{};
            galaxy.radius = 200.0;
            galaxy.stars.clear();
        }
        collapse.step();
        CHECK(collapse.galaxies().size() == 1);
        CHECK(collapse.galaxies().front().central.type == CentralMassType::BlackHole);
        CHECK(countKind(collapse, EventKind::BlackHoleFormed) == 1);
        CHECK(countKind(collapse, EventKind::BlackHoleMerged) == 0);
        CHECK(collapse.blackHolesFormed() == 1);
        CHECK(collapse.blackHoleMergers() == 0);

        World merge = centralPairWorld({800.0, 500.0}, {840.0, 500.0}, 20.0, 20.0);
        merge.step();
        CHECK(countKind(merge, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(merge, EventKind::BlackHoleFormed) == 0);
        CHECK(merge.blackHoleMergers() == 1);
        CHECK(merge.blackHolesFormed() == 0);
        CHECK(std::string(eventKindName(EventKind::BlackHoleMerged))
              != std::string(eventKindName(EventKind::BlackHoleFormed)));
        CHECK(std::string(eventKindName(EventKind::BlackHoleMerged))
              == std::string("black-hole-merged"));
    }

    // --- Seeded central black holes never emit a formation event -----------
    {
        World seeded = World::generate(oneDisplay(), 7, WorldConfig{});
        bool sawSeededBlackHole = false;
        for (const Galaxy &galaxy : seeded.galaxies()) {
            sawSeededBlackHole = sawSeededBlackHole
                || galaxy.central.type == CentralMassType::BlackHole;
        }
        CHECK(sawSeededBlackHole);
        CHECK(countKind(seeded, EventKind::BlackHoleFormed) == 0);
        CHECK(countKind(seeded, EventKind::BlackHoleMerged) == 0);
        CHECK(seeded.blackHolesFormed() == 0);
    }

    // --- Same-tick capture before a later roaming merger -------------------
    {
        const double dt = kFixedTimestepSeconds;
        World world = roamingWorld();
        plantHole(world, 901, 5.0, {500.0, 500.0}, {});
        plantHole(world, 902, 5.0, {520.0, 500.0}, {-1600.0, 0.0});
        plantStar(world, 950, 2.0, {510.0, 500.0}, {-100.0 / dt, 0.0});
        world.step();
        CHECK(world.blackHoles().size() == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(world, EventKind::StarConsumed) == 1);
        CHECK(!hasStar(world, 950));
        const Event *consumed = firstKind(world, EventKind::StarConsumed);
        CHECK(consumed != nullptr);
        if (consumed != nullptr) {
            CHECK_NEAR(consumed->radius, 5.0, 1e-9);
            CHECK_NEAR(consumed->x, 505.0, 0.2);
            CHECK_NEAR(consumed->y, 500.0, 0.2);
        }
        const BlackHole &merged = world.blackHoles().front();
        CHECK(merged.id == 901);
        CHECK_NEAR(merged.mass, 10.16, 1e-9);
        CHECK(merged.consumedStars == 1);
    }

    // --- Feeding after an over-cap merger preserves the existing mass ------
    {
        WorldConfig config = controlledConfig();
        config.blackHoleMaxMass = 10.0;
        World world = World::generate(oneDisplay(), 910, config);
        resetToSingleGalaxy(world, false, 1.0e-9, {1800.0, 900.0});
        plantHole(world, 861, 8.0, {240.0, 240.0}, {});
        plantHole(world, 862, 8.0, {240.0, 240.0}, {});
        plantStar(world, 963, 2.0, {240.0, 240.0}, {});
        world.step();
        CHECK(world.blackHoles().size() == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(world, EventKind::StarConsumed) == 1);
        const BlackHole &merged = world.blackHoles().front();
        CHECK_NEAR(merged.mass, 16.0, 1e-9);
        const Event *consumed = firstKind(world, EventKind::StarConsumed);
        CHECK(consumed != nullptr);
        if (consumed != nullptr) {
            CHECK_NEAR(consumed->radius, 16.0, 1e-9);
        }
    }

    // --- Galaxy dynamics requires real horizon contact for central holes ---
    {
        WorldConfig config = centralPairConfig();
        config.galaxyMergeRadiusFactor = 1.0;
        const double mass = 20.0;
        const auto build = [&](const Vec2 &centerA, const Vec2 &centerB) {
            World world = World::generate(oneDisplay(), 932, config);
            CHECK(world.galaxies().size() == 2);
            world.galaxies().resize(2);
            for (std::size_t i = 0; i < 2; ++i) {
                Galaxy &galaxy = world.galaxies()[i];
                galaxy.center = i == 0 ? centerA : centerB;
                galaxy.central.position = galaxy.center;
                galaxy.central.type = CentralMassType::BlackHole;
                galaxy.central.mass = mass;
                galaxy.velocity = Vec2{};
                galaxy.radius = 200.0;
                galaxy.stars.clear();
            }
            return world;
        };
        World gap = build({800.0, 500.0}, {900.0, 500.0});
        gap.step();
        CHECK(gap.galaxies().size() == 2);
        CHECK(gap.galaxyMerges() == 0);
        CHECK(countKind(gap, EventKind::GalaxyMerged) == 0);
        CHECK(countKind(gap, EventKind::BlackHoleMerged) == 0);
        CHECK(gap.galaxies()[0].central.type == CentralMassType::BlackHole);
        CHECK(gap.galaxies()[1].central.type == CentralMassType::BlackHole);
        CHECK(gap.galaxies()[0].central.mass == mass);
        CHECK(gap.galaxies()[1].central.mass == mass);

        World contact = build({800.0, 500.0}, {830.0, 500.0});
        contact.step();
        CHECK(contact.galaxies().size() == 1);
        CHECK(contact.galaxyMerges() == 1);
        CHECK(countKind(contact, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(contact, EventKind::BlackHoleMerged) == 1);
        CHECK(contact.blackHoleMergers() == 1);
        CHECK_NEAR(contact.galaxies().front().central.mass, 2.0 * mass, 1e-9);
        CHECK_NEAR(galaxyCentralMassTotal(contact), 2.0 * mass, 1e-9);
    }

    // --- Central-central contact also resolves without galaxy dynamics -----
    {
        WorldConfig config = controlledConfig();
        config.enableGalaxyDynamics = false;
        config.density.galaxiesPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
        config.density.starsPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
        config.density.minStarsPerGalaxy = 1;
        World world = World::generate(oneDisplay(), 931, config);
        CHECK(world.galaxies().size() == 2);
        world.galaxies().resize(2);
        for (std::size_t i = 0; i < 2; ++i) {
            Galaxy &galaxy = world.galaxies()[i];
            galaxy.center = {800.0 + 40.0 * double(i), 500.0};
            galaxy.central.position = galaxy.center;
            galaxy.central.type = CentralMassType::BlackHole;
            galaxy.central.mass = 20.0;
            galaxy.velocity = Vec2{};
            galaxy.radius = 200.0;
            galaxy.stars.clear();
        }
        plantStar(world, 721, 1.0, {500.0, 500.0});
        const double startingCentralMass = galaxyCentralMassTotal(world);
        const std::set<std::uint64_t> expectedStars = starIds(world);
        CHECK(expectedStars.size() == 1);
        world.step();
        CHECK(world.galaxies().size() == 1);
        CHECK(world.galaxyMerges() == 1);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
        CHECK(world.galaxies().front().central.type == CentralMassType::BlackHole);
        CHECK_NEAR(world.galaxies().front().central.mass, 40.0, 1e-9);
        CHECK_NEAR(galaxyCentralMassTotal(world), startingCentralMass, 1e-9);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(world.blackHoleMergers() == 1);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
        CHECK(hasStar(world, 721));
        CHECK(starIds(world) == expectedStars);
    }

    // --- Disabled Galaxy dynamics still resolves a three-central chain once
    // per contact without duplicate Galaxy commits or swarm loss. -----------
    {
        WorldConfig config = controlledConfig();
        config.enableGalaxyDynamics = false;
        config.density.galaxiesPerLogicalPixelSquared = 3.0 / (1920.0 * 1080.0);
        config.density.starsPerLogicalPixelSquared = 3.0 / (1920.0 * 1080.0);
        config.density.minStarsPerGalaxy = 1;
        const auto build = [&]() {
            World world = World::generate(oneDisplay(), 937, config);
            CHECK(world.galaxies().size() == 3);
            world.galaxies().resize(3);
            for (std::size_t i = 0; i < 3; ++i) {
                Galaxy &galaxy = world.galaxies()[i];
                galaxy.center = {600.0, 500.0};
                galaxy.central.position = galaxy.center;
                galaxy.central.type = CentralMassType::BlackHole;
                galaxy.central.mass = i == 2 ? 1.0 : 5.0;
                galaxy.velocity = Vec2{};
                galaxy.radius = 200.0;
                galaxy.stars.clear();
                plantStarInGalaxy(galaxy, 7701 + i, 1.0, {600.0, 600.0});
            }
            world.blackHoles().clear();
            return world;
        };
        World first = build();
        World second = build();
        const double startingCentralMass = galaxyCentralMassTotal(first);
        const double startingStarMass = starMassTotal(first);
        const std::set<std::uint64_t> expectedStars = starIds(first);
        CHECK(expectedStars.size() == 3);
        first.step();
        second.step();
        CHECK(first.stateDigest() == second.stateDigest());
        CHECK(first.events().size() == second.events().size());
        CHECK(first.galaxies().size() == 1);
        CHECK(first.galaxyMerges() == 2);
        CHECK(countKind(first, EventKind::GalaxyMerged) == 2);
        CHECK(countKind(first, EventKind::BlackHoleMerged) == 2);
        CHECK(first.blackHoleMergers() == 2);
        CHECK(countKind(first, EventKind::BlackHoleFormed) == 0);
        CHECK(first.blackHoleCount() == 0);
        const Galaxy &merged = first.galaxies().front();
        CHECK(merged.central.type == CentralMassType::BlackHole);
        CHECK_NEAR(merged.central.mass, 11.0, 1e-9);
        CHECK_NEAR(galaxyCentralMassTotal(first), startingCentralMass, 1e-9);
        CHECK(starIds(first) == expectedStars);
        CHECK_NEAR(starMassTotal(first), startingStarMass, 1e-9);
        CHECK(hasStarInGalaxyId(first, merged.id, 7701));
        CHECK(hasStarInGalaxyId(first, merged.id, 7702));
        CHECK(hasStarInGalaxyId(first, merged.id, 7703));
    }

    // --- Enabled Galaxy dynamics defers the same three-central chain to the
    // resolver and still commits each merge once with all three swarms kept. --
    {
        WorldConfig config = centralScenarioConfig();
        config.enableGalaxyDynamics = true;
        config.galaxyMaxSpeed = 1.0e6;
        World world = World::generate(oneDisplay(), 938, config);
        CHECK(world.galaxies().size() == 3);
        world.galaxies().resize(3);
        for (std::size_t i = 0; i < 3; ++i) {
            Galaxy &galaxy = world.galaxies()[i];
            galaxy.center = {700.0, 500.0};
            galaxy.central.position = galaxy.center;
            galaxy.central.type = CentralMassType::BlackHole;
            galaxy.central.mass = i == 2 ? 1.0 : 5.0;
            galaxy.velocity = Vec2{};
            galaxy.radius = 200.0;
            galaxy.stars.clear();
            plantStarInGalaxy(galaxy, 7801 + i, 1.0, {700.0, 600.0});
        }
        world.blackHoles().clear();
        const double startingCentralMass = galaxyCentralMassTotal(world);
        const double startingStarMass = starMassTotal(world);
        const std::set<std::uint64_t> expectedStars = starIds(world);
        world.step();
        CHECK(world.galaxies().size() == 1);
        CHECK(world.galaxyMerges() == 2);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 2);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 2);
        CHECK(world.blackHoleMergers() == 2);
        CHECK(world.blackHoleCount() == 0);
        CHECK(world.blackHoleMergers() == countKind(world, EventKind::BlackHoleMerged));
        const Galaxy &merged = world.galaxies().front();
        CHECK(merged.central.type == CentralMassType::BlackHole);
        CHECK_NEAR(merged.central.mass, 11.0, 1e-9);
        CHECK_NEAR(galaxyCentralMassTotal(world), startingCentralMass, 1e-9);
        CHECK(starIds(world) == expectedStars);
        CHECK_NEAR(starMassTotal(world), startingStarMass, 1e-9);
    }

    // --- Central merger preserves the removed progenitor's pre-contact path
    // A mover B collides with stationary A. A Star on B's pre-contact swept
    // path is consumed at B's old horizon radius and credited to the final
    // survivor; a Star on B's would-be post-contact continuation survives.
    {
        WorldConfig config = centralPairConfig();
        config.galaxyMaxSpeed = 1.0e6;
        config.enableTidalStripping = false;
        const double speed = 100.0 / dt;
        World world = centralPairWorld({800.0, 500.0}, {830.0, 500.0}, 5.0, 5.0,
                                       {}, {-speed, 0.0}, &config);
        for (Galaxy &galaxy : world.galaxies()) {
            galaxy.stars.clear();
        }
        // Planted in stationary Galaxy A with zero relative velocity, these
        // stay world-stationary across the non-physical merge frame change.
        plantStar(world, 7201, 2.0, {818.0, 500.0}, {});
        plantStar(world, 7202, 2.0, {732.0, 500.0}, {});
        const std::uint64_t survivorCentralId = world.galaxies()[0].central.id;
        world.step();
        CHECK(world.galaxies().size() == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(world, EventKind::StarConsumed) == 1);
        CHECK(!hasStar(world, 7201));
        CHECK(hasStar(world, 7202));
        const Event *consumed = firstKind(world, EventKind::StarConsumed);
        CHECK(consumed != nullptr);
        if (consumed != nullptr) {
            CHECK(consumed->objectId == 7201);
            CHECK_NEAR(consumed->radius, 5.0, 1e-12);
        }
        const Galaxy &survivor = world.galaxies().front();
        CHECK(survivor.central.type == CentralMassType::BlackHole);
        CHECK(survivor.central.id == survivorCentralId);
        CHECK_NEAR(survivor.central.mass, 10.16, 1e-9);
    }

    // --- A Galactic-dynamics central merger also carries both pre-contact
    // swept histories into the final cloud capture without a post-contact
    // ghost on the removed hole's continuation.
    {
        const auto makeConfig = [&](const Vec2 &focus) {
            WorldConfig config = centralPairConfig();
            config.galaxyMaxSpeed = 1.0e6;
            config.enableTidalStripping = false;
            config.dust.dustPerLogicalPixelSquared = 1.0 / 1000.0;
            config.dust.nebulaePerLogicalPixelSquared = 0.0;
            config.dust.minNebulae = 1;
            config.dust.maxNebulae = 1;
            config.dust.nebulaFocus = focus;
            config.dust.nebulaRadiusFactor = 0.002;
            config.dust.starFormationMeanIntervalSeconds = 0.0;
            return config;
        };
        const double speed = 100.0 / dt;

        // Cloud on B's pre-contact path (x ~ 821..825 between 830 and 810).
        WorldConfig preConfig = makeConfig({823.0, 500.0});
        World pre = centralPairWorld({800.0, 500.0}, {830.0, 500.0}, 5.0, 5.0,
                                     {}, {-speed, 0.0}, &preConfig);
        for (Galaxy &galaxy : pre.galaxies()) {
            galaxy.stars.clear();
        }
        CHECK(pre.nebulae().size() == 1);
        const double preDust = pre.nebulae().front().initialDust;
        pre.step();
        CHECK(pre.galaxies().size() == 1);
        CHECK(countKind(pre, EventKind::BlackHoleMerged) == 1);
        CHECK(pre.dustCaptured() > 0.8 * preDust);
        CHECK(pre.nebulae().front().dust < 0.2 * preDust);
        CHECK_NEAR(pre.initialDust() - pre.dustRemaining(), pre.dustCaptured(), 1e-6);
        const Event *dustEvent = firstKind(pre, EventKind::DustCaptured);
        CHECK(dustEvent != nullptr);
        if (dustEvent != nullptr) {
            CHECK_NEAR(dustEvent->radius, 5.0, 1e-12);
        }

        // Cloud on B's would-be post-contact continuation (x ~ 729..735)
        // lies outside the survivor's combined horizon and must stay intact.
        WorldConfig ghostConfig = makeConfig({732.0, 500.0});
        World ghost = centralPairWorld({800.0, 500.0}, {830.0, 500.0}, 5.0, 5.0,
                                       {}, {-speed, 0.0}, &ghostConfig);
        for (Galaxy &galaxy : ghost.galaxies()) {
            galaxy.stars.clear();
        }
        const double ghostDust = ghost.nebulae().front().dust;
        ghost.step();
        CHECK(ghost.galaxies().size() == 1);
        CHECK(countKind(ghost, EventKind::BlackHoleMerged) == 1);
        CHECK(ghost.dustCaptured() == 0.0);
        CHECK_NEAR(ghost.nebulae().front().dust, ghostDust, 1e-12);
        CHECK(countKind(ghost, EventKind::DustCaptured) == 0);
    }


    // --- A post-merger survivor cannot sweep its enlarged horizon from the
    // pre-merger centre into an exterior central hole. Equal radius-5 holes at
    // x=0 and x=30 move to x=0 and x=9; the stationary radius-1 central hole
    // at x=-9 remains exterior to the merged radius-10 horizon.
    {
        std::uint64_t survivorId = 0;
        std::uint64_t movingId = 0;
        std::uint64_t outerId = 0;
        const Vec2 base{500.0, 500.0};
        World world = centralScenarioWorld(934, false, survivorId, movingId,
                                           outerId, nullptr, base);
        world.step();
        CHECK(world.galaxies().size() == 2);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(world.blackHoleCount() == 0);
        CHECK(world.blackHoleMergers() == 1);
        const Galaxy *merged = nullptr;
        const Galaxy *exterior = nullptr;
        for (const Galaxy &galaxy : world.galaxies()) {
            if (galaxy.central.id == survivorId) {
                merged = &galaxy;
            } else if (galaxy.central.id == outerId) {
                exterior = &galaxy;
            }
        }
        CHECK(merged != nullptr);
        CHECK(exterior != nullptr);
        if (merged != nullptr && exterior != nullptr) {
            CHECK(merged->central.type == CentralMassType::BlackHole);
            CHECK_NEAR(merged->central.mass, 10.0, 1e-9);
            CHECK_NEAR(blackHoleHorizonRadius(merged->central.mass, world.config()),
                       10.0, 1e-12);
            CHECK_NEAR(merged->central.position.x, base.x + 4.5, 1e-3);
            CHECK_NEAR(merged->central.position.y, base.y, 1e-6);
            CHECK(exterior->central.type == CentralMassType::BlackHole);
            CHECK_NEAR(exterior->central.mass, 1.0, 1e-9);
            CHECK_NEAR(blackHoleHorizonRadius(exterior->central.mass, world.config()),
                       1.0, 1e-12);
            CHECK(exterior->central.position.x < base.x - 8.0);
            const double separation =
                (exterior->central.position - merged->central.position).length();
            CHECK(separation > 10.0 + 1.0 + 1.0);
        }
        const Event *mergedEvent = firstKind(world, EventKind::BlackHoleMerged);
        CHECK(mergedEvent != nullptr);
        if (mergedEvent != nullptr) {
            CHECK(mergedEvent->objectId == survivorId);
            CHECK_NEAR(mergedEvent->mass, 10.0, 1e-9);
            CHECK_NEAR(mergedEvent->radius, 10.0, 1e-12);
        }
        CHECK(world.starCount() == 3);
        CHECK(hasStar(world, 7601));
        CHECK(hasStar(world, 7602));
        CHECK(hasStar(world, 7603));
        CHECK(countKind(world, EventKind::StarConsumed) == 0);
    }

    // --- A third central hole near the provisional merge midpoint stays
    // exterior. The moving progenitor contacts the stationary hole late in the
    // step at x=505 with combined radius 10; the third radius-1 hole at
    // (515,510) is 14.14 away from that product and must not be provisionally
    // swallowed or leave a duplicate GalaxyMerged commit.
    {
        std::uint64_t survivorId = 0;
        std::uint64_t movingId = 0;
        std::uint64_t outerId = 0;
        const Vec2 base{500.0, 500.0};
        World world = centralScenarioWorld(934, false, survivorId, movingId,
                                           outerId, nullptr, base);
        const Vec2 exteriorCenter{515.0, 510.0};
        world.galaxies()[2].center = exteriorCenter;
        world.galaxies()[2].central.position = exteriorCenter;
        const double startingCentralMass = galaxyCentralMassTotal(world);
        const double startingStarMass = starMassTotal(world);
        const std::set<std::uint64_t> expectedStars = starIds(world);
        CHECK(expectedStars.size() == 3);
        const std::uint64_t survivorGalaxyId = world.galaxies()[0].id;
        const std::uint64_t exteriorGalaxyId = world.galaxies()[2].id;
        world.step();
        CHECK(world.galaxies().size() == 2);
        CHECK(world.galaxyMerges() == 1);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(world.blackHoleMergers() == 1);
        CHECK(world.blackHoleCount() == 0);
        const Galaxy *merged = nullptr;
        const Galaxy *exterior = nullptr;
        for (const Galaxy &galaxy : world.galaxies()) {
            if (galaxy.central.id == survivorId) {
                merged = &galaxy;
            } else if (galaxy.central.id == outerId) {
                exterior = &galaxy;
            }
        }
        CHECK(merged != nullptr);
        CHECK(exterior != nullptr);
        CHECK_NEAR(galaxyCentralMassTotal(world), startingCentralMass, 1e-9);
        if (merged != nullptr && exterior != nullptr) {
            CHECK(merged->id == survivorGalaxyId);
            CHECK(exterior->id == exteriorGalaxyId);
            CHECK_NEAR(merged->central.mass, 10.0, 1e-9);
            CHECK_NEAR(exterior->central.mass, 1.0, 1e-9);
            CHECK_NEAR(exterior->central.position.x, exteriorCenter.x, 1e-9);
            CHECK_NEAR(exterior->central.position.y, exteriorCenter.y, 1e-9);
            CHECK(hasStarInGalaxyId(world, merged->id, 7601));
            CHECK(hasStarInGalaxyId(world, merged->id, 7602));
            CHECK(hasStarInGalaxyId(world, exterior->id, 7603));
            CHECK(!hasStarInGalaxyId(world, exterior->id, 7601));
        }
        CHECK(starIds(world) == expectedStars);
        CHECK_NEAR(starMassTotal(world), startingStarMass, 1e-9);
        const std::size_t galaxyEventIndex = [&]() {
            for (std::size_t i = 0; i < world.events().size(); ++i) {
                if (world.events()[i].kind == EventKind::GalaxyMerged) {
                    return i;
                }
            }
            return world.events().size();
        }();
        const std::size_t holeEventIndex = [&]() {
            for (std::size_t i = 0; i < world.events().size(); ++i) {
                if (world.events()[i].kind == EventKind::BlackHoleMerged) {
                    return i;
                }
            }
            return world.events().size();
        }();
        CHECK(galaxyEventIndex < holeEventIndex);
    }

    // --- A roaming hole can meet a central progenitor before that central
    // hole merges. In the same geometry a stationary radius-1 roaming hole at
    // x=22 touches the moving radius-5 progenitor at t=2/21, before the two
    // central holes touch at t=19/21 once the progenitor has radius 6. The
    // resulting central horizon is radius 11, while the exterior radius-1
    // central hole at x=-9 stays separate.
    {
        std::uint64_t survivorId = 0;
        std::uint64_t movingId = 0;
        std::uint64_t outerId = 0;
        std::uint64_t roamingId = 0;
        const Vec2 base{500.0, 500.0};
        World world = centralScenarioWorld(935, true, survivorId, movingId,
                                           outerId, &roamingId, base);
        world.step();
        CHECK(world.galaxies().size() == 2);
        CHECK(world.blackHoleCount() == 0);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 2);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
        CHECK(world.blackHoleMergers() == 2);
        const Galaxy *merged = nullptr;
        const Galaxy *exterior = nullptr;
        for (const Galaxy &galaxy : world.galaxies()) {
            if (galaxy.central.id == survivorId) {
                merged = &galaxy;
            } else if (galaxy.central.id == outerId) {
                exterior = &galaxy;
            }
        }
        CHECK(merged != nullptr);
        CHECK(exterior != nullptr);
        if (merged != nullptr && exterior != nullptr) {
            CHECK(merged->central.type == CentralMassType::BlackHole);
            CHECK_NEAR(merged->central.mass, 11.0, 1e-9);
            CHECK_NEAR(blackHoleHorizonRadius(merged->central.mass, world.config()),
                       11.0, 1e-12);
            CHECK_NEAR(merged->central.position.x, base.x + 4.5, 1e-3);
            CHECK(exterior->central.type == CentralMassType::BlackHole);
            CHECK_NEAR(exterior->central.mass, 1.0, 1e-9);
            const double separation =
                (exterior->central.position - merged->central.position).length();
            CHECK(separation > 11.0 + 1.0);
        }
        std::vector<Event> holeMerges;
        std::vector<Event> galaxyMerges;
        std::size_t firstHoleIndex = 0;
        std::size_t galaxyIndex = 0;
        std::size_t secondHoleIndex = 0;
        std::size_t holeSeen = 0;
        for (std::size_t i = 0; i < world.events().size(); ++i) {
            const Event &event = world.events()[i];
            if (event.kind == EventKind::BlackHoleMerged) {
                holeMerges.push_back(event);
                if (holeSeen == 0) {
                    firstHoleIndex = i;
                } else if (holeSeen == 1) {
                    secondHoleIndex = i;
                }
                ++holeSeen;
            } else if (event.kind == EventKind::GalaxyMerged) {
                galaxyMerges.push_back(event);
                galaxyIndex = i;
            }
        }
        CHECK(holeMerges.size() == 2);
        CHECK(galaxyMerges.size() == 1);
        if (holeMerges.size() == 2) {
            // The moving progenitor absorbs the roaming hole first, growing
            // to mass 6 with a radius-6 horizon.
            CHECK(holeMerges[0].objectId == movingId);
            CHECK_NEAR(holeMerges[0].mass, 6.0, 1e-9);
            CHECK_NEAR(holeMerges[0].radius, 6.0, 1e-12);
            // The central-central contact then uses the enlarged horizons and
            // emits the survivor at its combined mass 11 / radius 11.
            CHECK(holeMerges[1].objectId == survivorId);
            CHECK_NEAR(holeMerges[1].mass, 11.0, 1e-9);
            CHECK_NEAR(holeMerges[1].radius, 11.0, 1e-12);
        }
        if (holeSeen == 2 && galaxyMerges.size() == 1) {
            CHECK(firstHoleIndex < galaxyIndex);
            CHECK(galaxyIndex < secondHoleIndex);
        }
        CHECK(world.starCount() == 3);
        CHECK(hasStar(world, 7601));
        CHECK(hasStar(world, 7602));
        CHECK(hasStar(world, 7603));
        CHECK(countKind(world, EventKind::StarConsumed) == 0);
        if (merged != nullptr) {
            const double hull = blackHoleHorizonRadius(merged->central.mass,
                                                       world.config());
            for (const Star &star : merged->stars) {
                CHECK((star.position - merged->central.position).length() > hull);
            }
        }
    }

    // --- Mixed chain edge: a central pair merges first, then its product
    // absorbs a roaming hole later in the same tick. A and B (mass 5 each)
    // touch at t=0.5; the product (horizon 10) moves onto a stationary mass-1
    // roaming hole at t=0.6. The final galaxy keeps its central role, mass 11,
    // both swarms, chronological events and no duplicate commit. -------------
    {
        std::uint64_t survivorId = 0;
        std::uint64_t movingId = 0;
        std::uint64_t outerId = 0;
        const Vec2 base{500.0, 500.0};
        World world = centralScenarioWorld(936, false, survivorId, movingId,
                                           outerId, nullptr, base);
        const Vec2 centers[3] = {base, base + Vec2{20.0, 0.0},
                                 base + Vec2{300.0, 300.0}};
        const Vec2 velocities[3] = {{}, {-20.0 / dt, 0.0}, {}};
        const double masses[3] = {5.0, 5.0, 1.0};
        for (std::size_t i = 0; i < 3; ++i) {
            Galaxy &galaxy = world.galaxies()[i];
            const Vec2 shift = centers[i] - galaxy.center;
            galaxy.center = centers[i];
            galaxy.central.position = centers[i];
            galaxy.central.mass = masses[i];
            galaxy.velocity = velocities[i];
            for (Star &star : galaxy.stars) {
                star.position += shift;
            }
        }
        const std::uint64_t roamingId = 7611;
        plantHole(world, roamingId, 1.0, base + Vec2{-7.0, 0.0}, {});
        const double startingCentralMass = galaxyCentralMassTotal(world)
            + roamingHoleMassTotal(world);
        const double startingStarMass = starMassTotal(world);
        const std::set<std::uint64_t> expectedStars = starIds(world);
        CHECK(expectedStars.size() == 3);
        CHECK(galaxyCentralMassTotal(world) == 11.0);
        CHECK(roamingHoleMassTotal(world) == 1.0);

        World replay = world;
        world.step();
        replay.step();
        CHECK(world.stateDigest() == replay.stateDigest());
        CHECK(world.events().size() == replay.events().size());
        CHECK(world.galaxies().size() == 2);
        CHECK(world.galaxyMerges() == 1);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 2);
        CHECK(world.blackHoleMergers() == 2);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
        CHECK(world.blackHoleCount() == 0);
        const Galaxy *merged = nullptr;
        const Galaxy *exterior = nullptr;
        for (const Galaxy &galaxy : world.galaxies()) {
            if (galaxy.central.id == survivorId) {
                merged = &galaxy;
            } else if (galaxy.central.id == outerId) {
                exterior = &galaxy;
            }
        }
        CHECK(merged != nullptr);
        CHECK(exterior != nullptr);
        if (merged != nullptr && exterior != nullptr) {
            CHECK(merged->central.type == CentralMassType::BlackHole);
            CHECK_NEAR(merged->central.mass, 11.0, 1e-9);
            CHECK_NEAR(blackHoleHorizonRadius(merged->central.mass, world.config()),
                       11.0, 1e-12);
            CHECK(hasStarInGalaxyId(world, merged->id, 7601));
            CHECK(hasStarInGalaxyId(world, merged->id, 7602));
            CHECK_NEAR(exterior->central.mass, 1.0, 1e-9);
            CHECK(hasStarInGalaxyId(world, exterior->id, 7603));
            CHECK(!hasStarInGalaxyId(world, exterior->id, 7601));
        }
        CHECK_NEAR(galaxyCentralMassTotal(world), startingCentralMass, 1e-9);
        CHECK(starIds(world) == expectedStars);
        CHECK_NEAR(starMassTotal(world), startingStarMass, 1e-9);

        std::vector<Event> holeMerges;
        std::size_t galaxyEventIndex = world.events().size();
        std::size_t firstHoleIndex = world.events().size();
        std::size_t secondHoleIndex = world.events().size();
        for (std::size_t i = 0; i < world.events().size(); ++i) {
            const Event &event = world.events()[i];
            if (event.kind == EventKind::GalaxyMerged) {
                galaxyEventIndex = i;
            } else if (event.kind == EventKind::BlackHoleMerged) {
                if (holeMerges.empty()) {
                    firstHoleIndex = i;
                } else if (holeMerges.size() == 1) {
                    secondHoleIndex = i;
                }
                holeMerges.push_back(event);
            }
        }
        CHECK(holeMerges.size() == 2);
        if (holeMerges.size() == 2) {
            CHECK(holeMerges[0].objectId == survivorId);
            CHECK_NEAR(holeMerges[0].mass, 10.0, 1e-9);
            CHECK(holeMerges[1].objectId == survivorId);
            CHECK_NEAR(holeMerges[1].mass, 11.0, 1e-9);
            CHECK(galaxyEventIndex < firstHoleIndex);
            CHECK(firstHoleIndex < secondHoleIndex);
        }
    }


    // --- Feeding growth expands a roaming horizon into contact at the final
    // boundary, while a true remaining gap stays separate (#80). -------------
    {
        const auto build = [](double secondX) {
            World world = World::generate(oneDisplay(), 910, finalBoundaryConfig());
            resetToSingleGalaxy(world, false, 10.0, {100.0, 100.0});
            plantHole(world, 801, 5.0, {100.0, 100.0}, {});
            plantHole(world, 802, 5.0, {secondX, 100.0}, {});
            return world;
        };

        World contact = build(110.5);
        World replay = contact;
        contact.step();
        replay.step();
        CHECK(contact.stateDigest() == replay.stateDigest());
        CHECK(contact.galaxies().size() == 1);
        CHECK(contact.galaxies().front().central.type == CentralMassType::Consumed);
        CHECK(contact.galaxies().front().central.mass == 0.0);
        CHECK(contact.denseCoresConsumed() == 1);
        CHECK(contact.blackHoles().size() == 1);
        CHECK(contact.blackHoleMergers() == 1);
        CHECK(countKind(contact, EventKind::DenseCoreConsumed) == 1);
        CHECK(countKind(contact, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(contact, EventKind::BlackHoleFormed) == 0);
        const BlackHole &merged = contact.blackHoles().front();
        CHECK(merged.id == 801);
        CHECK_NEAR(merged.mass, 10.8, 1e-9);
        CHECK_NEAR(blackHoleHorizonRadius(merged, contact.config()), 10.8, 1e-9);
        CHECK_NEAR(merged.position.x, 100.0 + 10.5 * 5.0 / 10.8, 1e-9);
        CHECK_NEAR(merged.position.y, 100.0, 1e-9);
        CHECK(merged.consumedCores == 1);
        const Event *consumed = firstKind(contact, EventKind::DenseCoreConsumed);
        const Event *mergeEvent = firstKind(contact, EventKind::BlackHoleMerged);
        CHECK(consumed != nullptr);
        CHECK(mergeEvent != nullptr);
        if (consumed != nullptr) {
            CHECK(consumed->tick == contact.tick());
            CHECK(consumed->objectId == 2);
            CHECK_NEAR(consumed->mass, 10.0, 1e-12);
            CHECK_NEAR(consumed->radius, 5.0, 1e-12);
        }
        if (mergeEvent != nullptr) {
            CHECK(mergeEvent->tick == contact.tick());
            CHECK(mergeEvent->objectId == 801);
            CHECK_NEAR(mergeEvent->mass, 10.8, 1e-9);
            CHECK_NEAR(mergeEvent->radius, 10.8, 1e-9);
            CHECK_NEAR(mergeEvent->x, merged.position.x, 1e-9);
            CHECK_NEAR(mergeEvent->y, merged.position.y, 1e-9);
        }
        CHECK(eventIndex(contact, EventKind::DenseCoreConsumed)
              < eventIndex(contact, EventKind::BlackHoleMerged));
        const std::size_t eventCount = contact.events().size();
        contact.step();
        CHECK(contact.blackHoles().size() == 1);
        CHECK(contact.blackHoleMergers() == 1);
        CHECK(contact.denseCoresConsumed() == 1);
        CHECK(contact.events().size() == eventCount);
        CHECK_NEAR(contact.blackHoles().front().mass, 10.8, 1e-9);

        World gap = build(110.9);
        gap.step();
        CHECK(gap.blackHoles().size() == 2);
        CHECK(gap.blackHoleMergers() == 0);
        CHECK(countKind(gap, EventKind::BlackHoleMerged) == 0);
        CHECK(countKind(gap, EventKind::DenseCoreConsumed) == 1);
        CHECK(gap.blackHoles()[0].id == 801);
        CHECK_NEAR(gap.blackHoles()[0].mass, 5.8, 1e-9);
        CHECK_NEAR(gap.blackHoles()[0].position.x, 100.0, 1e-9);
        CHECK(gap.blackHoles()[1].id == 802);
        CHECK_NEAR(gap.blackHoles()[1].mass, 5.0, 1e-9);
        CHECK_NEAR(gap.blackHoles()[1].position.x, 110.9, 1e-9);
        gap.step();
        CHECK(gap.blackHoles().size() == 2);
        CHECK(gap.blackHoleMergers() == 0);
        CHECK_NEAR(gap.blackHoles()[0].mass, 5.8, 1e-9);
        CHECK_NEAR(gap.blackHoles()[1].mass, 5.0, 1e-9);
    }

    // --- Feeding growth across central/roaming roles keeps the central role
    // and Galaxy ownership; both directions resolve at the final boundary. --
    {
        const auto build = [](bool centralAt100) {
            WorldConfig config = finalBoundaryConfig();
            config.density.galaxiesPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
            config.density.starsPerLogicalPixelSquared = 2.0 / (1920.0 * 1080.0);
            World world = World::generate(oneDisplay(), 928, config);
            CHECK(world.galaxies().size() == 2);
            world.galaxies().resize(2);
            configureGalaxy(world.galaxies()[0],
                            centralAt100 ? Vec2{100.0, 100.0} : Vec2{110.5, 100.0},
                            CentralMassType::BlackHole, 5.0);
            configureGalaxy(world.galaxies()[1], {100.0, 100.0},
                            CentralMassType::DenseCore, 10.0);
            world.blackHoles().clear();
            plantHole(world, 807, 5.0,
                      centralAt100 ? Vec2{110.5, 100.0} : Vec2{100.0, 100.0}, {});
            plantStarInGalaxy(world.galaxies()[0], 7101, 1.0, {400.0, 400.0});
            return world;
        };

        World centralFeeds = build(true);
        const std::uint64_t centralGalaxyId = centralFeeds.galaxies()[0].id;
        const std::uint64_t centralId = centralFeeds.galaxies()[0].central.id;
        centralFeeds.step();
        CHECK(centralFeeds.galaxies().size() == 2);
        CHECK(centralFeeds.blackHoles().empty());
        CHECK(centralFeeds.blackHoleMergers() == 1);
        CHECK(countKind(centralFeeds, EventKind::GalaxyMerged) == 0);
        CHECK(countKind(centralFeeds, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(centralFeeds, EventKind::DenseCoreConsumed) == 1);
        const Galaxy &centralGalaxy = centralFeeds.galaxies()[0];
        CHECK(centralGalaxy.id == centralGalaxyId);
        CHECK(centralGalaxy.central.type == CentralMassType::BlackHole);
        CHECK(centralGalaxy.central.id == centralId);
        CHECK_NEAR(centralGalaxy.central.mass, 10.8, 1e-9);
        CHECK_NEAR(centralGalaxy.central.position.x, 100.0, 1e-9);
        CHECK_NEAR(centralGalaxy.central.position.y, 100.0, 1e-9);
        CHECK(centralFeeds.galaxies()[1].central.type == CentralMassType::Consumed);
        CHECK(centralFeeds.galaxies()[1].central.mass == 0.0);
        CHECK(centralFeeds.starCount() == 1);
        CHECK(hasStarInGalaxyId(centralFeeds, centralGalaxyId, 7101));
        const Event *centralEvent = firstKind(centralFeeds, EventKind::BlackHoleMerged);
        CHECK(centralEvent != nullptr);
        if (centralEvent != nullptr) {
            CHECK(centralEvent->objectId == centralId);
            CHECK_NEAR(centralEvent->mass, 10.8, 1e-9);
            CHECK_NEAR(centralEvent->radius, 10.8, 1e-12);
            CHECK_NEAR(centralEvent->x, 100.0, 1e-9);
            CHECK_NEAR(centralEvent->y, 100.0, 1e-9);
        }

        World roamingFeeds = build(false);
        const std::uint64_t rGalaxyId = roamingFeeds.galaxies()[0].id;
        const std::uint64_t rCentralId = roamingFeeds.galaxies()[0].central.id;
        roamingFeeds.step();
        CHECK(roamingFeeds.galaxies().size() == 2);
        CHECK(roamingFeeds.blackHoles().empty());
        CHECK(roamingFeeds.blackHoleMergers() == 1);
        CHECK(countKind(roamingFeeds, EventKind::GalaxyMerged) == 0);
        CHECK(countKind(roamingFeeds, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(roamingFeeds, EventKind::DenseCoreConsumed) == 1);
        const Galaxy &roamingGalaxy = roamingFeeds.galaxies()[0];
        CHECK(roamingGalaxy.id == rGalaxyId);
        CHECK(roamingGalaxy.central.type == CentralMassType::BlackHole);
        CHECK(roamingGalaxy.central.id == rCentralId);
        CHECK_NEAR(roamingGalaxy.central.mass, 10.8, 1e-9);
        CHECK_NEAR(roamingGalaxy.central.position.x, 110.5, 1e-9);
        CHECK_NEAR(roamingGalaxy.central.position.y, 100.0, 1e-9);
        CHECK(roamingFeeds.starCount() == 1);
        CHECK(hasStarInGalaxyId(roamingFeeds, rGalaxyId, 7101));
        const Event *roamingEvent = firstKind(roamingFeeds, EventKind::BlackHoleMerged);
        CHECK(roamingEvent != nullptr);
        if (roamingEvent != nullptr) {
            CHECK(roamingEvent->objectId == rCentralId);
            CHECK_NEAR(roamingEvent->mass, 10.8, 1e-9);
            CHECK_NEAR(roamingEvent->radius, 10.8, 1e-12);
            CHECK_NEAR(roamingEvent->x, 110.5, 1e-9);
            CHECK_NEAR(roamingEvent->y, 100.0, 1e-9);
        }
    }

    // --- Growth-driven central-central contact commits one Galaxy merge and
    // one black-hole merger; the enlarged product consumes newly contained
    // exterior matter with ownership and bookkeeping intact. ----------------
    {
        WorldConfig config = finalBoundaryConfig();
        config.density.galaxiesPerLogicalPixelSquared = 3.0 / (1920.0 * 1080.0);
        config.density.starsPerLogicalPixelSquared = 3.0 / (1920.0 * 1080.0);
        World world = World::generate(oneDisplay(), 929, config);
        CHECK(world.galaxies().size() == 3);
        world.galaxies().resize(3);
        configureGalaxy(world.galaxies()[0], {100.0, 100.0}, CentralMassType::BlackHole, 5.0);
        configureGalaxy(world.galaxies()[1], {110.5, 100.0}, CentralMassType::BlackHole, 5.0);
        configureGalaxy(world.galaxies()[2], {100.0, 100.0}, CentralMassType::DenseCore, 10.0);
        world.blackHoles().clear();
        plantStarInGalaxy(world.galaxies()[0], 7511, 1.0, {300.0, 300.0});
        plantStarInGalaxy(world.galaxies()[1], 7512, 1.0, {300.0, 310.0});
        plantStarInGalaxy(world.galaxies()[2], 7513, 1.0, {300.0, 320.0});
        plantStarInGalaxy(world.galaxies()[1], 7514, 2.0, {104.86, 107.5});
        const std::uint64_t survivorGalaxyId = world.galaxies()[0].id;
        const std::uint64_t removedGalaxyId = world.galaxies()[1].id;
        const std::uint64_t coreGalaxyId = world.galaxies()[2].id;
        const std::uint64_t survivorCentralId = world.galaxies()[0].central.id;
        const double expectedMidX = 100.0 + 10.5 * 5.0 / 10.8;
        const double expectedMass = 10.8
            + std::min(2.0 * config.blackHoleFeedGain, config.blackHoleMaxGainPerMeal);
        const double startingStarMass = starMassTotal(world);
        World replay = world;
        world.step();
        replay.step();
        CHECK(world.stateDigest() == replay.stateDigest());
        CHECK(world.galaxies().size() == 2);
        CHECK(world.galaxyMerges() == 1);
        CHECK(world.blackHoleMergers() == 1);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        CHECK(countKind(world, EventKind::GalaxyMerged) == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(countKind(world, EventKind::StarConsumed) == 1);
        CHECK_NEAR(starMassTotal(world), startingStarMass - 2.0, 1e-9);
        CHECK(!hasStar(world, 7514));
        CHECK(hasStarInGalaxyId(world, survivorGalaxyId, 7511));
        CHECK(hasStarInGalaxyId(world, survivorGalaxyId, 7512));
        CHECK(hasStarInGalaxyId(world, coreGalaxyId, 7513));

        const Galaxy *survivor = nullptr;
        const Galaxy *coreGalaxy = nullptr;
        bool removedPresent = false;
        for (const Galaxy &galaxy : world.galaxies()) {
            if (galaxy.id == survivorGalaxyId) {
                survivor = &galaxy;
            } else if (galaxy.id == coreGalaxyId) {
                coreGalaxy = &galaxy;
            }
            if (galaxy.id == removedGalaxyId) {
                removedPresent = true;
            }
        }
        CHECK(!removedPresent);
        CHECK(survivor != nullptr);
        CHECK(coreGalaxy != nullptr);
        if (survivor != nullptr) {
            CHECK(survivor->central.type == CentralMassType::BlackHole);
            CHECK(survivor->central.id == survivorCentralId);
            CHECK_NEAR(survivor->central.mass, expectedMass, 1e-9);
            CHECK_NEAR(blackHoleHorizonRadius(survivor->central.mass, config),
                       expectedMass, 1e-12);
            CHECK_NEAR(survivor->central.position.x, expectedMidX, 1e-9);
            CHECK_NEAR(survivor->central.position.y, 100.0, 1e-9);
        }
        if (coreGalaxy != nullptr) {
            CHECK(coreGalaxy->central.type == CentralMassType::Consumed);
            CHECK(coreGalaxy->central.mass == 0.0);
            CHECK(hasStarInGalaxyId(world, coreGalaxyId, 7513));
        }
        const Event *starEvent = firstKind(world, EventKind::StarConsumed);
        CHECK(starEvent != nullptr);
        if (starEvent != nullptr) {
            CHECK(starEvent->objectId == 7514);
            CHECK_NEAR(starEvent->mass, 2.0, 1e-12);
            CHECK_NEAR(starEvent->radius, 10.8, 1e-12);
        }
        const Event *galaxyEvent = firstKind(world, EventKind::GalaxyMerged);
        const Event *holeEvent = firstKind(world, EventKind::BlackHoleMerged);
        CHECK(galaxyEvent != nullptr);
        CHECK(holeEvent != nullptr);
        if (holeEvent != nullptr) {
            CHECK(holeEvent->objectId == survivorCentralId);
            CHECK_NEAR(holeEvent->mass, 10.8, 1e-9);
            CHECK_NEAR(holeEvent->radius, 10.8, 1e-12);
        }
        CHECK(eventIndex(world, EventKind::DenseCoreConsumed)
              < eventIndex(world, EventKind::GalaxyMerged));
        CHECK(eventIndex(world, EventKind::GalaxyMerged)
              < eventIndex(world, EventKind::BlackHoleMerged));
        CHECK(eventIndex(world, EventKind::BlackHoleMerged)
              < eventIndex(world, EventKind::StarConsumed));
    }

    // --- One feeding expansion cascades through repeated final-boundary
    // contacts until no overlapping pair remains. ----------------------------
    {
        World world = World::generate(oneDisplay(), 910, finalBoundaryConfig());
        resetToSingleGalaxy(world, false, 10.0, {100.0, 100.0});
        plantHole(world, 801, 5.0, {100.0, 100.0}, {});
        plantHole(world, 802, 5.0, {110.2, 100.0}, {});
        plantHole(world, 803, 5.0, {120.4, 100.0}, {});
        World replay = world;
        world.step();
        replay.step();
        CHECK(world.stateDigest() == replay.stateDigest());
        CHECK(world.blackHoles().size() == 1);
        CHECK(world.blackHoleMergers() == 2);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 2);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        const BlackHole &hole = world.blackHoles().front();
        CHECK(hole.id == 801);
        CHECK_NEAR(hole.mass, 15.8, 1e-9);
        CHECK_NEAR(blackHoleHorizonRadius(hole, world.config()), 15.8, 1e-9);
        CHECK_NEAR(hole.position.x, (1131.0 + 602.0) / 15.8, 1e-9);
        CHECK_NEAR(hole.position.y, 100.0, 1e-9);
        CHECK(hole.consumedCores == 1);
        std::vector<Event> holeMerges;
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::BlackHoleMerged) {
                holeMerges.push_back(event);
            }
        }
        CHECK(holeMerges.size() == 2);
        if (holeMerges.size() == 2) {
            CHECK(holeMerges[0].objectId == 801);
            CHECK_NEAR(holeMerges[0].mass, 10.8, 1e-9);
            CHECK_NEAR(holeMerges[0].radius, 10.8, 1e-12);
            CHECK_NEAR(holeMerges[0].x, 1131.0 / 10.8, 1e-9);
            CHECK(holeMerges[1].objectId == 801);
            CHECK_NEAR(holeMerges[1].mass, 15.8, 1e-9);
            CHECK_NEAR(holeMerges[1].radius, 15.8, 1e-12);
            CHECK_NEAR(holeMerges[1].x, (1131.0 + 602.0) / 15.8, 1e-9);
        }
        CHECK(eventIndex(world, EventKind::DenseCoreConsumed)
              < eventIndex(world, EventKind::BlackHoleMerged, 0));
        CHECK(eventIndex(world, EventKind::BlackHoleMerged, 0)
              < eventIndex(world, EventKind::BlackHoleMerged, 1));
    }

    // --- Late debris feeds a horizon and causes final contact; product growth
    // atomically consumes newly contained exterior debris after the merge. --
    {
        World world = World::generate(oneDisplay(), 910, finalBoundaryConfig());
        resetToSingleGalaxy(world, false, 1.0e-9, {1800.0, 900.0});
        plantHole(world, 801, 5.0, {100.0, 100.0}, {});
        plantHole(world, 802, 5.0, {110.5, 100.0}, {});
        plantDebris(world, 991, 1.0, {100.0, 100.0});
        plantDebris(world, 992, 0.5, {104.77272727272727, 106.5});
        World replay = world;
        world.step();
        replay.step();
        CHECK(world.stateDigest() == replay.stateDigest());
        CHECK(world.debris().empty());
        CHECK(world.debrisCapturedCount() == 2);
        CHECK_NEAR(world.debrisCapturedMass(), 1.5, 1e-9);
        CHECK(world.blackHoles().size() == 1);
        CHECK(world.blackHoleMergers() == 1);
        CHECK(countKind(world, EventKind::DebrisCaptured) == 2);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        const BlackHole &hole = world.blackHoles().front();
        CHECK(hole.id == 801);
        CHECK_NEAR(hole.mass, 11.5, 1e-9);
        CHECK_NEAR(blackHoleHorizonRadius(hole, world.config()), 11.5, 1e-9);
        CHECK_NEAR(hole.position.x, 100.0 + 10.5 * 5.0 / 11.0, 1e-9);
        CHECK_NEAR(hole.position.y, 100.0, 1e-9);
        const Event *firstCapture = firstKind(world, EventKind::DebrisCaptured);
        const Event *mergeEvent = firstKind(world, EventKind::BlackHoleMerged);
        CHECK(firstCapture != nullptr);
        CHECK(mergeEvent != nullptr);
        if (firstCapture != nullptr) {
            CHECK(firstCapture->objectId == 991);
            CHECK_NEAR(firstCapture->mass, 1.0, 1e-12);
            CHECK_NEAR(firstCapture->radius, 5.0, 1e-12);
        }
        if (mergeEvent != nullptr) {
            CHECK(mergeEvent->objectId == 801);
            CHECK_NEAR(mergeEvent->mass, 11.0, 1e-9);
            CHECK_NEAR(mergeEvent->radius, 11.0, 1e-12);
        }
        CHECK(eventIndex(world, EventKind::DebrisCaptured, 0)
              < eventIndex(world, EventKind::BlackHoleMerged));
        CHECK(eventIndex(world, EventKind::BlackHoleMerged)
              < eventIndex(world, EventKind::DebrisCaptured, 1));
        const std::uint64_t capturedId = world.events()[eventIndex(
            world, EventKind::DebrisCaptured, 1)].objectId;
        CHECK(capturedId == 992);
    }

    // --- A newborn Star inside a horizon feeds it at the final boundary and
    // grows it into contact with another hole in the same tick. -------------
    {
        WorldConfig config = finalBoundaryConfig();
        config.minStarMass = 5.0;
        config.maxStarMass = 5.0;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000.0;
        config.dust.nebulaePerLogicalPixelSquared = 0.0;
        config.dust.minNebulae = 1;
        config.dust.maxNebulae = 1;
        config.dust.nebulaFocus = {100.0, 100.0};
        config.dust.nebulaRadiusFactor = 0.008;
        config.dust.starFormationMeanIntervalSeconds = kFixedTimestepSeconds;
        config.dust.starFormationReferenceArea = 1920.0 * 1080.0;
        config.dust.starFormationDustCost = 50.0;
        config.dust.galaxyFormationMinInitialDust = 1.0e15;
        World world = World::generate(oneDisplay(), 945, config);
        resetToSingleGalaxy(world, false, 1.0e-9, {1800.0, 900.0});
        plantHole(world, 801, 5.0, {100.0, 100.0}, {});
        plantHole(world, 802, 5.0, {110.3, 100.0}, {});
        World replay = world;
        world.step();
        replay.step();
        CHECK(world.stateDigest() == replay.stateDigest());
        CHECK(world.starsFormed() == 1);
        CHECK(countKind(world, EventKind::StarFormed) == 1);
        CHECK(countKind(world, EventKind::StarConsumed) == 1);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(world.starCount() == 0);
        CHECK(world.blackHoles().size() == 1);
        CHECK(world.blackHoleMergers() == 1);
        const BlackHole &merged = world.blackHoles().front();
        CHECK(merged.id == 801);
        CHECK_NEAR(merged.mass, 10.4, 1e-9);
        CHECK_NEAR(blackHoleHorizonRadius(merged, config), 10.4, 1e-9);
        CHECK_NEAR(merged.position.x, 100.0 + 10.3 * 5.0 / 10.4, 1e-9);
        CHECK_NEAR(merged.position.y, 100.0, 1e-9);
        CHECK(merged.consumedStars == 1);
        const Event *formed = firstKind(world, EventKind::StarFormed);
        const Event *consumed = firstKind(world, EventKind::StarConsumed);
        const Event *mergeEvent = firstKind(world, EventKind::BlackHoleMerged);
        CHECK(formed != nullptr);
        CHECK(consumed != nullptr);
        CHECK(mergeEvent != nullptr);
        if (formed != nullptr) {
            CHECK_NEAR(formed->mass, 5.0, 1e-12);
        }
        if (consumed != nullptr) {
            CHECK_NEAR(consumed->mass, 5.0, 1e-12);
            CHECK_NEAR(consumed->radius, 5.0, 1e-12);
        }
        if (mergeEvent != nullptr) {
            CHECK(mergeEvent->objectId == 801);
            CHECK_NEAR(mergeEvent->mass, 10.4, 1e-9);
            CHECK_NEAR(mergeEvent->radius, 10.4, 1e-12);
        }
        CHECK(eventIndex(world, EventKind::StarFormed)
              < eventIndex(world, EventKind::StarConsumed));
        CHECK(eventIndex(world, EventKind::StarConsumed)
              < eventIndex(world, EventKind::BlackHoleMerged));
    }

    // --- A condensate Galaxy born after the black-hole pass feeds a roaming
    // hole; its Stars are consumed before the growth-driven final merge. ----
    {
        WorldConfig config = finalBoundaryConfig();
        config.dust.dustPerLogicalPixelSquared = 1.0 / 1000.0;
        config.dust.nebulaePerLogicalPixelSquared = 0.0;
        config.dust.minNebulae = 1;
        config.dust.maxNebulae = 1;
        config.dust.nebulaFocus = {100.0, 100.0};
        config.dust.nebulaRadiusFactor = 0.01;
        config.dust.starFormationMeanIntervalSeconds = kFixedTimestepSeconds;
        config.dust.starFormationReferenceArea = 1920.0 * 1080.0;
        config.dust.galaxyFormationDustFraction = 0.99;
        config.dust.galaxyFormationMinInitialDust = 1.0;
        config.dust.galaxyFormationDustCost = 40.0;
        config.dust.galaxyFormationCentralMass = 100.0;
        config.dust.galaxyFormationStarterStars = 3;
        config.dust.galaxyFormationRadiusFactor = 0.0;
        World world = World::generate(oneDisplay(), 946, config);
        resetToSingleGalaxy(world, false, 1.0e-9, {1800.0, 900.0});
        plantHole(world, 801, 5.0, {100.0, 100.0}, {});
        plantHole(world, 802, 5.0, {110.5, 100.0}, {});
        World replay = world;
        world.step();
        replay.step();
        CHECK(world.stateDigest() == replay.stateDigest());
        CHECK(countKind(world, EventKind::GalaxyFormed) == 1);
        CHECK(world.galaxiesFormedDuringRun() == 1);
        CHECK(countKind(world, EventKind::StarFormed) == 0);
        CHECK(countKind(world, EventKind::DenseCoreConsumed) == 1);
        CHECK(countKind(world, EventKind::StarConsumed) == 3);
        CHECK(countKind(world, EventKind::BlackHoleMerged) == 1);
        CHECK(world.galaxies().size() == 2);
        CHECK(world.galaxies().back().central.type == CentralMassType::Consumed);
        CHECK(world.galaxies().back().central.mass == 0.0);
        CHECK(world.starCount() == 0);
        CHECK(world.blackHoles().size() == 1);
        CHECK(world.blackHoleMergers() == 1);
        const BlackHole &merged = world.blackHoles().front();
        double expectedFeedGain = std::min(100.0 * config.blackHoleFeedGain,
                                           config.blackHoleMaxGainPerGalaxy);
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::StarConsumed) {
                expectedFeedGain += std::min(event.mass * config.blackHoleFeedGain,
                                             config.blackHoleMaxGainPerMeal);
            }
        }
        CHECK(merged.id == 801);
        CHECK_NEAR(merged.mass, 10.0 + expectedFeedGain, 1e-9);
        CHECK(merged.consumedCores == 1);
        CHECK(merged.consumedStars == 3);
        CHECK(eventIndex(world, EventKind::GalaxyFormed)
              < eventIndex(world, EventKind::DenseCoreConsumed));
        CHECK(eventIndex(world, EventKind::DenseCoreConsumed)
              < eventIndex(world, EventKind::StarConsumed));
        CHECK(eventIndex(world, EventKind::StarConsumed, 2)
              < eventIndex(world, EventKind::BlackHoleMerged));
    }

    return gctest::report("core-black-hole-coalescence");
}
