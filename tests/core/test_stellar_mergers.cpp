// Ticket #77: bound Stars merge on contact and build mass through mergers.
//
// These tests exercise the public World simulation and its published Frames
// and event stream. Controlled stars are injected into generated Galaxies with
// dust formation and unrelated dynamics disabled.
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "core/world.h"
#include "scripted_scene_fixture.h"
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

const Event *firstKind(const World &world, EventKind kind)
{
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            return &event;
        }
    }
    return nullptr;
}

bool hasStarId(const World &world, std::uint64_t id)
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

bool hasStarIdIn(const Galaxy &galaxy, std::uint64_t id)
{
    for (const Star &star : galaxy.stars) {
        if (star.id == id) {
            return true;
        }
    }
    return false;
}

const Star *findStarById(const World &world, std::uint64_t id)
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

const Galaxy *galaxyContaining(const World &world, std::uint64_t starId)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        if (hasStarIdIn(galaxy, starId)) {
            return &galaxy;
        }
    }
    return nullptr;
}

std::size_t starCount(const World &world)
{
    return static_cast<std::size_t>(world.starCount());
}

double totalMatterMass(const World &world)
{
    double mass = 0.0;
    for (const Galaxy &galaxy : world.galaxies()) {
        mass += galaxy.central.mass;
        for (const Star &star : galaxy.stars) {
            mass += star.mass;
        }
    }
    for (const BlackHole &hole : world.blackHoles()) {
        mass += hole.mass;
    }
    return mass;
}

bool sameEventSequence(const std::vector<Event> &a, const std::vector<Event> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].kind != b[i].kind || a[i].tick != b[i].tick
            || a[i].objectId != b[i].objectId) {
            return false;
        }
        if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].mass != b[i].mass
            || a[i].radius != b[i].radius) {
            return false;
        }
    }
    return true;
}

WorldConfig isolatedConfig()
{
    WorldConfig config;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.enableGalaxyDynamics = false;
    config.enableBlackHoles = true;
    config.enableStarMergers = true;
    config.blackHoleStarMassThreshold = 18.0;
    config.blackHoleSeedMassFactor = 0.5;
    config.blackHoleInitialDriftSpeed = 0.0;
    config.blackHoleGalaxyPull = 0.0;
    config.blackHoleGalaxySwallowFactor = 0.0;
    config.blackHoleHorizonScale = 0.0;
    config.blackHoleIdleSeconds = 1.0e9;
    config.blackHoleDissipateIdleSeconds = 1.0e9;
    config.massiveStarMassThreshold = 8.0;
    config.massiveStarLifespan = 1.0e9;
    config.supernovaBlastRadiusFactor = 0.0;
    config.supernovaImpulse = 0.0;
    return config;
}

World isolatedWorld(const WorldConfig &config)
{
    World world = World::generate(oneDisplay(), 777, config);
    for (Galaxy &galaxy : world.galaxies()) {
        galaxy.stars.clear();
        galaxy.remnants.clear();
        galaxy.velocity = {};
        galaxy.center = galaxy.central.position;
    }
    return world;
}

Star makeStar(std::uint64_t id, double mass, const Vec2 &position, const Vec2 &velocity = {})
{
    Star star;
    star.id = id;
    star.mass = mass;
    star.position = position;
    star.velocity = velocity;
    star.age = 1.0;
    star.lifeExpectancy = 1.0e9;
    return star;
}

void placeGalaxy(World &world, std::size_t index, const Vec2 &center)
{
    Galaxy &galaxy = world.galaxies()[index];
    galaxy.center = center;
    galaxy.central.position = center;
}

const Event *firstStarMerged(const World &world)
{
    return firstKind(world, EventKind::StarMerged);
}

} // namespace

