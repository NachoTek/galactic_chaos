// Ticket #20: cross-display seam continuity.
//
// Two adjacent logical outputs share the edge x = 1920. A body is planted near
// the seam and stepped across it with the real core simulation and view model.
// Continuity means: one World state evaluated once, the same World coordinates
// reported by every view, and half-open per-view clipping such that the body
// belongs to exactly the view that contains it at each step.
#include "core/topology.h"
#include "core/viewmodel.h"
#include "core/world.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace galactic;

namespace {

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "seam: FAIL: %s\n", what);
    }
}

// Returns the object with the given id, or nullptr.
const RenderObject *findObject(const RenderFrame &frame, std::uint64_t id)
{
    for (const RenderObject &object : frame.objects) {
        if (object.id == id) {
            return &object;
        }
    }
    return nullptr;
}

} // namespace

int main()
{
    const Topology topology({
        DisplayRect{"L", 0.0, 0.0, 1920.0, 1080.0, 1.0},
        DisplayRect{"R", 1920.0, 0.0, 1920.0, 1080.0, 1.0},
    });
    check(topology.bounds().minX == 0.0 && topology.bounds().maxX == 3840.0,
          "union bounds cover both adjacent outputs");
    check(topology.displays()[0].right() == topology.displays()[1].x,
          "outputs are adjacent (no gap at the seam)");

    World world = World::generate(topology, 20261210);
    check(!world.galaxies().empty(), "world generated galaxies");

    // Plant a body on a fast, near-horizontal path across the shared edge.
    Star &probe = world.galaxies().front().stars.front();
    const std::uint64_t probeId = probe.id;
    probe.position = Vec2{1900.0, 540.0};
    probe.velocity = Vec2{120.0, 0.0};
    probe.mass = 1.0;
    probe.age = 0.0;

    double previousWorldX = probe.position.x;
    double lastLeftX = -1.0e9;
    bool crossed = false;
    bool leftBeforeRight = false;
    bool everInBoth = false;

    for (int step = 0; step < 120; ++step) {
        world.step();

        const RenderFrame whole = buildViewModel(world);
        const RenderFrame left = buildViewModel(world, 0);
        const RenderFrame right = buildViewModel(world, 1);

        const RenderObject *worldObject = findObject(whole, probeId);
        check(worldObject != nullptr, "probe object present in whole-world frame");
        if (!worldObject) {
            break;
        }
        const double x = worldObject->x;
        const double y = worldObject->y;

        // Continuous motion in World space: no teleport at the seam.
        check(x >= previousWorldX, "World x is monotonic across the seam");
        check(x - previousWorldX < 2.0, "World x advances continuously (no jump)");
        previousWorldX = x;

        const bool inLeftRect = x >= 0.0 && x < 1920.0 && y >= 0.0 && y < 1080.0;
        const bool inRightRect = x >= 1920.0 && x < 3840.0 && y >= 0.0 && y < 1080.0;

        const RenderObject *leftObject = findObject(left, probeId);
        const RenderObject *rightObject = findObject(right, probeId);

        // Half-open clipping: exactly the view that contains the point draws it.
        check((leftObject != nullptr) == inLeftRect, "left view clips half-open at the seam");
        check((rightObject != nullptr) == inRightRect, "right view clips half-open at the seam");
        check(!(leftObject && rightObject), "adjacent non-overlapping views never both draw it");

        // Same World position on every side: the view frames report World x/y.
        if (leftObject) {
            check(leftObject->x == x && leftObject->y == y,
                  "left view reports the same World position");
            lastLeftX = x;
        }
        if (rightObject) {
            check(rightObject->x == x && rightObject->y == y,
                  "right view reports the same World position");
            if (!crossed) {
                // Local view coordinate must be continuous with the left edge
                // at the crossing step only.
                const double localX = rightObject->x - topology.displays()[1].x;
                check(localX >= 0.0 && localX < 1.5,
                      "right local x resumes at 0 after the seam");
                if (lastLeftX > -1.0e8) {
                    check(lastLeftX < 1920.0, "body was on the left side before the seam");
                    check(rightObject->x - lastLeftX < 2.0,
                          "World position is continuous across the shared boundary");
                    crossed = true;
                    leftBeforeRight = true;
                }
            }
        }
        if (leftObject && rightObject) {
            everInBoth = true;
        }
    }

    check(crossed, "probe crossed the shared display boundary");
    check(leftBeforeRight, "probe was rendered on the left view, then the right view");
    check(!everInBoth, "no double-draw of a single World body");

    if (failures == 0) {
        std::printf("seam: OK: one World body crossed x=1920 with continuous World coordinates "
                    "and consistent half-open clipping on both views\n");
        return 0;
    }
    std::fprintf(stderr, "seam: %d failure(s)\n", failures);
    return 1;
}
