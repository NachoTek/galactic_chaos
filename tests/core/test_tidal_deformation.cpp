// Ticket #82: visible spaghettification during black hole infall.
//
// A body approaching a black hole stretches toward it and narrows across that
// direction as the tidal pull strengthens. The deformation follows the real
// simulated trajectory — a straight plunge or a curved bound approach — and
// consumption still occurs at the visible event horizon.
#include "core/viewmodel.h"
#include "core/stellar.h"
#include "core/visualscene.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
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
    // Keep the Star intact until it reaches the horizon so this test isolates
    // the visible shape and the capture boundary.
    config.tidalStrippingRate = 0.0;
    return config;
}

World makeSingleHoleWorld(const Vec2 &holePosition, double holeMass,
                          std::uint64_t seed = 820)
{
    World world = World::generate(oneDisplay(), seed, controlledConfig());
    CHECK(!world.galaxies().empty());
    world.galaxies().resize(1);
    Galaxy &galaxy = world.galaxies().front();
    galaxy.stars.clear();
    galaxy.remnants.clear();
    galaxy.center = {100.0, 100.0};
    galaxy.velocity = {};
    galaxy.radius = 2000.0;
    galaxy.central.position = galaxy.center;
    galaxy.central.mass = 1.0e-9;
    galaxy.central.type = CentralMassType::DenseCore;
    world.blackHoles().clear();

    BlackHole hole;
    hole.id = 801;
    hole.mass = holeMass;
    hole.position = holePosition;
    hole.velocity = {};
    hole.originGalaxyId = galaxy.id;
    world.blackHoles().push_back(hole);
    return world;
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

const RenderObject *findObject(const RenderFrame &frame, std::uint64_t id)
{
    for (const RenderObject &object : frame.objects) {
        if (object.id == id) {
            return &object;
        }
    }
    return nullptr;
}

struct ShapeSample {
    std::uint64_t tick = 0;
    Vec2 position;
    double distance = 0.0;
    double stretch = 1.0;
    double narrow = 1.0;
    double angle = 0.0;
};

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

const Event *findEvent(const World &world, EventKind kind)
{
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            return &event;
        }
    }
    return nullptr;
}

// Step until the planted Star crosses the horizon or the guard expires,
// sampling its rendered shape at every pre-crossing tick.
std::vector<ShapeSample> sampleUntilConsumed(World &world, std::uint64_t starId,
                                             const Vec2 &holePosition, int maxTicks)
{
    std::vector<ShapeSample> samples;
    for (int i = 0; i < maxTicks; ++i) {
        if (!hasStar(world, starId)) {
            break;
        }
        const RenderFrame frame = buildViewModel(world);
        const RenderObject *object = findObject(frame, starId);
        if (object != nullptr) {
            ShapeSample sample;
            sample.tick = world.tick();
            sample.position = {object->x, object->y};
            sample.distance = (sample.position - holePosition).length();
            sample.stretch = object->stretch;
            sample.narrow = object->narrow;
            sample.angle = object->stretchAngle;
            samples.push_back(sample);
        }
        world.step();
    }
    return samples;
}

} // namespace

