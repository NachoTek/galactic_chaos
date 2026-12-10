// Ticket #3: continuous World sizing and density across monitors.
// Synthetic topologies only; no display server involved.
#include "core/topology.h"
#include "core/world.h"
#include "test_support.h"

#include <cmath>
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
        CHECK(adjacentWorld.topology().bounds().width() != gappedWorld.topology().bounds().width());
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

    return gctest::report("core-world-sizing");
}
