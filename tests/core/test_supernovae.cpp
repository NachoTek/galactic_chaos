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
        if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].mass != b[i].mass) {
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
        CHECK(world.starCount() == 0);               // real transition: stars gone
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
        CHECK(world.starCount() == initialStars - world.supernovaCount());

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
            std::size_t inside = 0;
            std::size_t unbound = 0;
            for (const Galaxy &galaxy : world.galaxies()) {
                for (const Star &star : galaxy.stars) {
                    if ((star.position - origin).length() > supernova.radius) {
                        continue;
                    }
                    ++inside;
                    if (orbitalEnergy(world, star.position, star.velocity) >= 0.0) {
                        ++unbound;
                    }
                }
            }
            CHECK(inside > 0);
            CHECK(unbound > 0);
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
        deterministic.minStarMass = 0.2;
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