int main()
{
    // --- Direct plunge: straight in, stretching before crossing ------------
    {
        const Vec2 holePosition{960.0, 540.0};
        World world = makeSingleHoleWorld(holePosition, 1000.0, 820);
        plantStar(world, 901, 2.0, {holePosition.x + 20.0, holePosition.y}, {});

        const std::vector<ShapeSample> samples =
            sampleUntilConsumed(world, 901, holePosition, 5000);
        CHECK(world.starsConsumed() == 1);
        CHECK(!hasStar(world, 901));
        CHECK(samples.size() > 10);
        if (samples.size() < 2) {
            return gctest::report("core-tidal-deformation");
        }

        // The pre-crossing frame nearest the horizon shows the strongest
        // stretch, pointing straight at the hole, and the Star is still there.
        const ShapeSample &first = samples.front();
        const ShapeSample &last = samples.back();
        CHECK(last.distance < first.distance);
        CHECK(last.stretch > first.stretch);
        CHECK(last.narrow < first.narrow);
        CHECK(last.stretch > 2.0);
        CHECK(last.narrow < 0.75);

        double previousStretch = 0.0;
        double previousNarrow = 2.0;
        for (const ShapeSample &sample : samples) {
            const Vec2 toHole = (holePosition - sample.position);
            const double distance = std::max(toHole.length(), 1e-12);
            const Vec2 direction = toHole / distance;
            CHECK(sample.stretch >= 1.0);
            CHECK(sample.narrow > 0.0 && sample.narrow <= 1.0);
            if (sample.stretch > 1.0 + 1e-12 || sample.narrow < 1.0 - 1e-12) {
                CHECK_NEAR(std::cos(sample.angle), direction.x, 1e-9);
                CHECK_NEAR(std::sin(sample.angle), direction.y, 1e-9);
            }
            CHECK(sample.stretch + 1e-12 >= previousStretch);
            CHECK(sample.narrow <= previousNarrow + 1e-12);
            previousStretch = sample.stretch;
            previousNarrow = sample.narrow;
            // A direct plunge falls along one radial line.
            CHECK_NEAR(sample.position.y, holePosition.y, 1e-6);
        }

        // Consumption happens on the visible horizon published in Frames.
        const double horizon = blackHoleHorizonRadius(1000.0, world.config());
        const Event *captured = findEvent(world, EventKind::StarConsumed);
        CHECK(captured != nullptr);
        if (captured != nullptr) {
            CHECK(captured->tick == world.tick());
            CHECK_NEAR(captured->radius, horizon, 1e-12);
            CHECK_NEAR((Vec2{captured->x, captured->y} - holePosition).length(),
                       horizon, 1e-6);
            CHECK(last.tick + 1 == captured->tick);
        }
        CHECK(last.distance > horizon);
        const RenderFrame after = buildViewModel(world);
        CHECK(findObject(after, 901) == nullptr);
    }

    // --- Bound approach: curved infall stretches while it spirals in ------
    {
        const Vec2 holePosition{960.0, 540.0};
        World world = makeSingleHoleWorld(holePosition, 1000.0, 821);
        plantStar(world, 901, 2.0, {holePosition.x + 20.0, holePosition.y},
                  {0.0, 1.0});

        const std::vector<ShapeSample> samples =
            sampleUntilConsumed(world, 901, holePosition, 5000);
        CHECK(world.starsConsumed() == 1);
        CHECK(!hasStar(world, 901));
        CHECK(samples.size() > 10);
        if (samples.size() < 2) {
            return gctest::report("core-tidal-deformation");
        }

        // The bound pass sweeps around the hole rather than falling along one
        // line, while every deformation axis tracks the actual position.
        const double startAngle = std::atan2(samples.front().position.y - holePosition.y,
                                             samples.front().position.x - holePosition.x);
        double maxSweep = 0.0;
        double previousStretch = 0.0;
        double previousNarrow = 2.0;
        double strongest = 0.0;
        for (const ShapeSample &sample : samples) {
            double angle = std::atan2(sample.position.y - holePosition.y,
                                      sample.position.x - holePosition.x) - startAngle;
            while (angle > 3.14159265358979323846)
                angle -= 2.0 * 3.14159265358979323846;
            while (angle < -3.14159265358979323846)
                angle += 2.0 * 3.14159265358979323846;
            maxSweep = std::max(maxSweep, std::fabs(angle));
            strongest = std::max(strongest, sample.stretch);
            if (sample.stretch > 1.0 + 1e-12 || sample.narrow < 1.0 - 1e-12) {
                const Vec2 direction =
                    (holePosition - sample.position) / std::max(sample.distance, 1e-12);
                CHECK_NEAR(std::cos(sample.angle), direction.x, 1e-9);
                CHECK_NEAR(std::sin(sample.angle), direction.y, 1e-9);
            }
            CHECK(sample.stretch + 1e-12 >= previousStretch);
            CHECK(sample.narrow <= previousNarrow + 1e-12);
            previousStretch = sample.stretch;
            previousNarrow = sample.narrow;
        }
        CHECK(maxSweep > 0.5);
        CHECK(samples.back().stretch > 2.0);
        CHECK(samples.back().narrow < 0.75);
        CHECK_NEAR(samples.back().stretch, strongest, 0.0);
        const double horizon = blackHoleHorizonRadius(1000.0, world.config());
        const Event *captured = findEvent(world, EventKind::StarConsumed);
        CHECK(captured != nullptr);
        if (captured != nullptr) {
            CHECK_NEAR(captured->radius, horizon, 1e-12);
            CHECK_NEAR((Vec2{captured->x, captured->y} - holePosition).length(),
                       horizon, 1e-6);
        }
    }

    // --- Near miss: stretched pass, then survivor returns to round --------
    {
        const Vec2 holePosition{960.0, 540.0};
        World world = makeSingleHoleWorld(holePosition, 1000.0, 822);
        plantStar(world, 901, 2.0, holePosition, {});
        BlackHole &hole = world.blackHoles().front();
        hole.position = {940.0, 542.0};
        hole.velocity = {120.0, 0.0};

        double maxStretch = 1.0;
        double minNarrow = 1.0;
        for (int i = 0; i < 120; ++i) {
            world.step();
            const RenderFrame frame = buildViewModel(world);
            const RenderObject *object = findObject(frame, 901);
            CHECK(object != nullptr);
            if (object == nullptr) {
                break;
            }
            maxStretch = std::max(maxStretch, object->stretch);
            minNarrow = std::min(minNarrow, object->narrow);
            if (object->stretch > 1.0 + 1e-12 || object->narrow < 1.0 - 1e-12) {
                const Vec2 direction = (hole.position - Vec2{object->x, object->y})
                    / std::max((hole.position - Vec2{object->x, object->y}).length(), 1e-12);
                CHECK_NEAR(std::cos(object->stretchAngle), direction.x, 1e-9);
                CHECK_NEAR(std::sin(object->stretchAngle), direction.y, 1e-9);
            }
        }
        CHECK(maxStretch > 1.5);
        CHECK(minNarrow < 0.85);
        CHECK(hasStar(world, 901));
        CHECK(world.starsConsumed() == 0);
        CHECK(world.tidalDisruptionCount() == 0);
        CHECK(world.starMergers() == 0);
        CHECK(world.debris().empty());
        const RenderFrame settled = buildViewModel(world);
        const RenderObject *object = findObject(settled, 901);
        CHECK(object != nullptr);
        if (object != nullptr) {
            CHECK_NEAR(object->stretch, 1.0, 1e-12);
            CHECK_NEAR(object->narrow, 1.0, 1e-12);
        }
    }

    // --- Dense core: stretches toward a passing hole outside the horizon ---
    {
        const Vec2 holePosition{960.0, 540.0};
        World world = makeSingleHoleWorld(holePosition, 1000.0, 823);
        Galaxy &galaxy = world.galaxies().front();
        galaxy.stars.clear();
        galaxy.center = {961.5, 540.0};
        galaxy.central.position = galaxy.center;
        galaxy.central.mass = 3000.0;
        galaxy.central.type = CentralMassType::DenseCore;
        const std::uint64_t coreId = galaxy.central.id;

        const RenderFrame frame = buildViewModel(world);
        const RenderObject *core = findObject(frame, coreId);
        CHECK(core != nullptr);
        if (core != nullptr) {
            CHECK(core->kind == RenderKind::CentralMass);
            CHECK(core->stretch > 1.5);
            CHECK(core->narrow < 0.95);
            CHECK_NEAR(std::cos(core->stretchAngle), -1.0, 1e-9);
            CHECK_NEAR(std::sin(core->stretchAngle), 0.0, 1e-9);
        }
        CHECK(world.denseCoresConsumed() == 0);
        CHECK(world.galaxies().front().central.type == CentralMassType::DenseCore);
    }

    // --- Debris: stripped pieces stretch inward along their stream --------
    {
        WorldConfig config = controlledConfig();
        config.tidalStrippingRate = 1.0;
        World world = World::generate(oneDisplay(), 824, config);
        world.galaxies().resize(1);
        Galaxy &galaxy = world.galaxies().front();
        galaxy.stars.clear();
        galaxy.remnants.clear();
        galaxy.center = {100.0, 100.0};
        galaxy.velocity = {};
        galaxy.radius = 2000.0;
        galaxy.central.position = galaxy.center;
        galaxy.central.mass = 1.0e-9;
        galaxy.central.type = CentralMassType::DenseCore;
        world.blackHoles().clear();
        const Vec2 starPosition{960.0, 540.0};
        plantStar(world, 901, 2.0, starPosition, {});
        constexpr double coolingSince = 3500.0; // The luminous lifespan at two solar masses.
        galaxy.stars.front().age = coolingSince + 1.0;
        CHECK(stellarProperties(galaxy.stars.front()).stellarClass == StellarClass::WhiteDwarf);
        BlackHole hole;
        hole.id = 801;
        hole.mass = 1000.0;
        hole.position = {starPosition.x - 20.0, starPosition.y + 2.0};
        hole.velocity = {120.0, 0.0};
        hole.originGalaxyId = galaxy.id;
        world.blackHoles().push_back(hole);

        int guard = 0;
        while (world.debris().empty() && guard++ < 300) {
            world.step();
        }
        CHECK(!world.debris().empty());
        if (!world.debris().empty()) {
            CHECK(galaxy.stars.size() == 1);
            if (!galaxy.stars.empty()) {
                const Star &survivor = galaxy.stars.front();
                CHECK(survivor.mass < 2.0);
                const StellarProperties remnant = stellarProperties(survivor);
                CHECK(remnant.stellarClass == StellarClass::WhiteDwarf);
                CHECK(remnant.stage == StellarStage::Cooling);
                CHECK_NEAR(remnant.temperature,
                           5200.0 + 20800.0 / (1.0 + (survivor.age - coolingSince) / 1200.0), 1e-9);
            }
            const RenderFrame frame = buildViewModel(world);
            const Vec2 holeNow = world.blackHoles().front().position;
            bool sawDeformedDebris = false;
            for (const RenderObject &object : frame.objects) {
                if (object.kind != RenderKind::Debris) {
                    continue;
                }
                if (object.stretch > 1.0 + 1e-12 || object.narrow < 1.0 - 1e-12) {
                    sawDeformedDebris = true;
                    CHECK(object.stretch > 1.0);
                    CHECK(object.narrow < 1.0);
                    const Vec2 direction = holeNow - Vec2{object.x, object.y};
                    const double distance = std::max(direction.length(), 1e-12);
                    CHECK_NEAR(std::cos(object.stretchAngle), direction.x / distance, 1e-9);
                    CHECK_NEAR(std::sin(object.stretchAngle), direction.y / distance, 1e-9);
                }
            }
            CHECK(sawDeformedDebris);
        }
    }

    // --- Seeded Survey replay reference at production density ---------------
    // Seed 24301, 1920x1080, density 1200. Star 30420 is stripped at tick
    // 7905 and disrupted at tick 7911 by central hole 2; its pre-crossing
    // Frames show monotonically stronger stretch and narrowing (ticks
    // 7900 -> 7908 -> 7910), then live debris at tick 7911. The normal-density
    // scene keeps deformation to a small fraction of the ~40k objects.
    {
        constexpr std::uint64_t kSeed = 24301;
        constexpr int kDensity = kDefaultVisualDensity;
        const WorldGeometry geometry = WorldGeometry::rectangle(1920, 1080);
        World world = makeVisualWorld(geometry, kSeed, kDensity, VisualScene::Survey);

        struct Snapshot {
            std::uint64_t tick = 0;
            Vec2 star;
            Vec2 hole;
            double distance = 0.0;
            double stretch = 1.0;
            double narrow = 1.0;
            double angle = 0.0;
        };
        const auto sampleStar = [](const World &current, std::uint64_t starId,
                                   std::uint64_t holeId) {
            Snapshot snapshot;
            snapshot.tick = current.tick();
            const auto frame = buildViewModel(current);
            for (const RenderObject &object : frame.objects) {
                if (object.id == starId) {
                    snapshot.star = {object.x, object.y};
                    snapshot.stretch = object.stretch;
                    snapshot.narrow = object.narrow;
                    snapshot.angle = object.stretchAngle;
                } else if (object.id == holeId) {
                    snapshot.hole = {object.x, object.y};
                }
            }
            snapshot.distance = (snapshot.hole - snapshot.star).length();
            return snapshot;
        };

        Snapshot approach;
        Snapshot mid;
        Snapshot strongest;
        while (world.tick() < 7900) {
            world.step();
        }
        approach = sampleStar(world, 30420, 2);
        while (world.tick() < 7908) {
            world.step();
        }
        mid = sampleStar(world, 30420, 2);
        while (world.tick() < 7910) {
            world.step();
        }
        strongest = sampleStar(world, 30420, 2);

        CHECK(approach.stretch > 2.0);
        CHECK(mid.stretch > approach.stretch);
        CHECK(strongest.stretch > mid.stretch);
        CHECK(strongest.stretch > 3.0);
        CHECK(strongest.narrow < 0.5);
        CHECK(mid.narrow < approach.narrow);
        CHECK(strongest.narrow < mid.narrow);
        CHECK(approach.distance > mid.distance);
        CHECK(mid.distance > strongest.distance);
        for (const Snapshot *sample : {&approach, &mid, &strongest}) {
            const Vec2 direction = (sample->hole - sample->star) / sample->distance;
            CHECK_NEAR(std::cos(sample->angle), direction.x, 1e-9);
            CHECK_NEAR(std::sin(sample->angle), direction.y, 1e-9);
        }
        const RenderFrame denseFrame = buildViewModel(world);
        std::size_t deformedCount = 0;
        for (const RenderObject &object : denseFrame.objects) {
            if (object.stretch > 1.0 + 1e-12 || object.narrow < 1.0 - 1e-12) {
                ++deformedCount;
            }
        }
        CHECK(deformedCount > 0);
        CHECK(deformedCount < denseFrame.objects.size() / 10);

        world.step();
        CHECK(world.tick() == 7911);
        CHECK(world.tidalDisruptionCount() > 0);
        CHECK(!world.debris().empty());
        const RenderFrame disruptedFrame = buildViewModel(world);
        CHECK(findObject(disruptedFrame, 30420) == nullptr);
        const RenderObject *hole = findObject(disruptedFrame, 2);
        CHECK(hole != nullptr);
        const Vec2 holePosition = hole ? Vec2{hole->x, hole->y} : Vec2{};
        bool sawStreamingDebris = false;
        for (const RenderObject &object : disruptedFrame.objects) {
            if (object.kind != RenderKind::Debris) {
                continue;
            }
            CHECK(object.radius > 0.0);
            CHECK(object.stretch >= 1.0);
            if (object.stretch > 1.0 + 1e-12 || object.narrow < 1.0 - 1e-12) {
                sawStreamingDebris = true;
                const Vec2 direction = holePosition - Vec2{object.x, object.y};
                const double distance = std::max(direction.length(), 1e-12);
                CHECK_NEAR(std::cos(object.stretchAngle), direction.x / distance, 1e-9);
                CHECK_NEAR(std::sin(object.stretchAngle), direction.y / distance, 1e-9);
            }
        }
        CHECK(sawStreamingDebris);
    }

    return gctest::report("core-tidal-deformation");
}
