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

    return gctest::report("core-world-sizing");
}
