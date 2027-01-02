// Ticket #3: continuous World sizing and density across monitors.
// Synthetic topologies only; no display server involved.
#include "core/topology.h"
#include "core/world.h"
#include "test_support.h"

#include <cmath>
#include <limits>
#include <vector>

using namespace galactic;

namespace {

DisplayRect display(std::string id, double x, double y, double w, double h, double dpr = 1.0)
{
    return DisplayRect{std::move(id), x, y, w, h, dpr};
}

double expectedStarsForArea(double area, const DensityConfig &config)
{
    return std::llround(area * config.starsPerLogicalPixelSquared);
}

// Same two outputs as the layout above: a 1700x600 bounds with a 500-wide gap
// between 800x600 and 400x300 outputs; covered area is 600000, not 1020000.
Topology refreshedTopology()
{
    return Topology({display("DP-1", -400, -300, 800, 600),
                     display("DP-2", 900, 0, 400, 300)});
}

void checkRefreshedSizing(const World &world)
{
    CHECK_NEAR(world.sizing().bounds.minX, -400.0, 1e-9);
    CHECK_NEAR(world.sizing().bounds.maxX, 1300.0, 1e-9);
    CHECK_NEAR(world.sizing().bounds.minY, -300.0, 1e-9);
    CHECK_NEAR(world.sizing().bounds.maxY, 300.0, 1e-9);
    CHECK_NEAR(world.sizing().bounds.width(), 1700.0, 1e-9);
    CHECK_NEAR(world.sizing().bounds.height(), 600.0, 1e-9);
    CHECK_NEAR(world.sizing().coveredArea, 600000.0, 1e-6);
}

} // namespace