int main()
{
    // --- Below, at and above the stellar collapse threshold ---------------
    {
        struct Case {
            double massA;
            double massB;
            bool collapses;
        };
        const Case cases[] = {
            {6.0, 11.9, false}, // combined 17.9: heavier Star
            {6.0, 12.0, true},  // combined 18.0: at threshold
            {6.0, 12.1, true},  // combined 18.1: above threshold
        };
        std::uint64_t nextId = 910001;
        for (const Case &test : cases) {
            const WorldConfig config = isolatedConfig();
            World world = isolatedWorld(config);
            const Vec2 origin = world.galaxies()[0].center;
            const double offset = 1.0;
            const Vec2 pointA = origin;
            const Vec2 pointB = origin + Vec2{offset, 0.0};
            const std::uint64_t idA = nextId++;
            const std::uint64_t idB = nextId++;
            world.galaxies()[0].stars.push_back(makeStar(idA, test.massA, pointA));
            world.galaxies()[0].stars.push_back(makeStar(idB, test.massB, pointB));

            world.step();

            const double combined = test.massA + test.massB;
            const Vec2 com = pointA + (pointB - pointA) * (test.massB / combined);
            CHECK(world.starMergers() == 1);
            CHECK(countKind(world, EventKind::StarMerged) == 1);
            const Event *merged = firstStarMerged(world);
            CHECK(merged != nullptr);
            if (merged != nullptr) {
                CHECK_NEAR(merged->mass, combined, 1e-9);
                CHECK_NEAR(merged->x, com.x, 0.05);
                CHECK_NEAR(merged->y, com.y, 0.05);
                CHECK(merged->tick == world.tick());
            }

            if (test.collapses) {
                CHECK(world.blackHoleCount() == 1);
                CHECK(world.blackHolesFormed() == 1);
                CHECK(!hasStarId(world, idA));
                CHECK(!hasStarId(world, idB));
                const BlackHole &hole = world.blackHoles().front();
                CHECK_NEAR(hole.mass, combined, 1e-9);
                CHECK_NEAR(hole.position.x, com.x, 0.05);
                CHECK_NEAR(hole.position.y, com.y, 0.05);
                CHECK(countKind(world, EventKind::BlackHoleFormed) == 1);
                const Event *formed = firstKind(world, EventKind::BlackHoleFormed);
                CHECK(formed != nullptr);
                if (formed != nullptr) {
                    CHECK_NEAR(formed->mass, combined, 1e-9);
                    CHECK_NEAR(formed->x, com.x, 0.05);
                    CHECK_NEAR(formed->y, com.y, 0.05);
                    CHECK(formed->tick == world.tick());
                }
                // No Star product remains from either progenitor.
                CHECK(starCount(world) == 0);
            } else {
                CHECK(world.blackHoleCount() == 0);
                CHECK(world.blackHolesFormed() == 0);
                CHECK(countKind(world, EventKind::BlackHoleFormed) == 0);
                CHECK(starCount(world) == 1);
                const Star *product = nullptr;
                for (const Star &star : world.galaxies()[0].stars) {
                    product = &star;
                }
                CHECK(product != nullptr);
                if (product != nullptr) {
                    CHECK_NEAR(product->mass, combined, 1e-9);
                    CHECK_NEAR(product->position.x, com.x, 0.05);
                    CHECK_NEAR(product->position.y, com.y, 0.05);
                    CHECK(!product->supernovaEmitted);
                }
            }
        }
    }

    // --- A near pass that never touches and an unbound contact do not merge -
    {
        const WorldConfig config = isolatedConfig();
        {
            World world = isolatedWorld(config);
            const Vec2 origin = world.galaxies()[0].center;
            world.galaxies()[0].stars.push_back(
                makeStar(910101, 9.5, origin + Vec2{-8.0, 0.0}, Vec2{200.0, 0.0}));
            world.galaxies()[0].stars.push_back(
                makeStar(910102, 9.5, origin + Vec2{0.0, 5.0}));
            for (int i = 0; i < 12; ++i) {
                world.step();
            }
            CHECK(world.starMergers() == 0);
            CHECK(world.blackHoleCount() == 0);
            CHECK(countKind(world, EventKind::StarMerged) == 0);
            CHECK(hasStarId(world, 910101));
            CHECK(hasStarId(world, 910102));
        }
        {
            World world = isolatedWorld(config);
            const Vec2 origin = world.galaxies()[0].center;
            world.galaxies()[0].stars.push_back(
                makeStar(910103, 9.5, origin, Vec2{30.0, 0.0}));
            world.galaxies()[0].stars.push_back(
                makeStar(910104, 9.5, origin + Vec2{0.5, 0.0}, Vec2{-30.0, 0.0}));
            world.step();
            CHECK(world.starMergers() == 0);
            CHECK(world.blackHoleCount() == 0);
            CHECK(countKind(world, EventKind::StarMerged) == 0);
            CHECK(hasStarId(world, 910103));
            CHECK(hasStarId(world, 910104));
        }
    }

    // --- A surviving Star inherits mass-weighted lifetime progress --------
    {
        WorldConfig config = isolatedConfig();
        config.massiveStarMassThreshold = 5.0;
        config.massiveStarLifespan = 100.0;
        config.blackHoleStarMassThreshold = 20.0;
        World world = isolatedWorld(config);
        const Vec2 origin = world.galaxies()[0].center;
        Star a = makeStar(910201, 5.0, origin);
        a.age = 20.0;
        a.lifeExpectancy = 100.0; // 20% spent
        Star b = makeStar(910202, 10.0, origin + Vec2{0.5, 0.0});
        b.age = 40.0;
        b.lifeExpectancy = 50.0; // 80% spent
        world.galaxies()[0].stars.push_back(a);
        world.galaxies()[0].stars.push_back(b);

        world.step();

        CHECK(world.starMergers() == 1);
        CHECK(world.blackHoleCount() == 0);
        CHECK(starCount(world) == 1);
        const Star *product = nullptr;
        for (const Star &star : world.galaxies()[0].stars) {
            product = &star;
        }
        CHECK(product != nullptr);
        if (product != nullptr) {
            const double combined = 15.0;
            const double expectedProgress = (5.0 * 0.2 + 10.0 * 0.8) / combined;
            const double expectedLifespan = 100.0 * 5.0 / combined;
            CHECK_NEAR(product->mass, combined, 1e-9);
            CHECK_NEAR(product->lifeExpectancy, expectedLifespan, 1e-9);
            CHECK_NEAR(product->age / product->lifeExpectancy, expectedProgress, 1e-3);
            CHECK(product->age < product->lifeExpectancy);
        }
    }

    // --- Successive subthreshold mergers build mass until collapse --------
    {
        const WorldConfig config = isolatedConfig();
        World world = isolatedWorld(config);
        const Vec2 origin = world.galaxies()[0].center;
        world.galaxies()[0].stars.push_back(makeStar(910301, 6.0, origin));
        world.galaxies()[0].stars.push_back(makeStar(910302, 6.0, origin + Vec2{0.4, 0.0}));
        world.galaxies()[0].stars.push_back(makeStar(910303, 6.0, origin + Vec2{0.2, 0.2}));

        world.step();
        CHECK(world.blackHoleCount() == 0);
        CHECK(starCount(world) == 2);
        CHECK(world.starMergers() == 1);

        world.step();
        CHECK(world.blackHoleCount() == 1);
        CHECK(starCount(world) == 0);
        CHECK(world.starMergers() == 2);
        CHECK_NEAR(world.blackHoles().front().mass, 18.0, 1e-9);
        CHECK(countKind(world, EventKind::StarMerged) == 2);
    }

    // --- Cross-Galaxy survivor joins the more strongly bound Galaxy -------
    {
        const WorldConfig config = isolatedConfig();
        World world = isolatedWorld(config);
        CHECK(world.galaxies().size() >= 2);
        placeGalaxy(world, 0, Vec2{200.0, 200.0});
        placeGalaxy(world, 1, Vec2{1200.0, 500.0});
        world.galaxies()[1].central.mass = 2000.0;
        world.galaxies()[0].central.mass = 2000.0;
        const Vec2 nearB = world.galaxies()[1].center + Vec2{0.0, 40.0};
        // The heavier progenitor belongs to Galaxy 0, but the pair merges near
        // Galaxy 1, where its COM is far more strongly bound.
        world.galaxies()[0].stars.push_back(makeStar(910401, 5.0, nearB));
        world.galaxies()[1].stars.push_back(makeStar(910402, 3.0, nearB + Vec2{0.4, 0.0}));

        world.step();

        CHECK(world.starMergers() == 1);
        CHECK(world.blackHoleCount() == 0);
        const Star *product = nullptr;
        for (const Star &star : world.galaxies()[1].stars) {
            product = &star;
        }
        CHECK(product != nullptr);
        CHECK(!hasStarIdIn(world.galaxies()[0], 910401));
        CHECK(!hasStarIdIn(world.galaxies()[0], 910402));
        if (product != nullptr) {
            CHECK_NEAR(product->mass, 8.0, 1e-9);
            CHECK(!product->flung);
            CHECK(galaxyContaining(world, product->id) == &world.galaxies()[1]);
            CHECK_NEAR(product->position.x, nearB.x + 0.4 * 3.0 / 8.0, 0.01);
            CHECK_NEAR(product->position.y, nearB.y, 0.01);
        }
    }

    // --- Cross-Galaxy product bound to neither flies away as ejected ------
    {
        const WorldConfig config = isolatedConfig();
        World world = isolatedWorld(config);
        placeGalaxy(world, 0, Vec2{200.0, 200.0});
        placeGalaxy(world, 1, Vec2{1200.0, 500.0});
        const Vec2 nearA = world.galaxies()[0].center;
        const Vec2 fast{1000.0, 0.0};
        world.galaxies()[0].stars.push_back(makeStar(910501, 5.0, nearA, fast));
        world.galaxies()[1].stars.push_back(
            makeStar(910502, 3.0, nearA + Vec2{0.4, 0.0}, fast));

        world.step();

        CHECK(world.starMergers() == 1);
        CHECK(world.blackHoleCount() == 0);
        const Star *product = findStarById(world, 910501);
        CHECK(product != nullptr);
        if (product != nullptr) {
            CHECK_NEAR(product->mass, 8.0, 1e-9);
            CHECK(product->flung);
            CHECK(hasStarIdIn(world.galaxies()[0], 910501));
            CHECK(!hasStarIdIn(world.galaxies()[1], 910501));
            CHECK(countKind(world, EventKind::StarFlung) >= 1);
        }
    }

    // --- 63 roaming holes: one birth succeeds, the next is left intact ----
    {
        const WorldConfig config = isolatedConfig();
        World world = isolatedWorld(config);
        CHECK(world.galaxies().size() >= 2);
        placeGalaxy(world, 0, Vec2{200.0, 200.0});
        placeGalaxy(world, 1, Vec2{1200.0, 500.0});

        // 63 individual supernovae form 63 roaming holes during stepSwarms.
        for (std::uint64_t i = 0; i < 63; ++i) {
            Star dying = makeStar(900001 + i, 20.0, world.galaxies()[0].center);
            dying.age = 1.0;
            dying.lifeExpectancy = 1.0;
            world.galaxies()[0].stars.push_back(dying);
        }

        const Vec2 base = world.galaxies()[1].center;
        // Pair 1 (lower ids): eligible, becomes the 64th hole.
        world.galaxies()[1].stars.push_back(makeStar(900101, 9.0, base));
        world.galaxies()[1].stars.push_back(makeStar(900102, 9.0, base + Vec2{0.4, 0.0}));
        // Pair 2: eligible, but the roaming cap is now full.
        world.galaxies()[1].stars.push_back(makeStar(900103, 9.0, base + Vec2{10.0, 0.0}));
        world.galaxies()[1].stars.push_back(
            makeStar(900104, 9.0, base + Vec2{10.4, 0.0}));
        // Pair 3: subthreshold, still becomes a heavier Star at the cap.
        world.galaxies()[1].stars.push_back(makeStar(900105, 3.0, base + Vec2{20.0, 0.0}));
        world.galaxies()[1].stars.push_back(
            makeStar(900106, 3.0, base + Vec2{20.4, 0.0}));

        world.step();

        CHECK(world.blackHoleCount() == 64);
        CHECK(world.blackHolesFormed() == 64);
        CHECK(world.starMergers() == 2);
        CHECK(countKind(world, EventKind::StarMerged) == 2);
        CHECK(countKind(world, EventKind::BlackHoleFormed) == 64);
        CHECK(!hasStarId(world, 900101));
        CHECK(!hasStarId(world, 900102));
        // Blocked pair remains intact.
        CHECK(hasStarId(world, 900103));
        CHECK(hasStarId(world, 900104));
        const Star *blockedA = findStarById(world, 900103);
        const Star *blockedB = findStarById(world, 900104);
        CHECK(blockedA != nullptr && blockedB != nullptr);
        if (blockedA != nullptr && blockedB != nullptr) {
            CHECK_NEAR(blockedA->mass, 9.0, 1e-9);
            CHECK_NEAR(blockedB->mass, 9.0, 1e-9);
        }
        // Subthreshold pair produced one heavier Star.
        CHECK(starCount(world) == 3);
        const Star *product = findStarById(world, 900105);
        if (product == nullptr) {
            product = findStarById(world, 900106);
        }
        CHECK(product != nullptr);
        if (product != nullptr) {
            CHECK_NEAR(product->mass, 6.0, 1e-9);
        }
    }

    // --- An individual Star keeps the end-of-life supernova rule -----------
    {
        const WorldConfig config = isolatedConfig();
        World world = isolatedWorld(config);
        const Vec2 origin = world.galaxies()[0].center;
        Star dying = makeStar(910601, 20.0, origin);
        dying.age = 1.0;
        dying.lifeExpectancy = 1.0;
        world.galaxies()[0].stars.push_back(dying);

        world.step();

        CHECK(countKind(world, EventKind::StarSupernova) == 1);
        CHECK(countKind(world, EventKind::SupernovaDustCloud) == 1);
        CHECK(countKind(world, EventKind::StarMerged) == 0);
        CHECK(world.blackHoleCount() == 1);
        CHECK_NEAR(world.blackHoles().front().mass, 20.0 * config.blackHoleSeedMassFactor, 1e-9);
        const Event *formed = firstKind(world, EventKind::BlackHoleFormed);
        CHECK(formed != nullptr);
        if (formed != nullptr) {
            CHECK_NEAR(formed->mass, 20.0 * config.blackHoleSeedMassFactor, 1e-9);
        }
        CHECK(world.remnantCount() == 1);
    }

    // --- Controlled demos suppress new black-hole births; Survey shows them -
    {
        const Vec2 originOffset{0.0, 0.0};
        const gc_fixture::ScriptedScene demos[] = {
            gc_fixture::ScriptedScene::Passage,
            gc_fixture::ScriptedScene::Merger,
            gc_fixture::ScriptedScene::Starburst,
            gc_fixture::ScriptedScene::StarburstPoor,
        };
        for (gc_fixture::ScriptedScene scene : demos) {
            World world = gc_fixture::makeScriptedWorld(oneDisplay(), 4242, 2, scene);
            Galaxy &galaxy = world.galaxies().front();
            galaxy.stars.clear();
            galaxy.velocity = {};
            galaxy.central.type = CentralMassType::BlackHole;
            const Vec2 origin = galaxy.center + originOffset;
            world.galaxies()[0].stars.push_back(makeStar(920001, 9.5, origin));
            world.galaxies()[0].stars.push_back(
                makeStar(920002, 9.5, origin + Vec2{0.5, 0.0}));
            // Match the swarm's physical world frame for the injected pair.
            for (Star &star : world.galaxies()[0].stars) {
                star.velocity = world.galaxies()[0].velocity;
                star.age = 1.0;
                star.lifeExpectancy = 1.0e9;
            }
            world.step();
            CHECK(countKind(world, EventKind::StarMerged) == 0);
            CHECK(world.blackHoleCount() == 0);
            CHECK(hasStarId(world, 920001));
            CHECK(hasStarId(world, 920002));
            // A central black hole present at the start remains visible.
            CHECK(world.galaxies().front().central.type == CentralMassType::BlackHole);
            const RenderFrame controlledFrame = buildViewModel(world);
            bool seededCentralHole = false;
            for (const RenderObject &object : controlledFrame.objects) {
                if (object.kind == RenderKind::BlackHole
                    && object.id == world.galaxies().front().central.id) {
                    seededCentralHole = true;
                }
            }
            CHECK(seededCentralHole);
        }

        World survey = makeVisualWorld(oneDisplay(), 4242, 2, VisualScene::Survey);
        Galaxy &galaxy = survey.galaxies().front();
        galaxy.stars.clear();
        galaxy.velocity = {};
        // Keep the new roaming hole clear of the seeded central black hole's
        // horizon so this case still observes the #77 formation product (#80
        // would otherwise immediately coalesce them).
        const Vec2 origin = galaxy.center + Vec2{30.0, 0.0};
        survey.galaxies()[0].stars.push_back(makeStar(920101, 9.5, origin));
        survey.galaxies()[0].stars.push_back(
            makeStar(920102, 9.5, origin + Vec2{0.5, 0.0}));
        for (Star &star : survey.galaxies()[0].stars) {
            star.velocity = {};
            star.age = 1.0;
            star.lifeExpectancy = 1.0e9;
        }
        survey.step();
        CHECK(survey.starMergers() == 1);
        CHECK(survey.blackHoleCount() == 1);
        CHECK_NEAR(survey.blackHoles().front().mass, 19.0, 1e-9);
        CHECK(countKind(survey, EventKind::StarMerged) == 1);
        const RenderFrame frame = buildViewModel(survey);
        bool renderedHole = false;
        for (const RenderObject &object : frame.objects) {
            if (object.kind == RenderKind::BlackHole
                && object.id == survey.blackHoles().front().id) {
                renderedHole = true;
                CHECK(object.radius > 0.0);
            }
        }
        CHECK(renderedHole);
    }

    // --- Dense Survey stays calibrated: no opening flood of mergers --------
    for (int density : {int(kNativeStarDensity), kDefaultVisualDensity}) {
        World dense = makeVisualWorld(oneDisplay(), 24301, density, VisualScene::Survey);
        CHECK(dense.starCount() > 0);
        for (int i = 0; i < 120; ++i) {
            dense.step();
        }
        CHECK(dense.tick() == 120);
        // Horizon consumption is #78; stellar contact mergers stay rare here.
        CHECK(dense.starMergers() <= 5);
        CHECK(countKind(dense, EventKind::StarMerged) <= 5);
        CHECK(dense.blackHoleCount() <= dense.config().maxBlackHoles);
    }

    // --- Seeded run: deterministic events, mass and frame replay -----------
    {
        const WorldConfig config = isolatedConfig();
        World initial = isolatedWorld(config);
        CHECK(initial.galaxies().size() >= 2);
        placeGalaxy(initial, 0, Vec2{200.0, 200.0});
        placeGalaxy(initial, 1, Vec2{1200.0, 500.0});
        const Vec2 a = initial.galaxies()[0].center;
        const Vec2 b = initial.galaxies()[1].center;
        initial.galaxies()[0].stars.push_back(makeStar(930001, 9.0, a));
        initial.galaxies()[0].stars.push_back(makeStar(930002, 9.0, a + Vec2{0.4, 0.0}));
        initial.galaxies()[1].stars.push_back(makeStar(930003, 4.0, b));
        initial.galaxies()[1].stars.push_back(makeStar(930004, 4.0, b + Vec2{0.4, 0.0}));

        World one = initial;
        World two = initial;
        const double massBefore = totalMatterMass(initial);
        for (int i = 0; i < 6; ++i) {
            one.step();
            two.step();
        }
        CHECK(one.stateDigest() == two.stateDigest());
        CHECK(sameEventSequence(one.events(), two.events()));
        CHECK(one.starMergers() == 2);
        CHECK(one.blackHoleCount() == 1);
        CHECK(starCount(one) == 1);
        CHECK_NEAR(totalMatterMass(one), massBefore, 1e-7);
        const RenderFrame firstFrame = buildViewModel(one);
        const RenderFrame secondFrame = buildViewModel(two);
        CHECK(firstFrame.objects.size() == secondFrame.objects.size());
        for (std::size_t i = 0; i < firstFrame.objects.size()
             && i < secondFrame.objects.size(); ++i) {
            const RenderObject &lhs = firstFrame.objects[i];
            const RenderObject &rhs = secondFrame.objects[i];
            CHECK(lhs.kind == rhs.kind && lhs.id == rhs.id);
            CHECK(lhs.x == rhs.x && lhs.y == rhs.y && lhs.radius == rhs.radius);
        }
    }

    return gctest::report("core-stellar-mergers");
}
