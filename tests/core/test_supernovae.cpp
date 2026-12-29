// Ticket #7: supernovae as real state transitions with stellar evolution.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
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
        other.stars.push_back(target(900102, 10.0));
        source.stars.push_back(target(900103, 25.0));
        source.stars.push_back(target(900104, 70.0));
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
        CHECK(runner.velocity.x < speed - 70.0);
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
        target.position = {960.0, 625.0};
        galaxy.stars = {progenitor, target};
        world.step();
        const RenderFrame first = buildViewModel(world);
        const auto drawn = std::find_if(first.objects.begin(), first.objects.end(),
            [&](const RenderObject &object) { return object.id == target.id; });
        CHECK(drawn != first.objects.end());
        if (drawn != first.objects.end()) {
            CHECK_NEAR(drawn->y, 565.5, 1e-5);
            const double drawnDistance = drawn->y - 546.0;
            const double rawDistance = target.position.y - progenitor.position.y;
            CHECK(rawDistance > 44.0 && drawnDistance < 44.0);
            for (int i = 0; i < 42; ++i)
                world.step();
            // The ring is just short of the projected position at 42 Ticks.
            CHECK(std::abs(galaxy.stars[1].velocity.y) < 1.0);
            world.step();
            CHECK(galaxy.stars[1].velocity.y > 60.0);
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
            neighbor.position = progenitor.position + Vec2{10.0, 0.0};
            galaxy.stars = {progenitor, neighbor};
            world.step();
            for (int i = 0; i < 36; ++i)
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
        CHECK(kick(heavy) <= 240.0);
        CHECK_NEAR(kick(heavy), kick(wideHost), 1e-12);
        CHECK(ejecta(light) > 0.0 && ejecta(light) < 8.0);
        CHECK(ejecta(heavy) > ejecta(light) && ejecta(heavy) < 12.0);
        CHECK_NEAR(ejecta(heavy), ejecta(wideHost), 1e-12);

        // Identical present-day mass can conceal different evolutionary
        // tracks. A shorter-lived progenitor has a more active core.
        const World shortLived = collapse(12.0, 80.0, true, 64, 45.0);
        CHECK(kick(shortLived) > kick(heavy));
        CHECK(kick(shortLived) <= 240.0);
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

    // --- The blast blows nearby stars away --------------------------------
    {
        WorldConfig blast;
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