int main()
{
    const DensityConfig density;
    const double hd = 1920.0 * 1080.0;

    // --- One display -------------------------------------------------------
    {
        const Topology t({display("DP-1", 0, 0, 1920, 1080)});
        CHECK(t.isValid());
        CHECK(t.displayCount() == 1);
        const WorldBounds b = t.bounds();
        CHECK_NEAR(b.width(), 1920.0, 1e-9);
        CHECK_NEAR(b.height(), 1080.0, 1e-9);
        CHECK_NEAR(b.area(), hd, 1e-6);

        const WorldSizing s = computeWorldSizing(t, density);
        CHECK(s.expectedStars == static_cast<std::uint64_t>(expectedStarsForArea(hd, density)));
        CHECK(s.expectedStars > 0);
        CHECK(s.expectedGalaxies > 0);
    }

    // --- Two displays, side by side ----------------------------------------
    std::uint64_t twoStarCount = 0;
    {
        const Topology t({display("DP-1", 0, 0, 1920, 1080), display("DP-2", 1920, 0, 1920, 1080)});
        const WorldBounds b = t.bounds();
        CHECK_NEAR(b.width(), 3840.0, 1e-9);
        CHECK_NEAR(b.height(), 1080.0, 1e-9);
        CHECK_NEAR(b.area(), 2.0 * hd, 1e-6);
        const WorldSizing s = computeWorldSizing(t, density);
        CHECK(s.expectedStars == static_cast<std::uint64_t>(expectedStarsForArea(2.0 * hd, density)));
        twoStarCount = s.expectedStars;
    }

    // Density is constant: two identical displays carry ~2x the one-display count.
    {
        const Topology one({display("DP-1", 0, 0, 1920, 1080)});
        const WorldSizing s1 = computeWorldSizing(one, density);
        const double ratio = static_cast<double>(twoStarCount) / static_cast<double>(s1.expectedStars);
        CHECK_NEAR(ratio, 2.0, 0.06);
    }

    // --- Four displays, 2x2 -------------------------------------------------
    {
        const Topology t({display("DP-1", 0, 0, 1920, 1080),
                          display("DP-2", 1920, 0, 1920, 1080),
                          display("DP-3", 0, 1080, 1920, 1080),
                          display("DP-4", 1920, 1080, 1920, 1080)});
        const WorldBounds b = t.bounds();
        CHECK_NEAR(b.area(), 4.0 * hd, 1e-6);
        const WorldSizing s = computeWorldSizing(t, density);
        CHECK(s.expectedStars == static_cast<std::uint64_t>(expectedStarsForArea(4.0 * hd, density)));
        CHECK(s.expectedGalaxies > 1);
    }

    // --- Negative-origin output --------------------------------------------
    {
        const Topology t({display("DP-left", -1920, 0, 1920, 1080), display("DP-main", 0, 0, 1920, 1080)});
        const WorldBounds b = t.bounds();
        CHECK_NEAR(b.minX, -1920.0, 1e-9);
        CHECK_NEAR(b.maxX, 1920.0, 1e-9);
        CHECK_NEAR(b.width(), 3840.0, 1e-9);
        // A negative-origin World point maps correctly in both directions.
        double vx = 0.0;
        double vy = 0.0;
        CHECK(t.toLocal(0, -100.0, 500.0, vx, vy));
        CHECK_NEAR(vx, 1820.0, 1e-9);
        CHECK_NEAR(vy, 500.0, 1e-9);
        const Vec2 world = t.toWorld(0, vx, vy);
        CHECK_NEAR(world.x, -100.0, 1e-9);
        CHECK_NEAR(world.y, 500.0, 1e-9);
        CHECK(t.displayContaining(-100.0, 500.0) == 0);
        CHECK(t.displayContaining(100.0, 500.0) == 1);
    }

    // --- A gap between displays is inside the World but no view ------------
    {
        const Topology t({display("DP-1", 0, 0, 1920, 1080), display("DP-2", 2120, 0, 1920, 1080)});
        const WorldBounds b = t.bounds();
        CHECK_NEAR(b.width(), 4040.0, 1e-9);
        CHECK(b.contains(2000.0, 500.0)); // in the gap
        CHECK(t.displayContaining(2000.0, 500.0) == -1);
        double vx = 0.0;
        double vy = 0.0;
        CHECK(!t.toLocal(0, 2000.0, 500.0, vx, vy));
        CHECK(!t.toLocal(1, 2000.0, 500.0, vx, vy));
    }

    // --- Objects exist and move across a shared display boundary -----------
    {
        const Topology t({display("DP-1", 0, 0, 1920, 1080), display("DP-2", 1920, 0, 1920, 1080)});
        // Simulate a body moving continuously through the seam at x=1920.
        bool sawLeft = false;
        bool sawRight = false;
        for (double x = 1910.0; x <= 1930.0; x += 0.5) {
            double vx = 0.0;
            double vy = 0.0;
            const int which = t.displayContaining(x, 540.0);
            if (which == 0) {
                CHECK(t.toLocal(0, x, 540.0, vx, vy));
                CHECK_NEAR(t.toWorld(0, vx, vy).x, x, 1e-9);
                sawLeft = true;
            } else if (which == 1) {
                CHECK(t.toLocal(1, x, 540.0, vx, vy));
                CHECK_NEAR(t.toWorld(1, vx, vy).x, x, 1e-9);
                sawRight = true;
            }
            // Exactly on the shared seam the World coordinate is unchanged;
            // it is simply the edge of both views.
        }
        CHECK(sawLeft);
        CHECK(sawRight);
    }

    // --- DPR never affects simulation coordinates --------------------------
    {
        const Topology lo({display("DP-1", 0, 0, 1920, 1080, 1.0)});
        const Topology hi({display("DP-1", 0, 0, 1920, 1080, 2.0)});
        const World loWorld = World::generate(lo, 77);
        const World hiWorld = World::generate(hi, 77);
        // Same logical topology and seed => identical simulation state.
        CHECK(loWorld.stateDigest() == hiWorld.stateDigest());
        CHECK(hi.displays()[0].physicalWidth() == 3840.0);
        CHECK(hi.displays()[0].physicalHeight() == 2160.0);
        CHECK_NEAR(loWorld.galaxies()[0].stars[0].position.x,
                   hiWorld.galaxies()[0].stars[0].position.x,
                   0.0);
    }

    // --- #23: density derives from covered display area, not bounds --------
    {
        const Topology adjacent({display("DP-1", 0, 0, 1920, 1080), display("DP-2", 1920, 0, 1920, 1080)});
        // Same two displays separated by a full 1920x1080 gap.
        const Topology gapped({display("DP-1", 0, 0, 1920, 1080), display("DP-2", 3840, 0, 1920, 1080)});

        CHECK_NEAR(adjacent.coveredArea(), 2.0 * hd, 1e-6);
        CHECK_NEAR(gapped.coveredArea(), 2.0 * hd, 1e-6);
        // The World bounds still include the gap.
        CHECK_NEAR(adjacent.bounds().area(), 2.0 * hd, 1e-6);
        CHECK_NEAR(gapped.bounds().area(), 3.0 * hd, 1e-6);
        CHECK_NEAR(gapped.bounds().width(), 5760.0, 1e-9);

        const WorldSizing sideBySide = computeWorldSizing(adjacent, density);
        const WorldSizing withGap = computeWorldSizing(gapped, density);
        CHECK(sideBySide.expectedStars == withGap.expectedStars);
        CHECK(sideBySide.expectedGalaxies == withGap.expectedGalaxies);
        CHECK(sideBySide.expectedStars == static_cast<std::uint64_t>(expectedStarsForArea(2.0 * hd, density)));
        CHECK(withGap.expectedStars != static_cast<std::uint64_t>(expectedStarsForArea(3.0 * hd, density)));

        const WorldConfig config;
        const World adjacentWorld = World::generate(adjacent, 4242, config);
        const World gappedWorld = World::generate(gapped, 4242, config);
        CHECK_NEAR(adjacentWorld.initialDust(), gappedWorld.initialDust(), 0.0);
        CHECK(adjacentWorld.starCount() == gappedWorld.starCount());
        CHECK(adjacentWorld.galaxies().size() == gappedWorld.galaxies().size());
        // Different bounds still hold the two universes apart.
        CHECK(adjacentWorld.sizing().bounds.width() != gappedWorld.sizing().bounds.width());
    }

    // --- #23: overlapping (cloned) outputs are not double-counted ----------
    {
        const Topology overlapped({display("DP-1", 0, 0, 1920, 1080), display("DP-2", 960, 0, 1920, 1080)});
        CHECK_NEAR(overlapped.totalDisplayArea(), 2.0 * hd, 1e-6);
        CHECK_NEAR(overlapped.coveredArea(), 1.5 * hd, 1e-6);
        const WorldSizing s = computeWorldSizing(overlapped, density);
        CHECK(s.expectedStars == static_cast<std::uint64_t>(expectedStarsForArea(1.5 * hd, density)));

        // A mirrored clone exactly on top of the original adds no area.
        const Topology clone({display("DP-1", 0, 0, 1920, 1080), display("DP-2", 0, 0, 1920, 1080)});
        CHECK_NEAR(clone.coveredArea(), hd, 1e-6);
        const WorldSizing cloned = computeWorldSizing(clone, density);
        CHECK(cloned.expectedStars == static_cast<std::uint64_t>(expectedStarsForArea(hd, density)));
    }

    // --- #22: accepted live refresh updates engine bounds in place ---------
    {
        const Topology initial({display("DP-1", 0, 0, 800, 600)});
        WorldConfig config;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.blackHoleHorizonScale = 0.0;
        World world = World::generate(initial, 4242, config);
        for (int i = 0; i < 240; ++i) {
            world.step();
        }
        World control = world;
        const std::uint64_t digestBefore = world.stateDigest();
        const WorldGeometry geometry = refreshedTopology().worldGeometry();
        CHECK(geometry.isValid());

        CHECK(world.refreshGeometry(geometry));
        CHECK(world.stateDigest() == digestBefore);
        CHECK(world.seed() == control.seed());
        CHECK(world.tick() == control.tick());
        CHECK_NEAR(world.elapsedSeconds(), control.elapsedSeconds(), 0.0);
        CHECK(world.eventCursor() == control.eventCursor());
        CHECK(world.events().size() == control.events().size());
        CHECK(world.config().dust.starFormationMeanIntervalSeconds == 0.0);
        checkRefreshedSizing(world);

        // Existing objects keep their World state and continue the same
        // trajectory as an untouched control World.
        CHECK(!world.galaxies().empty());
        CHECK(world.galaxies().front().center.x == control.galaxies().front().center.x);
        CHECK(world.galaxies().front().center.y == control.galaxies().front().center.y);
        CHECK(world.galaxies().front().velocity.x == control.galaxies().front().velocity.x);
        CHECK(world.galaxies().front().velocity.y == control.galaxies().front().velocity.y);
        CHECK(world.starCount() == control.starCount());
        for (int i = 0; i < 5; ++i) {
            world.step();
            control.step();
        }
        CHECK(world.stateDigest() == control.stateDigest());

        // Debris escape uses the refreshed bounds immediately: one piece
        // outside the new bounds (but inside the old) escapes, one outside the
        // old bounds (but inside the new) survives.
        Debris survives;
        survives.id = 9001;
        survives.mass = 1.0;
        survives.position = {1150.0, 150.0};
        survives.lifetime = 0.0;
        Debris escapes;
        escapes.id = 9002;
        escapes.mass = 1.0;
        escapes.position = {100.0, 550.0};
        escapes.lifetime = 0.0;
        world.debris().push_back(survives);
        world.debris().push_back(escapes);
        const std::uint64_t escapedBefore = world.debrisEscapedCount();
        const std::uint64_t capturedBefore = world.debrisCapturedCount();
        world.step();
        CHECK(world.debrisEscapedCount() == escapedBefore + 1);
        CHECK(world.debrisCapturedCount() == capturedBefore);
        bool hasSurvivor = false;
        for (const Debris &piece : world.debris()) {
            if (piece.id == survives.id) {
                hasSurvivor = true;
                CHECK_NEAR(piece.position.x, survives.position.x, 1e-9);
                CHECK_NEAR(piece.position.y, survives.position.y, 1e-9);
            }
        }
        CHECK(hasSurvivor);

        // Invalid bounds, non-finite/overflowing aggregate area and sizing
        // arithmetic are rejected atomically without perturbing the World.
        const WorldSizing kept = world.sizing();
        const std::uint64_t keptDigest = world.stateDigest();
        CHECK(!world.refreshGeometry(WorldGeometry{}));
        WorldGeometry badBounds = geometry;
        badBounds.bounds.maxX = std::numeric_limits<double>::infinity();
        CHECK(!world.refreshGeometry(badBounds));
        WorldGeometry nanArea = geometry;
        nanArea.coveredArea = std::numeric_limits<double>::quiet_NaN();
        CHECK(!world.refreshGeometry(nanArea));
        WorldGeometry infArea = geometry;
        infArea.coveredArea = std::numeric_limits<double>::infinity();
        CHECK(!world.refreshGeometry(infArea));
        WorldGeometry overflowBounds = geometry;
        overflowBounds.bounds = {-1.0e308, -1.0e308, 1.0e308, 1.0e308};
        overflowBounds.coveredArea = 1.0;
        CHECK(!world.refreshGeometry(overflowBounds));
        WorldGeometry overflowArea = geometry;
        overflowArea.bounds = {0.0, 0.0, 1.0e154, 1.0e154};
        overflowArea.coveredArea = 1.0e308;
        CHECK(!world.refreshGeometry(overflowArea));
        CHECK(world.stateDigest() == keptDigest);
        CHECK(world.sizing().bounds.minX == kept.bounds.minX);
        CHECK(world.sizing().bounds.maxX == kept.bounds.maxX);
        CHECK(world.sizing().bounds.minY == kept.bounds.minY);
        CHECK(world.sizing().bounds.maxY == kept.bounds.maxY);
        CHECK_NEAR(world.sizing().coveredArea, kept.coveredArea, 0.0);
    }

    // --- #22: the refreshed geometry seeds the next cycle -------------------
    {
        const Topology initial({display("DP-1", 0, 0, 800, 600)});
        WorldConfig config;
        config.dust.dustPerLogicalPixelSquared = 1.0 / 2000.0;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.cycle.endgameDustFraction = 1.0;
        config.cycle.collapseDurationSeconds = kFixedTimestepSeconds;
        const std::uint64_t seed = 777;
        World world = World::generate(initial, seed, config);
        const double oldDust = world.initialDust();
        CHECK_NEAR(oldDust, std::round(480000.0 / 2000.0), 1e-9);

        CHECK(world.refreshGeometry(refreshedTopology().worldGeometry()));
        CHECK(world.cycleIndex() == 0);
        CHECK_NEAR(world.initialDust(), oldDust, 0.0);

        for (int i = 0; i < 10 && world.cycleIndex() == 0; ++i) {
            world.step();
        }
        CHECK(world.cycleIndex() == 1);
        CHECK(world.seed() == deriveCycleSeed(seed, 1));
        checkRefreshedSizing(world);
        CHECK_NEAR(world.initialDust(), std::round(600000.0 / 2000.0), 1e-9);
        CHECK_NEAR(world.dustRemaining(), world.initialDust(), 1e-9);
        const Event *bang = nullptr;
        for (const Event &event : world.events()) {
            if (event.kind == EventKind::BigBang) {
                bang = &event;
            }
        }
        CHECK(bang != nullptr);
        if (bang) {
            CHECK_NEAR(bang->x, 450.0, 1e-9);
            CHECK_NEAR(bang->y, 0.0, 1e-9);
            CHECK_NEAR(bang->mass, world.initialDust(), 1e-9);
            CHECK_NEAR(bang->radius, std::sqrt(1700.0 * 1700.0 + 600.0 * 600.0), 1e-6);
        }
        CHECK(world.cyclePhase() == CyclePhase::DustFilled);
        CHECK(world.starCount() > 0);
    }

    return gctest::report("core-world-sizing");
}
