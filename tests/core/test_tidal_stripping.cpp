// Ticket #81: tidal stripping and debris during black hole flybys.
//
// A close pass outside the event horizon can strip outer material from a Star
// or dense core into a debris stream. The body can survive the encounter or be
// fully disrupted outside the horizon; debris that later crosses the horizon
// credits its mass to the black hole, and escaping debris stays outside the
// star-forming dust budget. All behavior is checked through the public World
// state, events and render Frame.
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

double eventMassSum(const World &world, EventKind kind)
{
    double total = 0.0;
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            total += event.mass;
        }
    }
    return total;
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
    config.blackHoleInitialDriftSpeed = 0.0;
    config.blackHoleGalaxyPull = 0.0;
    config.blackHoleMaxSpeed = 1.0e9;
    config.blackHoleGalaxySwallowFactor = 0.0;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    return config;
}

void resetGalaxy(World &world, const Vec2 &center, double centralMass,
                 CentralMassType type = CentralMassType::DenseCore)
{
    CHECK(!world.galaxies().empty());
    world.galaxies().resize(1);
    Galaxy &galaxy = world.galaxies().front();
    galaxy.stars.clear();
    galaxy.remnants.clear();
    galaxy.center = center;
    galaxy.velocity = Vec2{};
    galaxy.radius = 2000.0;
    galaxy.central.id = galaxy.central.id == 0 ? 1 : galaxy.central.id;
    galaxy.central.position = center;
    galaxy.central.mass = centralMass;
    galaxy.central.type = type;
    world.blackHoles().clear();
}

void plantStar(World &world, std::uint64_t id, double mass, const Vec2 &position,
               const Vec2 &velocity)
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

void plantHole(World &world, std::uint64_t id, double mass, const Vec2 &position,
               const Vec2 &velocity)
{
    BlackHole hole;
    hole.id = id;
    hole.mass = mass;
    hole.position = position;
    hole.velocity = velocity;
    hole.originGalaxyId = world.galaxies().front().id;
    world.blackHoles().push_back(hole);
}

const Star *findStar(const World &world, std::uint64_t id)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            if (star.id == id) {
                return &star;
            }
        }
    }
    return nullptr;
}

// A single Star at the World centre and a roaming hole crossing horizontally
// at impact parameter `impact` with speed `speed`. The hole mass 1000 with the
// default horizon scale puts the horizon at 0.5 World units, so every tested
// pass is outside the event horizon.
World makeFlyby(double impact, double speed, const Vec2 &starVelocity = {},
                WorldConfig config = controlledConfig())
{
    World world = World::generate(oneDisplay(), 810, config);
    resetGalaxy(world, {100.0, 100.0}, 1.0e-9);
    const Vec2 starPos{960.0, 540.0};
    plantStar(world, 901, 2.0, starPos, starVelocity);
    const double travel = 20.0;
    plantHole(world, 801, 1000.0, {starPos.x - travel, starPos.y + impact},
              {speed, 0.0});
    return world;
}

} // namespace

