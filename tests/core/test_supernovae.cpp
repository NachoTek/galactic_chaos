// Ticket #7: supernovae as real state transitions with stellar evolution.
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "core/world.h"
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

std::map<std::uint64_t, double> starMasses(const World &world)
{
    std::map<std::uint64_t, double> masses;
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            masses[star.id] = star.mass;
        }
    }
    return masses;
}

std::map<std::uint64_t, double> starLifetimes(const World &world)
{
    std::map<std::uint64_t, double> lifetimes;
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            lifetimes[star.id] = star.lifeExpectancy;
        }
    }
    return lifetimes;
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
        if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].mass != b[i].mass || a[i].radius != b[i].radius) {
            return false;
        }
    }
    return true;
}

// Specific orbital energy around the nearest central mass. < 0 is bound.
double orbitalEnergy(const World &world, const Vec2 &position, const Vec2 &velocity)
{
    const Galaxy *nearest = nullptr;
    double best = 1e300;
    for (const Galaxy &galaxy : world.galaxies()) {
        const double d = (galaxy.center - position).lengthSquared();
        if (d < best) {
            best = d;
            nearest = &galaxy;
        }
    }
    if (!nearest) {
        return 0.0;
    }
    const double r = std::max((position - nearest->center).length(), 1e-9);
    return 0.5 * velocity.lengthSquared() - kGravitationalConstant * nearest->central.mass / r;
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();

    // A nearer Star reacts first, even when it belongs to a different Galaxy.
    // A Star beyond the largest radius keeps its original velocity.
    {
        WorldConfig config;
        config.visualPrototype = false;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        World world = World::generate(topology, 39, config);
        for (Galaxy &galaxy : world.galaxies()) {
            galaxy.stars.clear();
            galaxy.central.mass = 0.0;
            galaxy.velocity = {};
        }

        Galaxy &source = world.galaxies()[0];
        Galaxy &other = world.galaxies()[1];
        Star progenitor;
        progenitor.id = 900101;
        progenitor.mass = 8.0;
        progenitor.age = progenitor.lifeExpectancy = 90.0;
        progenitor.position = {960.0, 540.0};
        source.stars.push_back(progenitor);
        auto target = [&](std::uint64_t id, double offset) {
            Star star;
            star.id = id;
            star.mass = 1.0;
            star.position = progenitor.position + Vec2{offset, 0.0};
            return star;
        };
        other.stars.push_back(target(900102, 3.0));
        source.stars.push_back(target(900103, 6.0));
        source.stars.push_back(target(900104, 20.0));
        auto velocity = [&](std::uint64_t id) {
            for (const Galaxy &galaxy : world.galaxies())
                for (const Star &star : galaxy.stars)
                    if (star.id == id)
                        return star.velocity.x;
            return -1.0;
        };

        World crossing = world;
        world.step();
        CHECK(world.supernovaCount() == 1);
        const auto flashFrame = buildViewModel(world);
        const auto ejecta = [](const RenderFrame &frame) {
            return *std::find_if(frame.clouds.begin(), frame.clouds.end(), [](const RenderObject &object) {
                return object.kind == RenderKind::SupernovaRemnant;
            });
        };
        const auto firstEjecta = ejecta(flashFrame);
        CHECK(firstEjecta.radius <= 12.0);
        CHECK(firstEjecta.supernovaLight && firstEjecta.supernovaLight->flash == 1.0);
        if (firstEjecta.supernovaLight)
            CHECK(firstEjecta.supernovaLight->litSectors.front() == 0.0);
        const double shockReach = world.shockFronts().front().maxRadius;
        CHECK_NEAR(velocity(900102), 0.0, 0.0);
        CHECK_NEAR(velocity(900103), 0.0, 0.0);
        int nearTick = 0;
        int farTick = 0;
        double nearKick = 0.0;
        double farKick = 0.0;
        for (int i = 1; i <= 240; ++i) {
            world.step();
            if (velocity(900102) > 0.0 && nearTick == 0) {
                nearTick = i;
                nearKick = velocity(900102);
                const auto lit = ejecta(buildViewModel(world)).supernovaLight;
                CHECK(lit && lit->litSectors.front() > 0.8);
            }
            if (velocity(900103) > 0.0 && farTick == 0) {
                farTick = i;
                farKick = velocity(900103);
            }
        }
        CHECK(nearTick > 0 && nearTick < farTick);
        CHECK(nearKick > farKick && farKick > 0.0);
        const auto expanded = ejecta(buildViewModel(world));
        CHECK(expanded.id == firstEjecta.id);
        CHECK(expanded.radius > shockReach);
        CHECK(expanded.supernovaLight && expanded.supernovaLight->flash == 0.0);
        if (firstEjecta.supernovaLight && expanded.supernovaLight) {
            CHECK(expanded.supernovaLight->seed == firstEjecta.supernovaLight->seed);
            CHECK(expanded.supernovaLight->litSectors.front() < 0.8);
        }
        CHECK_NEAR(velocity(900102), nearKick, 0.0);
        CHECK_NEAR(velocity(900103), farKick, 0.0);
        CHECK_NEAR(velocity(900104), 0.0, 0.0);

        // Both endpoints are outside the ring, with two crossings in one
        // Tick. The first is on the left, opposite to the Star's travel.
        Star &runner = crossing.galaxies()[1].stars[0];
        runner.position = progenitor.position + Vec2{-18.0, 0.0};
        for (int i = 0; i <= 24; ++i)
            crossing.step();
        const double speed = 36.0 / kFixedTimestepSeconds;
        runner.velocity = {speed, 0.0};
        crossing.step();
        CHECK_NEAR(runner.position.x, progenitor.position.x + 18.0, 1e-12);
        CHECK(runner.velocity.x < speed - 5.0);
        runner.velocity = {-speed, 0.0};
        crossing.step();
        CHECK_NEAR(runner.position.x, progenitor.position.x - 18.0, 1e-12);
        CHECK_NEAR(runner.velocity.x, -speed, 0.0);
    }

    // The inclined disk places the target inside the reachable radius even
    // though the unprojected separation is greater than the blast range.
    {
        WorldConfig config;
        config.visualPrototype = true;
        config.massiveStarLifespan = 90.0;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        World world = World::generate(topology, 39, config);
        world.galaxies().resize(1);
        Galaxy &galaxy = world.galaxies()[0];
        galaxy.id = 97; // The minor axis is along World y.
        galaxy.morphology = GalaxyMorphology::Lenticular;
        galaxy.center = {960.0, 540.0};
        galaxy.central.mass = 0.0;
        galaxy.radius = 100.0;
        galaxy.lastEncounterTick = 0;
        Star progenitor;
        progenitor.id = 900201;
        progenitor.mass = 8.0;
        progenitor.age = progenitor.lifeExpectancy = 90.0;
        progenitor.position = {960.0, 560.0};
        Star target;
        target.id = 900202;
        target.mass = 1.0;
        target.position = {960.0, 584.0};
        galaxy.stars = {progenitor, target};
        world.step();
        const RenderFrame first = buildViewModel(world);
        const auto drawn = std::find_if(first.objects.begin(), first.objects.end(),
            [&](const RenderObject &object) { return object.id == target.id; });
        CHECK(drawn != first.objects.end());
        if (drawn != first.objects.end()) {
            CHECK_NEAR(drawn->y, 553.2, 1e-5);
            const double drawnDistance = drawn->y - 546.0;
            const double rawDistance = target.position.y - progenitor.position.y;
            CHECK(rawDistance > 10.0 && drawnDistance < 10.0);
            for (int i = 0; i < 69; ++i)
                world.step();
            // The ring is just short of the projected position at 69 Ticks.
            CHECK(std::abs(galaxy.stars[1].velocity.y) < 1.0);
            world.step();
            CHECK(galaxy.stars[1].velocity.y > 2.0);
        }
    }

    // The older of two massive Stars collapses on its own Tick. Its
    // compact core occupies the same orbit under a new object identity.
    {
        WorldConfig config;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        World world = World::generate(topology, 39, config);
        for (Galaxy &galaxy : world.galaxies())
            galaxy.stars.clear();
        Galaxy &galaxy = world.galaxies().front();
        Star older;
        older.id = 900001;
        older.mass = 10.0;
        older.lifeExpectancy = 100.0;
        older.age = older.lifeExpectancy - kFixedTimestepSeconds / 2.0;
        older.position = galaxy.center + Vec2{galaxy.radius / 2.0, 0.0};
        older.velocity = {0.0, 3.0};
        Star younger = older;
        younger.id = 900002;
        younger.age = 30.0;
        younger.position = galaxy.center - Vec2{galaxy.radius / 2.0, 0.0};
        galaxy.stars = {older, younger};

        world.step();
        const auto masses = starMasses(world);
        CHECK(masses.count(older.id) == 0);
        CHECK(masses.count(younger.id) == 1);
        CHECK(world.supernovaCount() == 1);
        CHECK(world.remnantCount() == 1);
        CHECK(world.starCount() == 2);
        if (world.starCount() == 2) {
            const auto &stars = world.galaxies().front().stars;
            const Star &core = stars.front().id == younger.id ? stars.back() : stars.front();
            const Star &survivor = stars.front().id == younger.id ? stars.front() : stars.back();
            CHECK(core.mass >= 1.1 && core.mass <= 2.3);
            CHECK_NEAR(core.age, 0.0, 0.0);
            CHECK_NEAR(survivor.age, younger.age + kFixedTimestepSeconds, 1e-12);
            const auto corePosition = core.position;
            const auto coreId = core.id;

            world.step();
            const auto frame = buildViewModel(world);
            const auto drawnCore = std::find_if(frame.objects.begin(), frame.objects.end(),
                [&](const RenderObject &object) { return object.id == coreId; });
            CHECK(drawnCore != frame.objects.end());
            if (drawnCore != frame.objects.end()) {
                CHECK((Vec2{drawnCore->x, drawnCore->y} - corePosition).length() > 0.0);
                CHECK(drawnCore->radius >= 0.30 && drawnCore->radius < 0.45);
                CHECK(drawnCore->brightness > 0.02);
            }
        }
    }

    // A heavier progenitor produces a stronger local kick and more ejecta.
    // Changing the size of its host alone does not affect either outcome.
    {
        const auto collapse = [&](double mass, double hostRadius, bool enableBlackHoles,
                                  std::size_t maxBlackHoles, double lifespan = 90.0) {
            WorldConfig config;
            config.massiveStarLifespan = 135.0;
            config.enableBlackHoles = enableBlackHoles;
            config.maxBlackHoles = maxBlackHoles;
            config.enableGalaxyDynamics = false;
            config.enableStarMergers = false;
            config.dust.starFormationMeanIntervalSeconds = 0.0;
            World world = World::generate(topology, 40, config);
            for (Galaxy &galaxy : world.galaxies())
                galaxy.stars.clear();
            Galaxy &galaxy = world.galaxies().front();
            galaxy.radius = hostRadius;
            galaxy.central.mass = 0.0;
            Star progenitor;
            progenitor.id = 900003;
            progenitor.mass = mass;
            progenitor.position = galaxy.center + Vec2{50.0, 0.0};
            progenitor.age = progenitor.lifeExpectancy = lifespan;
            Star neighbor;
            neighbor.id = 900004;
            neighbor.mass = 1.0;
            neighbor.position = progenitor.position + Vec2{4.0, 0.0};
            galaxy.stars = {progenitor, neighbor};
            world.step();
            for (int i = 0; i < 60; ++i)
                world.step();
            return world;
        };

        const World light = collapse(8.0, 80.0, true, 64);
        const World heavy = collapse(12.0, 80.0, true, 64);
        const World wideHost = collapse(12.0, 160.0, true, 64);
        const auto ejecta = [](const World &world) {
            for (const Event &event : world.events()) {
                if (event.kind == EventKind::SupernovaDustCloud)
                    return event.mass;
            }
            return 0.0;
        };
        const auto kick = [](const World &world) {
            for (const Star &star : world.galaxies().front().stars) {
                if (star.id == 900004)
                    return star.velocity.x;
            }
            return 0.0;
        };
        CHECK(kick(light) > 0.0);
        CHECK(kick(heavy) > kick(light));
        CHECK(kick(heavy) <= 30.0);
        CHECK_NEAR(kick(heavy), kick(wideHost), 1e-12);
        CHECK(ejecta(light) > 0.0 && ejecta(light) < 8.0);
        CHECK(ejecta(heavy) > ejecta(light) && ejecta(heavy) < 12.0);
        CHECK_NEAR(ejecta(heavy), ejecta(wideHost), 1e-12);

        // Identical present-day mass can conceal different evolutionary
        // tracks. A shorter-lived progenitor has a more active core.
        const World shortLived = collapse(12.0, 80.0, true, 64, 45.0);
        CHECK(kick(shortLived) > kick(heavy));
        CHECK(kick(shortLived) <= 30.0);
        CHECK(ejecta(shortLived) < ejecta(heavy));
        CHECK(ejecta(shortLived) > 0.0);

        const World hole = collapse(20.0, 80.0, true, 64);
        const World disabled = collapse(20.0, 80.0, false, 64);
        const World full = collapse(20.0, 80.0, true, 0);
        CHECK(hole.blackHolesFormed() == 1);
        CHECK_NEAR(ejecta(hole), 10.0, 1e-12);
        for (const World *unavailable : {&disabled, &full}) {
            CHECK(unavailable->blackHolesFormed() == 0);
            CHECK(unavailable->starCount() == 1);
            CHECK(unavailable->remnantCount() == 1);
            CHECK_NEAR(ejecta(*unavailable), 20.0, 1e-12);
        }
    }

    // Newly formed massive Stars have the full lifespan ahead of them.
    {
        WorldConfig config;
        config.minStarMass = config.maxStarMass = 10.0;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.02;
        World world = World::generate(topology, 41, config);
        std::uint64_t newbornId = 0;
        for (int i = 0; i < 120 && newbornId == 0; ++i) {
            world.step();
            for (const Event &event : world.events()) {
                if (event.kind == EventKind::StarFormed && event.mass >= config.massiveStarMassThreshold) {
                    newbornId = event.objectId;
                    break;
                }
            }
        }
        CHECK(newbornId != 0);
        bool found = false;
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                if (star.id == newbornId) {
                    found = true;
                    CHECK_NEAR(star.age, 0.0, 0.0);
                    CHECK(star.lifeExpectancy > 0.0);
                }
            }
        }
        CHECK(found);
    }

    // --- A low-mass star never goes supernova ------------------------------
    {
        WorldConfig lowMass;
        lowMass.enableBlackHoles = false;
        lowMass.minStarMass = 1.0;
        lowMass.maxStarMass = 1.0;
        lowMass.massiveStarMassThreshold = 8.0;
        lowMass.massiveStarLifespan = 5.0;
        lowMass.dust.dustPerLogicalPixelSquared = 0.0;
        World world = World::generate(topology, 31, lowMass);
        const std::uint64_t before = world.starCount();
        CHECK(before > 0);
        for (int i = 0; i < 20000; ++i) {
            world.step();
        }
        CHECK(countKind(world, EventKind::StarSupernova) == 0);
        CHECK(countKind(world, EventKind::SupernovaDustCloud) == 0);
        CHECK(world.supernovaCount() == 0);
        CHECK(world.remnantCount() == 0);
        CHECK(world.starCount() == before); // nothing removed
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                CHECK(star.lifeExpectancy == 0.0);
                CHECK(!star.supernovaEmitted);
            }
        }
    }

    // --- Massive but young stars do not explode yet -----------------------
    {
        WorldConfig young;
        young.enableBlackHoles = false;
        young.minStarMass = 12.0;
        young.maxStarMass = 12.0;
        young.massiveStarMassThreshold = 8.0;
        young.massiveStarLifespan = 900.0;
        young.dust.dustPerLogicalPixelSquared = 0.0;
        World world = World::generate(topology, 32, young);
        for (int i = 0; i < 60; ++i) { // 0.5 s, far below the lifespan
            world.step();
        }
        CHECK(world.supernovaCount() == 0);
        CHECK(countKind(world, EventKind::StarSupernova) == 0);
        // The trigger is age AND size: every star is massive and has a finite
        // life expectancy, but none has reached it.
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                CHECK(star.lifeExpectancy > 0.0);
                CHECK(star.age < star.lifeExpectancy);
            }
        }
    }

    // --- Massive stars transition to a remnant and emit a dust cloud ------
    {
        WorldConfig massive;
        massive.enableBlackHoles = false;
        massive.minStarMass = 12.0;
        massive.maxStarMass = 12.0;
        massive.massiveStarMassThreshold = 8.0;
        massive.massiveStarLifespan = 5.0;
        massive.dust.dustPerLogicalPixelSquared = 0.0; // isolate evolution
        massive.enableStarMergers = false;
        World world = World::generate(topology, 33, massive);
        const std::uint64_t initialStars = world.starCount();
        CHECK(initialStars > 0);

        const int steps = 1500; // 12.5 s, well past the ~3.3 s lifespan
        for (int i = 0; i < steps; ++i) {
            world.step();
        }

        CHECK(world.supernovaCount() == initialStars);
        CHECK(countKind(world, EventKind::StarSupernova) == initialStars);
        CHECK(countKind(world, EventKind::SupernovaDustCloud) == initialStars);
        CHECK(world.starCount() == initialStars); // each compact core replaces a progenitor
        const auto survivors = starMasses(world);
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::StarSupernova)
                CHECK(survivors.count(event.objectId) == 0);
        }
        CHECK(world.remnantCount() == world.supernovaCount()); // visual clouds alive

        // Every supernova is paired with a dust cloud at the same tick.
        std::map<std::uint64_t, std::size_t> cloudsByTick;
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::SupernovaDustCloud) {
                ++cloudsByTick[event.tick];
            }
        }
        bool everyCloudPaired = true;
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::StarSupernova) {
                everyCloudPaired = everyCloudPaired && cloudsByTick[event.tick] > 0;
            }
        }
        CHECK(everyCloudPaired);

        // Dust clouds are visual only: they were emitted as events and shown in
        // the view model cloud stream.
        const RenderFrame frame = buildViewModel(world);
        CHECK(frame.clouds.size() == world.remnantCount());
        for (const RenderObject &cloud : frame.clouds) {
            CHECK(cloud.kind == RenderKind::SupernovaRemnant);
            CHECK(cloud.brightness > 0.0);
            CHECK(cloud.radius > 0.0);
        }

        // Remnants fade away over their lifetime.
        for (int i = 0; i < 3000; ++i) {
            world.step();
        }
        CHECK(world.remnantCount() == 0);
    }

    // --- Remnant lifetime override still controls the smooth fade ----------
    {
        WorldConfig config;
        config.visualPrototype = false;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.supernovaRemnantLifetime = 4.0;
        World world = World::generate(topology, 44, config);
        world.galaxies().resize(1);
        Galaxy &galaxy = world.galaxies()[0];
        galaxy.stars.clear();
        galaxy.central.mass = 0.0;
        galaxy.velocity = {};
        Star progenitor;
        progenitor.id = 900301;
        progenitor.mass = 8.0;
        progenitor.age = progenitor.lifeExpectancy = 90.0;
        progenitor.position = galaxy.center;
        galaxy.stars.push_back(progenitor);

        world.step();
        CHECK(world.remnantCount() == 1);
        const std::uint64_t remnantId = world.galaxies()[0].remnants.empty()
            ? 0 : world.galaxies()[0].remnants.front().id;
        CHECK(remnantId != 0);
        if (!world.galaxies()[0].remnants.empty())
            CHECK_NEAR(world.galaxies()[0].remnants.front().lifetime, 4.0, 0.0);
        const auto cloudBrightness = [&]() {
            const RenderFrame frame = buildViewModel(world);
            const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                [&](const RenderObject &object) {
                    return object.kind == RenderKind::SupernovaRemnant
                        && object.id == remnantId;
                });
            return cloud == frame.clouds.end() ? -1.0 : cloud->brightness;
        };

        for (int i = 0; i < 240; ++i) // 2 s, half of the configured lifetime
            world.step();
        CHECK(world.remnantCount() == 1);
        CHECK_NEAR(cloudBrightness(), 0.5, 1e-9);

        for (int i = 0; i < 144; ++i) // 3.2 s, 80% of the configured lifetime
            world.step();
        CHECK(world.remnantCount() == 1);
        CHECK_NEAR(cloudBrightness(), 0.104, 1e-9);

        for (int i = 0; i < 96; ++i) // 4 s, end of the configured lifetime
            world.step();
        CHECK(cloudBrightness() <= 1e-12);
        world.step();
        CHECK(world.remnantCount() == 0);
        CHECK(cloudBrightness() < 0.0);
    }

    // --- Only massive stars: mixed masses ---------------------------------
    {
        WorldConfig mixed;
        mixed.enableBlackHoles = false;
        mixed.minStarMass = 0.2;
        mixed.maxStarMass = 12.0;
        mixed.massiveStarMassThreshold = 8.0;
        mixed.massiveStarLifespan = 5.0;
        mixed.dust.dustPerLogicalPixelSquared = 0.0;
        World world = World::generate(topology, 34, mixed);
        const std::uint64_t initialStars = world.starCount();
        const std::map<std::uint64_t, double> masses = starMasses(world);
        const std::map<std::uint64_t, double> lifetimes = starLifetimes(world);

        for (int i = 0; i < 3000; ++i) { // 25 s
            world.step();
        }

        CHECK(world.supernovaCount() > 0);
        CHECK(world.supernovaCount() < initialStars); // low-mass stars survive
        CHECK(world.starCount() == initialStars);

        bool everySupernovaMassive = true;
        for (const Event &event : world.events()) {
            if (event.kind != EventKind::StarSupernova) {
                continue;
            }
            const auto it = masses.find(event.objectId);
            everySupernovaMassive = everySupernovaMassive && it != masses.end();
            if (it != masses.end()) {
                everySupernovaMassive = everySupernovaMassive && it->second >= mixed.massiveStarMassThreshold;
                everySupernovaMassive = everySupernovaMassive && lifetimes.at(event.objectId) > 0.0;
            }
            CHECK(event.mass >= mixed.massiveStarMassThreshold);
        }
        CHECK(everySupernovaMassive);

        // Nothing eligible remains; all survivors are low-mass clinkers.
        bool noEligibleLeft = true;
        bool lowMassSurvives = false;
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                const bool eligible = star.lifeExpectancy > 0.0
                    && star.mass >= mixed.massiveStarMassThreshold && star.age >= star.lifeExpectancy;
                noEligibleLeft = noEligibleLeft && !eligible;
                lowMassSurvives = lowMassSurvives || star.lifeExpectancy == 0.0;
            }
        }
        CHECK(noEligibleLeft);
        CHECK(lowMassSurvives);
    }

    // --- A high-energy configuration still blows nearby stars away --------
    {
        WorldConfig blast;
        blast.supernovaBlastRadiusFactor = 0.55;
        blast.supernovaImpulse = 120.0;
        blast.enableBlackHoles = false;
        blast.minStarMass = 12.0;
        blast.maxStarMass = 12.0;
        blast.massiveStarMassThreshold = 8.0;
        blast.massiveStarLifespan = 5.0;
        blast.dust.dustPerLogicalPixelSquared = 0.0;
        // Dense swarms so a blast region definitely contains neighbours.
        blast.density.starsPerLogicalPixelSquared = 1.0 / 5000.0;
        World world = World::generate(topology, 35, blast);
        CHECK(world.starCount() > 100);

        Event supernova;
        bool sawSupernova = false;
        for (int i = 0; i < 1500 && !sawSupernova; ++i) {
            world.step();
            for (const Event &event : world.events()) {
                if (event.tick == world.tick() && event.kind == EventKind::StarSupernova) {
                    supernova = event;
                    sawSupernova = true;
                    break;
                }
            }
        }
        CHECK(sawSupernova);

        if (sawSupernova) {
            const Vec2 origin{supernova.x, supernova.y};
            std::vector<std::uint64_t> nearby;
            for (const Galaxy &galaxy : world.galaxies()) {
                for (const Star &star : galaxy.stars) {
                    if ((star.position - origin).length() < supernova.radius
                        && orbitalEnergy(world, star.position, star.velocity) < 0.0)
                        nearby.push_back(star.id);
                }
            }
            CHECK(!nearby.empty());
            bool escaped = false;
            for (int i = 0; i < 120 && !escaped; ++i) {
                world.step();
                for (const Galaxy &galaxy : world.galaxies()) {
                    for (const Star &star : galaxy.stars) {
                        if (std::find(nearby.begin(), nearby.end(), star.id) != nearby.end()
                            && orbitalEnergy(world, star.position, star.velocity) >= 0.0)
                            escaped = true;
                    }
                }
            }
            CHECK(escaped);
        }
    }

    // --- Localized stock collapse on a dense seeded Survey World ----------
    // The first collapse in seed 24301 stays a small local event: under 5%
    // of the host Galaxy's stars are touched, the reach and impulse remain
    // modest, the host Galaxy keeps its population, and the rendered remnant
    // stays small relative to the ~111-unit Galaxy radius. Its ring fades
    // smoothly over 1.2 s (including a visual-only tail after its 0.8 s
    // physical sweep), and the settled dust lives 30 s.
    {
        const WorldGeometry geometry = WorldGeometry::rectangle(1920, 1080);
        World world = makeVisualWorld(geometry, 24301, kDefaultVisualDensity,
                                      VisualScene::Survey);
        std::uint64_t hostId = 0;
        std::uint64_t ejectaId = 0;
        std::uint64_t frontId = 0;
        double frontMaxRadius = 0.0;
        std::size_t hostStars = 0;
        double hostRadius = 0.0;
        Vec2 frontOrigin;
        Vec2 collapsePhysical;
        Vec2 collapseVelocity;
        std::set<std::uint64_t> starsBeforeCollapse;
        const auto remnantExists = [&]() {
            for (const Galaxy &galaxy : world.galaxies())
                for (const SupernovaRemnant &remnant : galaxy.remnants)
                    if (remnant.id == ejectaId)
                        return true;
            return false;
        };
        const auto cloudBrightness = [&](RenderKind kind, std::uint64_t id) {
            const RenderFrame frame = buildViewModel(world);
            const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                [&](const RenderObject &object) {
                    return object.kind == kind && object.id == id;
                });
            return cloud == frame.clouds.end() ? -1.0 : cloud->brightness;
        };
        const auto remnantDisplayed = [&](Vec2 &out) {
            const RenderFrame frame = buildViewModel(world);
            for (const RenderObject &cloud : frame.clouds) {
                if (cloud.kind == RenderKind::SupernovaRemnant && cloud.id == ejectaId) {
                    out = {cloud.x, cloud.y};
                    return true;
                }
            }
            return false;
        };
        for (int tick = 1; tick <= 5476; ++tick) {
            if (tick == 1875) {
                for (const Galaxy &galaxy : world.galaxies())
                    for (const Star &star : galaxy.stars)
                        starsBeforeCollapse.insert(star.id);
            }
            world.step();
            if (tick == 1875) {
                CHECK(world.supernovaCount() == 1);
                CHECK(!world.shockFronts().empty());
                if (!world.shockFronts().empty()) {
                    const ShockFront &front = world.shockFronts().front();
                    frontId = front.id;
                    ejectaId = front.ejectaId;
                    frontOrigin = front.position;
                    CHECK_NEAR(frontOrigin.x, 738.123840458, 1e-6);
                    CHECK_NEAR(frontOrigin.y, 236.503409188, 1e-6);
                    for (const Galaxy &galaxy : world.galaxies()) {
                        for (const SupernovaRemnant &remnant : galaxy.remnants) {
                            if (remnant.id == ejectaId) {
                                hostId = galaxy.id;
                                hostStars = galaxy.stars.size();
                                hostRadius = galaxy.radius;
                                collapsePhysical = remnant.position;
                                collapseVelocity = remnant.velocity;
                                CHECK_NEAR(remnant.lifetime, 30.0, 0.0);
                            }
                        }
                    }
                    CHECK(front.maxRadius >= 9.0 && front.maxRadius <= 12.0);
                    CHECK(front.peakImpulse >= 10.0 && front.peakImpulse <= 15.0);
                    frontMaxRadius = front.maxRadius;
                }
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId), 0.85, 1e-9);
                // The remnant inherits the progenitor's actual physical state,
                // not its display projection, independently of the compact core.
                Vec2 corePosition;
                Vec2 coreVelocity;
                int newCores = 0;
                for (const Galaxy &galaxy : world.galaxies()) {
                    if (galaxy.id != hostId)
                        continue;
                    for (const Star &star : galaxy.stars) {
                        if (star.neutronStar && star.age == 0.0
                            && starsBeforeCollapse.count(star.id) == 0) {
                            ++newCores;
                            corePosition = star.position;
                            coreVelocity = star.velocity;
                        }
                    }
                }
                CHECK(newCores == 1);
                CHECK_NEAR(collapsePhysical.x, corePosition.x, 0.0);
                CHECK_NEAR(collapsePhysical.y, corePosition.y, 0.0);
                CHECK_NEAR(collapseVelocity.x, coreVelocity.x, 0.0);
                CHECK_NEAR(collapseVelocity.y, coreVelocity.y, 0.0);
                CHECK((collapsePhysical - frontOrigin).length() > 0.1);
            }
            if (tick == 1920)
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId), 0.6015625, 1e-9);
            if (tick == 1947)
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId), 0.4189814814814815, 1e-9);
            if (tick == 1965)
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId), 0.24139404296874994, 1e-9);
            if (tick == 1970)
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId), 0.19534160815120424, 1e-9);
            if (tick == 1971) {
                CHECK(!world.shockFronts().empty());
                if (!world.shockFronts().empty()) {
                    const ShockFront &front = world.shockFronts().front();
                    CHECK_NEAR(front.position.x, frontOrigin.x, 0.0);
                    CHECK_NEAR(front.position.y, frontOrigin.y, 0.0);
                    std::size_t hostHits = 0;
                    for (const Galaxy &galaxy : world.galaxies()) {
                        if (galaxy.id != hostId)
                            continue;
                        CHECK(galaxy.stars.size() > hostStars * 95 / 100);
                        for (const Star &star : galaxy.stars) {
                            if (front.contactedStars.count(star.id) != 0)
                                ++hostHits;
                        }
                    }
                    CHECK(hostStars > 7000);
                    CHECK(hostHits * 20 < hostStars);
                    CHECK(front.contactedStars.size() == hostHits);
                }
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId),
                           0.18655692729766798, 1e-9);
            }
            if (tick == 1972) {
                CHECK(world.shockFronts().size() == 1);
                CHECK(world.shockGlows().empty());
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId),
                           0.18105666215769947, 1e-9);
            }
            if (tick == 1973) {
                // The physical front is gone, but a same-id visual-only tail
                // carries the frozen ring briefly longer.
                CHECK(world.shockFronts().empty());
                CHECK(world.shockGlows().size() == 1);
                if (!world.shockGlows().empty()) {
                    CHECK(world.shockGlows().front().id == frontId);
                    CHECK_NEAR(world.shockGlows().front().radius, frontMaxRadius, 1e-12);
                    CHECK_NEAR(world.shockGlows().front().position.x, frontOrigin.x, 0.0);
                    CHECK_NEAR(world.shockGlows().front().position.y, frontOrigin.y, 0.0);
                }
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId),
                           0.17553377279886193, 1e-9);
            }
            if (tick == 2018) {
                CHECK(world.shockFronts().empty());
                CHECK(world.shockGlows().size() == 1);
                CHECK_NEAR(cloudBrightness(RenderKind::ShockFront, frontId),
                           0.00012760853274400573, 1e-9);
            }
            if (tick == 2019) {
                // 1.2 s of ring presentation: smooth zero, then removal next
                // Tick (the zero-opacity frame matches the physical endpoint).
                CHECK(world.shockGlows().size() == 1);
                const double terminal = cloudBrightness(RenderKind::ShockFront, frontId);
                CHECK(terminal >= 0.0 && terminal <= 1e-12);
            }
            if (tick == 2020) {
                CHECK(world.shockGlows().empty());
                CHECK(cloudBrightness(RenderKind::ShockFront, frontId) < 0.0);
            }
            // Deterministic projected orbit samples: the remnant inherits the
            // progenitor orbit and curves under the shared StarProjection
            // while the shock stays anchored at the collapse origin.
            if (tick == 1995) {
                Vec2 cloud;
                CHECK(remnantDisplayed(cloud));
                CHECK_NEAR(cloud.x, 742.456910535, 1e-6);
                CHECK_NEAR(cloud.y, 233.775717692, 1e-6);
                CHECK(std::hypot(cloud.x - frontOrigin.x, cloud.y - frontOrigin.y) > 4.0);
            }
            if (tick == 2475) {
                Vec2 cloud;
                CHECK(remnantDisplayed(cloud));
                CHECK_NEAR(cloud.x, 765.352381480, 1e-6);
                CHECK_NEAR(cloud.y, 232.492939745, 1e-6);
            }
            if (tick == 3075) {
                const RenderFrame frame = buildViewModel(world);
                auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                    [&](const RenderObject &object) {
                        return object.kind == RenderKind::SupernovaRemnant
                            && object.id == ejectaId;
                    });
                CHECK(cloud != frame.clouds.end());
                if (cloud != frame.clouds.end())
                    CHECK(cloud->radius > 5.0 && cloud->radius < hostRadius * 0.2);
            }
            if (tick == 3315) {
                Vec2 cloud;
                CHECK(remnantDisplayed(cloud));
                CHECK_NEAR(cloud.x, 808.693354381, 1e-6);
                CHECK_NEAR(cloud.y, 266.407439267, 1e-6);
            }
            if (tick == 4035) {
                CHECK(remnantExists());
                CHECK_NEAR(cloudBrightness(RenderKind::SupernovaRemnant, ejectaId), 0.352, 1e-9);
                Vec2 cloud;
                CHECK(remnantDisplayed(cloud));
                CHECK_NEAR(cloud.x, 826.405849476, 1e-6);
                CHECK_NEAR(cloud.y, 313.569379808, 1e-6);
            }
            if (tick == 4755) {
                CHECK(remnantExists());
                CHECK(world.remnantCount() > 1);
                CHECK_NEAR(cloudBrightness(RenderKind::SupernovaRemnant, ejectaId), 0.104, 1e-9);
                Vec2 cloud;
                CHECK(remnantDisplayed(cloud));
                CHECK_NEAR(cloud.x, 818.521551527, 1e-6);
                CHECK_NEAR(cloud.y, 353.406172578, 1e-6);
                // The orbit turned back inward in x after its 18 s apse.
                CHECK(cloud.x < 826.405849476);
                CHECK(std::hypot(cloud.x - frontOrigin.x, cloud.y - frontOrigin.y) > 140.0);
            }
            if (tick == 5355) {
                CHECK(remnantExists());
                const double late = cloudBrightness(RenderKind::SupernovaRemnant, ejectaId);
                CHECK(late > 0.0 && late < 0.004);
                CHECK_NEAR(late, 0.003259259259259258, 1e-9);
                Vec2 cloud;
                CHECK(remnantDisplayed(cloud));
                CHECK_NEAR(cloud.x, 797.206276558, 1e-6);
                CHECK_NEAR(cloud.y, 370.368942337, 1e-6);
            }
            if (tick == 5475) {
                CHECK(cloudBrightness(RenderKind::SupernovaRemnant, ejectaId) <= 1e-12);
                CHECK(world.remnantCount() > 0);
                Vec2 cloud;
                CHECK(remnantDisplayed(cloud));
                CHECK_NEAR(cloud.x, 792.024853934, 1e-6);
                CHECK_NEAR(cloud.y, 371.615202427, 1e-6);
            }
            if (tick == 5476) {
                CHECK(!remnantExists());
                CHECK(cloudBrightness(RenderKind::SupernovaRemnant, ejectaId) < 0.0);
            }
        }
        CHECK(hostId != 0);
    }

    // --- The optical ring tail adds no physical kicks ---------------------
    // After a physical front finishes its sweep, the rendered ring keeps its
    // id and frozen reach briefly. A newly planted Star inside that visible
    // ring must stay unkicked through the whole tail.
    {
        WorldConfig config;
        config.visualPrototype = false;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        World world = World::generate(topology, 39, config);
        for (Galaxy &galaxy : world.galaxies()) {
            galaxy.stars.clear();
            galaxy.central.mass = 0.0;
            galaxy.velocity = {};
        }
        Galaxy &source = world.galaxies()[0];
        Star progenitor;
        progenitor.id = 900601;
        progenitor.mass = 8.0;
        progenitor.age = progenitor.lifeExpectancy = 90.0;
        progenitor.position = {960.0, 540.0};
        source.stars.push_back(progenitor);
        world.step();
        CHECK(world.shockFronts().size() == 1);
        const std::uint64_t frontId = world.shockFronts().empty()
            ? 0 : world.shockFronts().front().id;
        const Vec2 center = world.shockFronts().empty()
            ? Vec2{} : world.shockFronts().front().position;
        const double reach = world.shockFronts().empty()
            ? 0.0 : world.shockFronts().front().maxRadius;
        CHECK(frontId != 0 && reach > 0.0);

        int guard = 0;
        while (!world.shockFronts().empty() && guard++ < 200)
            world.step();
        CHECK(world.shockFronts().empty());
        CHECK(world.shockGlows().size() == 1);
        if (!world.shockGlows().empty()) {
            CHECK(world.shockGlows().front().id == frontId);
            CHECK_NEAR(world.shockGlows().front().radius, reach, 1e-12);
        }

        Star witness;
        witness.id = 900602;
        witness.mass = 1.0;
        witness.position = center + Vec2{reach * 0.5, 0.0};
        world.galaxies()[0].stars.push_back(witness);
        const auto witnessVelocity = [&]() {
            for (const Galaxy &galaxy : world.galaxies())
                for (const Star &star : galaxy.stars)
                    if (star.id == witness.id)
                        return star.velocity;
            return Vec2{-1.0, -1.0};
        };
        const auto ringBrightness = [&]() {
            const RenderFrame frame = buildViewModel(world);
            const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                [&](const RenderObject &object) {
                    return object.kind == RenderKind::ShockFront
                        && object.id == frontId;
                });
            return cloud == frame.clouds.end() ? -1.0 : cloud->brightness;
        };
        CHECK(ringBrightness() > 0.15);
        bool sawVisibleTail = false;
        int tailSteps = 0;
        while (!world.shockGlows().empty() && tailSteps++ < 200) {
            world.step();
            CHECK(world.shockFronts().empty());
            CHECK_NEAR(witnessVelocity().x, 0.0, 0.0);
            CHECK_NEAR(witnessVelocity().y, 0.0, 0.0);
            const double brightness = ringBrightness();
            if (brightness > 0.0) {
                sawVisibleTail = true;
                CHECK(world.shockGlows().size() == 1);
            }
        }
        CHECK(sawVisibleTail);
        CHECK(tailSteps > 30);
        CHECK(world.shockGlows().empty());
        CHECK(ringBrightness() < 0.0);
        CHECK_NEAR(witnessVelocity().x, 0.0, 0.0);
        CHECK_NEAR(witnessVelocity().y, 0.0, 0.0);
    }

    // --- Stock seam case stays reachable on both sides of the seam -------
    // Two adjacent 1920x1080 Views share the seam at x=1920 in this 3840x1080
    // World. The first collapse is local and still straddles that seam. Its
    // optical tail keeps the same id and frozen reach while both views still
    // see the arc crossing the seam.
    {
        const WorldGeometry geometry = WorldGeometry::rectangle(3840, 1080);
        World world = makeVisualWorld(geometry, 7476, kDefaultVisualDensity,
                                      VisualScene::Survey);
        double radiusAtCrossing = 0.0;
        double centerAtCrossing = 0.0;
        std::uint64_t frontId = 0;
        double maxRadius = 0.0;
        for (int tick = 1; tick <= 1498; ++tick) {
            world.step();
            if (tick == 1353) {
                CHECK(world.supernovaCount() == 1);
                CHECK(!world.shockFronts().empty());
                if (!world.shockFronts().empty()) {
                    const ShockFront &front = world.shockFronts().front();
                    frontId = front.id;
                    maxRadius = front.maxRadius;
                    CHECK_NEAR(front.position.x, 1921.15, 0.01);
                    CHECK_NEAR(front.position.y, 834.957, 0.01);
                    CHECK(front.maxRadius > 11.0 && front.maxRadius < 12.0);
                }
            }
            if (tick == 1363 && !world.shockFronts().empty()) {
                radiusAtCrossing = world.shockFronts().front().radius;
                centerAtCrossing = world.shockFronts().front().position.x;
            }
            if (tick == 1450) {
                CHECK(world.shockFronts().size() == 1);
                CHECK(world.shockGlows().empty());
                const RenderFrame frame = buildViewModel(world);
                const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                    [&](const RenderObject &object) {
                        return object.kind == RenderKind::ShockFront
                            && object.id == frontId;
                    });
                CHECK(cloud != frame.clouds.end());
                if (cloud != frame.clouds.end()) {
                    CHECK_NEAR(cloud->radius, maxRadius, 1e-12);
                    CHECK_NEAR(cloud->brightness, 0.18105666215769947, 1e-9);
                    CHECK(cloud->x - cloud->radius < 1920.0);
                    CHECK(cloud->x + cloud->radius > 1920.0);
                }
            }
            if (tick == 1451) {
                CHECK(world.shockFronts().empty());
                CHECK(world.shockGlows().size() == 1);
                const RenderFrame frame = buildViewModel(world);
                const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                    [&](const RenderObject &object) {
                        return object.kind == RenderKind::ShockFront
                            && object.id == frontId;
                    });
                CHECK(cloud != frame.clouds.end());
                if (cloud != frame.clouds.end()) {
                    CHECK_NEAR(cloud->radius, maxRadius, 1e-12);
                    CHECK_NEAR(cloud->brightness, 0.17553377279886193, 1e-9);
                    CHECK(cloud->x - cloud->radius < 1920.0);
                    CHECK(cloud->x + cloud->radius > 1920.0);
                }
            }
            if (tick == 1496) {
                CHECK(world.shockGlows().size() == 1);
                const RenderFrame frame = buildViewModel(world);
                const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                    [&](const RenderObject &object) {
                        return object.kind == RenderKind::ShockFront
                            && object.id == frontId;
                    });
                CHECK(cloud != frame.clouds.end());
                if (cloud != frame.clouds.end())
                    CHECK(cloud->brightness > 0.0 && cloud->brightness < 0.001);
            }
            if (tick == 1497) {
                CHECK(world.shockGlows().size() == 1);
                const RenderFrame frame = buildViewModel(world);
                const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                    [&](const RenderObject &object) {
                        return object.kind == RenderKind::ShockFront
                            && object.id == frontId;
                    });
                CHECK(cloud != frame.clouds.end());
                if (cloud != frame.clouds.end())
                    CHECK(cloud->brightness >= 0.0 && cloud->brightness <= 1e-12);
            }
            if (tick == 1498) {
                CHECK(world.shockGlows().empty());
                const RenderFrame frame = buildViewModel(world);
                const auto cloud = std::find_if(frame.clouds.begin(), frame.clouds.end(),
                    [&](const RenderObject &object) {
                        return object.kind == RenderKind::ShockFront
                            && object.id == frontId;
                    });
                CHECK(cloud == frame.clouds.end());
            }
        }
        CHECK(radiusAtCrossing > 0.0);
        CHECK(centerAtCrossing - radiusAtCrossing < 1920.0);
        CHECK(centerAtCrossing + radiusAtCrossing > 1920.0);
        CHECK_NEAR(radiusAtCrossing, 1.211, 0.001);
    }

    // --- A no-compact-remnant collapse still leaves an orbiting cloud -----
    // Massive progenitor with black holes disabled: no compact Star remains,
    // but the diffuse remnant inherits the physical orbit and keeps moving.
    {
        WorldConfig config;
        config.visualPrototype = true;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.massiveStarLifespan = 100.0;
        World world = World::generate(topology, 42, config);
        world.galaxies().resize(1);
        Galaxy &galaxy = world.galaxies()[0];
        galaxy.stars.clear();
        galaxy.center = {960.0, 540.0};
        galaxy.central.position = galaxy.center;
        galaxy.central.type = CentralMassType::DenseCore;
        galaxy.central.mass = 2000.0;
        galaxy.radius = 120.0;
        galaxy.velocity = {};
        Star progenitor;
        progenitor.id = 910001;
        progenitor.mass = 20.0;
        progenitor.age = progenitor.lifeExpectancy = 100.0;
        progenitor.position = {1010.0, 540.0};
        progenitor.velocity = {0.0, 4.0};
        galaxy.stars.push_back(progenitor);

        world.step();
        CHECK(world.supernovaCount() == 1);
        CHECK(world.starCount() == 0); // no compact remnant, no replacement Star
        CHECK(world.remnantCount() == 1);
        CHECK(!world.shockFronts().empty());
        const Vec2 shockOrigin = world.shockFronts().empty()
            ? Vec2{} : world.shockFronts().front().position;
        // The shock is anchored at the projection while the remnant carries
        // the physical state (and no compact Star identity exists to tether).
        CHECK((shockOrigin - Vec2{960.0, 540.0}).length() < 60.0);
        Vec2 firstPosition;
        Vec2 firstVelocity;
        for (const Galaxy &g : world.galaxies()) {
            for (const SupernovaRemnant &r : g.remnants) {
                firstPosition = r.position;
                firstVelocity = r.velocity;
            }
        }
        CHECK((shockOrigin - firstPosition).length() > 0.05);
        CHECK(firstVelocity.length() > 3.0);
        for (int i = 0; i < 240; ++i)
            world.step();
        bool moved = false;
        bool curved = false;
        for (const Galaxy &g : world.galaxies()) {
            for (const SupernovaRemnant &r : g.remnants) {
                CHECK(r.alive());
                CHECK((r.position - firstPosition).length() > 5.0);
                CHECK((r.velocity - firstVelocity).length() > 0.05);
                moved = true;
                const Vec2 offset = r.position - firstPosition;
                curved = std::fabs(offset.x * firstVelocity.y
                                   - offset.y * firstVelocity.x) > 1.0;
            }
        }
        CHECK(moved);
        CHECK(curved);
    }

    // --- Compact-core capture leaves the remnant on its own orbit ---------
    // A neutron Star captured by another Galaxy changes host; the diffuse
    // remnant stays with the original Galaxy record and keeps its own state.
    {
        WorldConfig config;
        config.visualPrototype = true;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = true;
        config.enableStarMergers = false;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.galaxyInitialSpeedMax = 0.0;
        config.galaxyMaxSpeed = 1000.0;
        config.galaxyMergeRadiusFactor = 0.0;
        World world = makeVisualWorld(topology.worldGeometry(), 39,
                                      kDefaultVisualDensity, VisualScene::Survey, config);
        world.galaxies().resize(2);
        Galaxy &source = world.galaxies()[0];
        Galaxy &visitor = world.galaxies()[1];
        source.stars.clear();
        visitor.stars.clear();
        source.center = {700.0, 540.0};
        source.central.position = source.center;
        source.central.type = CentralMassType::DenseCore;
        source.central.mass = 2000.0;
        source.radius = 120.0;
        source.velocity = {};
        visitor.center = {1700.0, 540.0};
        visitor.central.position = visitor.center;
        visitor.central.type = CentralMassType::DenseCore;
        visitor.central.mass = 5000.0;
        visitor.radius = 120.0;
        visitor.velocity = {};
        Star progenitor;
        progenitor.id = 910101;
        progenitor.mass = 10.0;
        progenitor.lifeExpectancy = 100.0;
        progenitor.age = progenitor.lifeExpectancy - kFixedTimestepSeconds * 0.5;
        progenitor.position = {760.0, 540.0};
        progenitor.velocity = {0.0, 4.0};
        source.stars.push_back(progenitor);

        world.step();
        const std::uint64_t sourceId = source.id;
        const std::uint64_t visitorId = visitor.id;
        std::uint64_t remnantId = 0;
        std::uint64_t coreId = 0;
        Vec2 coreStart;
        for (const Galaxy &g : world.galaxies()) {
            for (const SupernovaRemnant &r : g.remnants)
                if (g.id == sourceId)
                    remnantId = r.id;
            for (const Star &s : g.stars)
                if (s.neutronStar && s.age == 0.0) {
                    coreId = s.id;
                    coreStart = s.position;
                }
        }
        CHECK(remnantId != 0);
        CHECK(coreId != 0);

        // Place the visitor around the compact core so capture runs next Tick.
        for (Galaxy &g : world.galaxies()) {
            if (g.id == visitorId) {
                g.center = coreStart + Vec2{20.0, 0.0};
                g.central.position = g.center;
            }
        }
        world.step();
        bool coreCaptured = false;
        bool remnantStillSource = false;
        bool remnantInVisitor = false;
        for (const Galaxy &g : world.galaxies()) {
            for (const Star &s : g.stars) {
                if (s.id == coreId && g.id == visitorId)
                    coreCaptured = true;
            }
            for (const SupernovaRemnant &r : g.remnants) {
                if (r.id == remnantId && g.id == sourceId)
                    remnantStillSource = true;
                if (r.id == remnantId && g.id == visitorId)
                    remnantInVisitor = true;
            }
        }
        CHECK(coreCaptured);
        CHECK(remnantStillSource);
        CHECK(!remnantInVisitor);

        Vec2 before;
        for (const Galaxy &g : world.galaxies())
            for (const SupernovaRemnant &r : g.remnants)
                if (r.id == remnantId)
                    before = r.position;
        // Remove the compact Star from the visitor; the remnant must keep
        // orbiting independently rather than disappearing or following it.
        for (Galaxy &g : world.galaxies()) {
            if (g.id == visitorId) {
                g.stars.erase(std::remove_if(g.stars.begin(), g.stars.end(),
                    [&](const Star &s) { return s.id == coreId; }), g.stars.end());
            }
        }
        world.step();
        bool stillThere = false;
        for (const Galaxy &g : world.galaxies()) {
            for (const SupernovaRemnant &r : g.remnants) {
                if (r.id != remnantId)
                    continue;
                stillThere = g.id == sourceId && r.alive();
                CHECK((r.position - before).length() > 0.0);
                CHECK((r.position - before).length() < 5.0);
                CHECK(std::isfinite(r.velocity.x) && std::isfinite(r.velocity.y));
            }
        }
        CHECK(stillThere);
    }

    // --- Galaxy merges carry remnant orbital velocity and children ---------
    {
        WorldConfig config;
        config.visualPrototype = false;
        config.enableBlackHoles = false;
        config.enableStarMergers = false;
        config.enableGalaxyDynamics = true;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.galaxyInitialSpeedMax = 0.0;
        config.galaxyMaxSpeed = 1000.0;
        config.galaxyMergeRadiusFactor = 0.5;
        config.galaxyEncounterRadiusFactor = 1.0;
        World world = World::generate(topology, 39, config);
        world.galaxies().resize(2);
        Galaxy &a = world.galaxies()[0];
        Galaxy &b = world.galaxies()[1];
        a.stars.clear();
        b.stars.clear();
        a.center = {900.0, 540.0};
        a.central.position = a.center;
        a.central.type = CentralMassType::DenseCore;
        a.central.mass = 1e-6;
        a.radius = 100.0;
        a.velocity = {2.0, 0.0};
        b.center = {950.0, 540.0};
        b.central.position = b.center;
        b.central.type = CentralMassType::DenseCore;
        b.central.mass = 1e-6;
        b.radius = 100.0;
        b.velocity = {6.0, 4.0};
        SupernovaRemnant ra;
        ra.id = 700001;
        ra.position = {1000.0, 500.0};
        ra.velocity = {1.0, 2.0};
        ra.lifetime = 30.0;
        ra.radius = 10.0;
        a.remnants.push_back(ra);
        SupernovaRemnant rb;
        rb.id = 700002;
        rb.position = {1010.0, 510.0};
        rb.velocity = {-1.0, 3.0};
        rb.lifetime = 30.0;
        rb.radius = 10.0;
        b.remnants.push_back(rb);
        const Vec2 worldA = ra.velocity + a.velocity;
        const Vec2 worldB = rb.velocity + b.velocity;

        world.step();
        CHECK(world.galaxyMerges() == 1);
        CHECK(world.galaxies().size() == 1);
        if (world.galaxies().size() == 1) {
            Galaxy &merged = world.galaxies().front();
            CHECK(merged.remnants.size() == 2);
            const SupernovaRemnant *keptA = nullptr;
            const SupernovaRemnant *keptB = nullptr;
            for (const SupernovaRemnant &r : merged.remnants) {
                if (r.id == 700001) keptA = &r;
                if (r.id == 700002) keptB = &r;
            }
            CHECK(keptA != nullptr && keptB != nullptr);
            if (keptA) {
                const Vec2 worldVelocity = keptA->velocity + merged.velocity;
                CHECK_NEAR(worldVelocity.x, worldA.x, 1e-6);
                CHECK_NEAR(worldVelocity.y, worldA.y, 1e-6);
                CHECK_NEAR(keptA->position.x, 1000.0 + worldA.x * kFixedTimestepSeconds, 1e-5);
                CHECK_NEAR(keptA->position.y, 500.0 + worldA.y * kFixedTimestepSeconds, 1e-5);
            }
            if (keptB) {
                const Vec2 worldVelocity = keptB->velocity + merged.velocity;
                CHECK_NEAR(worldVelocity.x, worldB.x, 1e-6);
                CHECK_NEAR(worldVelocity.y, worldB.y, 1e-6);
                CHECK_NEAR(keptB->position.x, 1010.0 + worldB.x * kFixedTimestepSeconds, 1e-5);
                CHECK_NEAR(keptB->position.y, 510.0 + worldB.y * kFixedTimestepSeconds, 1e-5);
            }
        }
    }

    // --- A supernova never refills the dust budget ------------------------
    {
        WorldConfig budget;
        budget.enableBlackHoles = false;
        budget.minStarMass = 12.0;
        budget.maxStarMass = 12.0;
        budget.massiveStarMassThreshold = 8.0;
        budget.massiveStarLifespan = 5.0;
        budget.dust.starFormationMeanIntervalSeconds = 0.0; // no star formation
        World world = World::generate(topology, 36, budget);
        const double initialDust = world.initialDust();
        CHECK(initialDust > 0.0);
        CHECK_NEAR(world.dustRemaining(), initialDust, 1e-9);

        bool dustConstant = true;
        std::uint64_t supernovae = 0;
        for (int i = 0; i < 2000; ++i) {
            world.step();
            dustConstant = dustConstant && world.dustRemaining() == initialDust;
            supernovae += countKind(world, EventKind::StarSupernova);
            world.clearEvents();
        }
        CHECK(supernovae > 0);
        CHECK(dustConstant);
        CHECK_NEAR(world.dustRemaining(), initialDust, 0.0);
        CHECK_NEAR(world.dustConsumed(), 0.0, 0.0);
    }

    // --- Seeded runs produce identical event sequences --------------------
    {
        WorldConfig deterministic;
        deterministic.enableBlackHoles = false;
        deterministic.minStarMass = 6.0;
        deterministic.maxStarMass = 12.0;
        deterministic.massiveStarMassThreshold = 8.0;
        deterministic.massiveStarLifespan = 5.0;
        deterministic.dust.dustPerLogicalPixelSquared = 0.0;

        World a = World::generate(topology, 99, deterministic);
        World b = World::generate(topology, 99, deterministic);
        CHECK(a.stateDigest() == b.stateDigest());
        for (int i = 0; i < 2500; ++i) {
            a.step();
            b.step();
        }
        CHECK(a.stateDigest() == b.stateDigest());
        CHECK(a.supernovaCount() == b.supernovaCount());
        CHECK(a.supernovaCount() > 0);
        CHECK(sameEventSequence(a.events(), b.events()));
    }

    return gctest::report("core-supernovae");
}
