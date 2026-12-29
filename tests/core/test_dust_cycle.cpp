// Ticket #6: finite cosmic dust, nebulae and dust-gated star formation.
#include "core/viewmodel.h"
#include "core/world.h"
#include "test_support.h"

#include <cmath>
#include <cstddef>
#include <set>
#include <vector>

using namespace galactic;

namespace {

Topology oneDisplay()
{
    return Topology({DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0}});
}

std::size_t countEvents(const World &world, EventKind kind)
{
    std::size_t count = 0;
    for (const Event &event : world.events()) {
        if (event.kind == kind) {
            ++count;
        }
    }
    return count;
}

std::set<std::uint64_t> starIds(const World &world)
{
    std::set<std::uint64_t> ids;
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            ids.insert(star.id);
        }
    }
    return ids;
}

} // namespace

int main()
{
    const Topology topology = oneDisplay();
    // Isolate dust/formation accounting from body removal: no star-star
    // mergers, and a mass ceiling below the supernova threshold so the star
    // count only grows while this block runs.
    WorldConfig config;
    config.enableStarMergers = false;
    config.enableBlackHoles = false; // isolate dust/formation from horizon capture
    config.maxStarMass = 7.0;
    // No galaxy condensation here: this test isolates the star-formation dust
    // ledger (starter-swarm stars and the condensation cost are covered by
    // core-dust-endgame).
    config.dust.galaxyFormationMinInitialDust = 1.0e12;
    const double area = topology.bounds().area();

    // --- Seeded finite budget ---------------------------------------------
    World world = World::generate(topology, 11, config);
    const double expectedDust = std::lround(area * config.dust.dustPerLogicalPixelSquared);
    CHECK(expectedDust > 0.0);
    CHECK_NEAR(world.initialDust(), expectedDust, 1e-9);
    CHECK_NEAR(world.dustRemaining(), world.initialDust(), 1e-9);
    CHECK(world.nebulae().size() >= 1);

    double nebulaDust = 0.0;
    bool everyNebulaValid = true;
    for (const Nebula &nebula : world.nebulae()) {
        nebulaDust += nebula.dust;
        everyNebulaValid = everyNebulaValid && nebula.initialDust > 0.0 && nebula.dust > 0.0;
        everyNebulaValid = everyNebulaValid && nebula.radius > 0.0;
        everyNebulaValid = everyNebulaValid && nebula.brightness() <= 1.0 && nebula.brightness() >= 0.0;
    }
    CHECK(everyNebulaValid);
    CHECK_NEAR(nebulaDust, world.initialDust(), 1e-6);
    CHECK(world.dustConsumed() == 0.0);
    CHECK(world.starsFormed() == 0);

    const std::uint64_t initialStars = world.starCount();
    const std::set<std::uint64_t> initialIds = starIds(world);

    // --- Run: dust only ever falls, stars can appear ----------------------
    const int steps = 90000; // 750 simulation seconds
    double previousDust = world.dustRemaining();
    bool dustMonotone = true;
    bool dustNonNegative = true;
    bool starCountMonotone = true;
    std::uint64_t previousStars = world.starCount();
    std::uint64_t zeroAgeBirths = 0;
    for (int i = 0; i < steps; ++i) {
        world.step();
        const double dust = world.dustRemaining();
        dustMonotone = dustMonotone && dust <= previousDust + 1e-9;
        dustNonNegative = dustNonNegative && dust >= 0.0;
        dustMonotone = dustMonotone && dust <= world.initialDust() + 1e-9;
        starCountMonotone = starCountMonotone && world.starCount() >= previousStars;
        previousDust = dust;
        if (world.starCount() > previousStars) {
            for (const Galaxy &galaxy : world.galaxies()) {
                for (const Star &star : galaxy.stars)
                    zeroAgeBirths += star.age == 0.0;
            }
        }
        previousStars = world.starCount();
    }
    CHECK(zeroAgeBirths == world.starsFormed());
    CHECK(dustMonotone);
    CHECK(dustNonNegative);
    CHECK(starCountMonotone);

    CHECK(world.starsFormed() > 0);
    CHECK(world.starCount() == initialStars + world.starsFormed());
    CHECK(countEvents(world, EventKind::StarFormed) == world.starsFormed());

    // Formation spends real dust from the reservoir. A star normally costs
    // exactly one unit, but the final star in a nebula may be partial, so the
    // total can never exceed stars * cost and is always fully accounted for.
    CHECK(world.dustConsumed() > 0.0);
    CHECK(world.dustConsumed() <= static_cast<double>(world.starsFormed()) * config.dust.starFormationDustCost + 1e-6);
    CHECK(world.dustRemaining() < world.initialDust());

    // Star formation stays rare: bounded by the mean interval plus jitter.
    const double elapsed = world.elapsedSeconds();
    const double attempts = elapsed / config.dust.starFormationMeanIntervalSeconds;
    CHECK(static_cast<double>(world.starsFormed()) <= attempts + 8.0);
    CHECK(static_cast<double>(world.starsFormed()) < static_cast<double>(initialStars));

    // --- Stars appear with ages -------------------------------------------
    bool newStarsHaveAges = true;
    std::uint64_t newStarCount = 0;
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            if (initialIds.count(star.id) != 0) {
                continue;
            }
            ++newStarCount;
            newStarsHaveAges = newStarsHaveAges && star.age >= 0.0 && star.age <= elapsed;
            newStarsHaveAges = newStarsHaveAges && star.mass > 0.0;
        }
    }
    CHECK(newStarCount == world.starsFormed());
    CHECK(newStarsHaveAges);

    // Nebulae fade as their dust is spent.
    bool someNebulaFaded = false;
    for (const Nebula &nebula : world.nebulae()) {
        someNebulaFaded = someNebulaFaded || nebula.dust < nebula.initialDust;
        CHECK(nebula.dust >= 0.0);
    }
    CHECK(someNebulaFaded);

    // --- Dust is surfaced through the view model ---------------------------
    const RenderFrame frame = buildViewModel(world);
    CHECK_NEAR(frame.initialDust, world.initialDust(), 1e-9);
    CHECK_NEAR(frame.dustRemaining, world.dustRemaining(), 1e-9);
    CHECK(frame.dustFraction > 0.0 && frame.dustFraction < 1.0);
    CHECK(frame.clouds.size() == world.nebulae().size());

    // --- Determinism -------------------------------------------------------
    World a = World::generate(topology, 11, config);
    World b = World::generate(topology, 11, config);
    for (int i = 0; i < 5000; ++i) {
        a.step();
        b.step();
    }
    CHECK(a.stateDigest() == b.stateDigest());
    CHECK_NEAR(a.dustRemaining(), b.dustRemaining(), 0.0);
    CHECK(a.starsFormed() == b.starsFormed());

    // --- No dust means no new stars, ever ---------------------------------
    {
        WorldConfig dry = config;
        dry.dust.dustPerLogicalPixelSquared = 0.0;
        World noDust = World::generate(topology, 21, dry);
        CHECK(noDust.initialDust() == 0.0);
        CHECK(noDust.nebulae().empty());
        const std::uint64_t before = noDust.starCount();
        for (int i = 0; i < 20000; ++i) {
            noDust.step();
        }
        CHECK(noDust.starsFormed() == 0);
        CHECK(noDust.starCount() == before);
        CHECK(noDust.dustRemaining() == 0.0);
        CHECK(countEvents(noDust, EventKind::StarFormed) == 0);
    }

    // --- Depletion: all dust spent, nebulae fade out ----------------------
    {
        WorldConfig depleting = config;
        depleting.dust.dustPerLogicalPixelSquared = 1.0 / 150000.0;
        depleting.dust.starFormationDustCost = 1.0;
        depleting.dust.starFormationMeanIntervalSeconds = 2.0;
        // Explicit fixture: exercise multiple reservoirs fading together.
        depleting.dust.minNebulae = 2;
        depleting.dust.maxNebulae = 2;
        // Keep the post-depletion collapse running longer than this block so a
        // restart cannot replace the nebulae mid-measurement.
        depleting.cycle.collapseDurationSeconds = 1000.0;
        World spent = World::generate(topology, 5, depleting);
        const std::uint64_t totalDust = static_cast<std::uint64_t>(std::llround(spent.initialDust()));
        CHECK(totalDust > 0);
        CHECK(spent.nebulae().size() >= 2);

        for (int i = 0; i < 14400; ++i) {
            spent.step();
            CHECK(spent.dustRemaining() >= 0.0);
        }
        CHECK_NEAR(spent.dustRemaining(), 0.0, 1e-9);
        CHECK(spent.starsFormed() == totalDust);
        CHECK(countEvents(spent, EventKind::NebulaDepleted) == spent.nebulae().size());
        for (const Nebula &nebula : spent.nebulae()) {
            CHECK_NEAR(nebula.dust, 0.0, 1e-9);
            CHECK_NEAR(nebula.brightness(), 0.0, 1e-9);
            CHECK(nebula.depletedReported);
        }

        // Once dust is gone, no further stars form.
        const std::uint64_t formedWhenDustRanOut = spent.starsFormed();
        for (int i = 0; i < 2400; ++i) {
            spent.step();
        }
        CHECK(spent.starsFormed() == formedWhenDustRanOut);
        CHECK_NEAR(spent.dustRemaining(), 0.0, 1e-9);
    }

    return gctest::report("core-dust-cycle");
}