int main()
{
    // --- Intact graze: far enough that tides do not remove material --------
    {
        World world = makeFlyby(3.0, 120.0);
        for (int i = 0; i < 80; ++i) {
            world.step();
        }
        const Star *star = findStar(world, 901);
        CHECK(star != nullptr);
        if (star != nullptr) {
            CHECK_NEAR(star->mass, 2.0, 1e-12);
        }
        CHECK(world.debris().empty());
        CHECK(world.tidalStripCount() == 0);
        CHECK(countKind(world, EventKind::TidalStripped) == 0);
        CHECK(world.debrisStrippedMass() == 0.0);
    }

    // --- Partial stripping: a survivor plus debris stream ------------------
    {
        World world = makeFlyby(2.0, 120.0);
        for (int i = 0; i < 120; ++i) {
            world.step();
        }
        const Star *star = findStar(world, 901);
        CHECK(star != nullptr);
        CHECK(star != nullptr && star->mass > 0.0 && star->mass < 2.0);
        CHECK(world.tidalStripCount() > 0);
        CHECK(countKind(world, EventKind::TidalStripped) == world.tidalStripCount());
        CHECK(world.debrisStrippedMass() > 0.0);
        CHECK(countKind(world, EventKind::TidalDisrupted) == 0);
        const double removed = 2.0 - (star != nullptr ? star->mass : 0.0);
        CHECK_NEAR(world.debrisStrippedMass(), removed, 1e-9);
        CHECK_NEAR(eventMassSum(world, EventKind::TidalStripped),
                   world.debrisStrippedMass(), 1e-9);
        CHECK_NEAR(world.debrisStrippedMass(),
                   world.debrisMass() + world.debrisCapturedMass()
                       + world.debrisEscapedMass(),
                   1e-9);
    }

    // --- Full disruption outside the horizon -------------------------------
    {
        World world = makeFlyby(1.5, 120.0);
        for (int i = 0; i < 120; ++i) {
            world.step();
        }
        CHECK(findStar(world, 901) == nullptr);
        CHECK(world.tidalDisruptionCount() == 1);
        CHECK(countKind(world, EventKind::TidalDisrupted) == 1);
        CHECK(world.debrisStrippedMass() > 0.0);
        CHECK_NEAR(world.debrisStrippedMass(), 2.0, 1e-9);
        // No horizon consumed the Star: the disruption happened outside it.
        CHECK(world.starsConsumed() == 0);
        CHECK(countKind(world, EventKind::StarConsumed) == 0);
        CHECK_NEAR(world.debrisStrippedMass(),
                   world.debrisMass() + world.debrisCapturedMass()
                       + world.debrisEscapedMass(),
                   1e-9);
    }

    // --- Exposure time: a slower comparable pass strips at least as much ---
    {
        World fast = makeFlyby(2.0, 400.0);
        World slow = makeFlyby(2.0, 60.0);
        for (int i = 0; i < 160; ++i) {
            fast.step();
            slow.step();
        }
        const Star *fastStar = findStar(fast, 901);
        const double fastMass = fastStar != nullptr ? fastStar->mass : 0.0;
        const Star *slowStar = findStar(slow, 901);
        const double slowMass = slowStar != nullptr ? slowStar->mass : 0.0;
        CHECK(slow.debrisStrippedMass() > fast.debrisStrippedMass());
        CHECK(slow.debrisStrippedMass() > 0.0);
        CHECK(slowMass < fastMass);
    }

    // --- Self-binding: a more tightly bound body keeps more material ------
    {
        WorldConfig loose = controlledConfig();
        loose.tidalSelfBinding = 1.0;
        WorldConfig tight = controlledConfig();
        tight.tidalSelfBinding = 4.0;
        World a = makeFlyby(2.0, 120.0, {}, loose);
        World b = makeFlyby(2.0, 120.0, {}, tight);
        for (int i = 0; i < 160; ++i) {
            a.step();
            b.step();
        }
        CHECK(a.debrisStrippedMass() > b.debrisStrippedMass());
        CHECK(b.debrisStrippedMass() >= 0.0);
    }

    // --- Dense core: partial stripping keeps the core and the Galaxy ------
    {
        WorldConfig config = controlledConfig();
        World world = World::generate(oneDisplay(), 811, config);
        const Vec2 corePos{960.0, 540.0};
        resetGalaxy(world, corePos, 3000.0, CentralMassType::DenseCore);
        Galaxy &galaxy = world.galaxies().front();
        plantStar(world, 902, 1.0, {100.0, 100.0}, {});
        const std::uint64_t coreId = galaxy.central.id;
        plantHole(world, 802, 1000.0, {corePos.x - 20.0, corePos.y + 1.0},
                  {20.0, 0.0});
        const double initialCentral = galaxy.central.mass;
        for (int i = 0; i < 400; ++i) {
            world.step();
        }
        CHECK(world.galaxies().size() == 1);
        const Galaxy &after = world.galaxies().front();
        CHECK(after.central.id == coreId);
        CHECK(after.central.type == CentralMassType::DenseCore);
        CHECK(after.central.mass > 0.0);
        CHECK(after.central.mass < initialCentral);
        CHECK(world.tidalStripCount() > 0);
        CHECK(countKind(world, EventKind::TidalStripped) > 0);
        CHECK(world.debris().size() > 0);
        CHECK(world.starCount() == 1); // exterior swarm stays
        CHECK_NEAR(initialCentral - after.central.mass,
                   world.debrisStrippedMass(), 1e-9);
    }

    // --- Dense core: full disruption outside the horizon leaves the swarm --
    {
        WorldConfig config = controlledConfig();
        World world = World::generate(oneDisplay(), 812, config);
        const Vec2 corePos{960.0, 540.0};
        resetGalaxy(world, corePos, 3000.0, CentralMassType::DenseCore);
        Galaxy &galaxy = world.galaxies().front();
        plantStar(world, 903, 1.0, {100.0, 100.0}, {});
        plantHole(world, 803, 1000.0, {corePos.x - 20.0, corePos.y + 0.9},
                  {20.0, 0.0});
        for (int i = 0; i < 400; ++i) {
            world.step();
        }
        CHECK(world.galaxies().size() == 1);
        CHECK(world.galaxies().front().central.mass == 0.0);
        CHECK(world.galaxies().front().central.type == CentralMassType::Consumed);
        CHECK(world.starCount() == 1);
        CHECK(world.tidalDisruptionCount() == 1);
        CHECK(countKind(world, EventKind::TidalDisrupted) == 1);
        CHECK(world.debrisStrippedMass() > 0.0);
        CHECK_NEAR(world.debrisStrippedMass(), 3000.0, 1e-9);
        const RenderFrame frame = buildViewModel(world);
        bool coreStillRendered = false;
        for (const RenderObject &object : frame.objects) {
            if (object.id == world.galaxies().front().central.id) {
                coreStillRendered = true;
            }
        }
        CHECK(!coreStillRendered);
    }

    // --- Captured debris feeds a hole only at horizon crossing; escaping
    //     debris stays outside the star-forming dust budget ------------------
    {
        WorldConfig config = controlledConfig();
        config.dust.dustPerLogicalPixelSquared = 1.0 / 2000.0;
        config.dust.minNebulae = 1;
        config.dust.maxNebulae = 1;
        World world = World::generate(oneDisplay(), 813, config);
        resetGalaxy(world, {100.0, 100.0}, 1.0e-9);
        const Vec2 starPos{960.0, 540.0};
        plantStar(world, 904, 2.0, starPos, {});
        plantHole(world, 804, 1000.0, {starPos.x - 20.0, starPos.y + 1.5},
                  {120.0, 0.0});
        const double initialDust = world.dustRemaining();
        const double holeMassBefore = world.blackHoles().front().mass;
        double capturedBeforeFirstEvent = 0.0;
        bool sawCapturedEvent = false;
        bool dustStayedOutsideDebris = true;
        for (int i = 0; i < 180; ++i) {
            world.step();
            const double captured = world.debrisCapturedMass();
            if (captured > 0.0 && !sawCapturedEvent) {
                sawCapturedEvent = true;
                CHECK(world.debrisCapturedCount() > 0);
            }
            if (!sawCapturedEvent) {
                capturedBeforeFirstEvent = captured;
            }
            dustStayedOutsideDebris = dustStayedOutsideDebris
                && world.dustRemaining() <= initialDust + 1e-9;
        }
        CHECK(sawCapturedEvent);
        CHECK(capturedBeforeFirstEvent == 0.0);
        CHECK_NEAR(world.debrisCapturedMass(),
                   eventMassSum(world, EventKind::DebrisCaptured), 1e-9);
        const double holeMassAfter = world.blackHoles().front().mass;
        CHECK_NEAR(holeMassAfter - holeMassBefore, world.debrisCapturedMass(), 1e-6);
        CHECK(world.dustRemaining() == initialDust);
        CHECK(dustStayedOutsideDebris);
        // A whole stripped stream is accounted even as pieces escape/fade.
        CHECK_NEAR(world.debrisStrippedMass(),
                   world.debrisMass() + world.debrisCapturedMass()
                       + world.debrisEscapedMass(),
                   1e-9);
        CHECK(world.debrisEscapedMass() >= 0.0);
        CHECK(world.starsConsumed() == 0);
        CHECK(countKind(world, EventKind::StarConsumed) == 0);
    }

    // --- Over-cap debris capture credits the full mass without shrinking ---
    {
        WorldConfig config = controlledConfig();
        config.blackHoleMaxMass = 500.0;
        World world = World::generate(oneDisplay(), 815, config);
        resetGalaxy(world, {100.0, 100.0}, 1.0e-9);
        const Vec2 starPos{960.0, 540.0};
        plantStar(world, 906, 2.0, starPos, {});
        plantHole(world, 806, 1000.0, {starPos.x - 20.0, starPos.y + 1.5},
                  {120.0, 0.0});
        const double holeMassBefore = world.blackHoles().front().mass;
        CHECK(holeMassBefore > config.blackHoleMaxMass);
        for (int i = 0; i < 180; ++i) {
            world.step();
        }
        CHECK(world.debrisCapturedCount() > 0);
        CHECK(world.debrisCapturedMass() > 0.0);
        CHECK_NEAR(eventMassSum(world, EventKind::DebrisCaptured),
                   world.debrisCapturedMass(), 1e-9);
        const double holeMassAfter = world.blackHoles().front().mass;
        CHECK(holeMassAfter >= holeMassBefore);
        CHECK_NEAR(holeMassAfter - holeMassBefore, world.debrisCapturedMass(), 1e-6);
        CHECK_NEAR(world.debrisStrippedMass(),
                   world.debrisMass() + world.debrisCapturedMass()
                       + world.debrisEscapedMass(),
                   1e-9);
    }

    // --- Escaping debris ages out without touching the dust budget --------
    {
        WorldConfig config = controlledConfig();
        config.dust.dustPerLogicalPixelSquared = 1.0 / 2000.0;
        config.dust.minNebulae = 1;
        config.dust.maxNebulae = 1;
        config.debrisLifetimeSeconds = 0.02;
        World world = World::generate(oneDisplay(), 814, config);
        resetGalaxy(world, {100.0, 100.0}, 1.0e-9);
        const Vec2 starPos{960.0, 540.0};
        plantStar(world, 905, 2.0, starPos, {});
        plantHole(world, 805, 1000.0, {starPos.x - 20.0, starPos.y + 1.5},
                  {120.0, 0.0});
        const double initialDust = world.dustRemaining();
        const double holeMassBefore = world.blackHoles().front().mass;
        for (int i = 0; i < 40; ++i) {
            world.step();
        }
        CHECK(world.debrisEscapedCount() > 0);
        CHECK(world.debrisEscapedMass() > 0.0);
        CHECK(countKind(world, EventKind::DebrisEscaped) == world.debrisEscapedCount());
        CHECK_NEAR(eventMassSum(world, EventKind::DebrisEscaped),
                   world.debrisEscapedMass(), 1e-9);
        CHECK_NEAR(world.blackHoles().front().mass - holeMassBefore,
                   world.debrisCapturedMass(), 1e-6);
        CHECK(world.dustRemaining() == initialDust);
        CHECK_NEAR(world.debrisStrippedMass(),
                   world.debrisMass() + world.debrisCapturedMass()
                       + world.debrisEscapedMass(),
                   1e-9);
    }

    // --- Frames publish debris with a distinct render kind -----------------
    {
        World world = makeFlyby(2.0, 120.0);
        for (int i = 0; i < 120; ++i) {
            world.step();
        }
        CHECK(!world.debris().empty());
        const RenderFrame frame = buildViewModel(world);
        std::size_t renderedDebris = 0;
        for (const RenderObject &object : frame.objects) {
            if (object.kind != RenderKind::Debris) {
                continue;
            }
            ++renderedDebris;
            CHECK(object.radius > 0.0);
            CHECK(object.brightness > 0.0);
        }
        CHECK(renderedDebris == world.debris().size());
    }

    return gctest::report("core-tidal-stripping");
}
