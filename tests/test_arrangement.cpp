// Direct behavior tests for the Qt-free Viewer Arrangement.
//
// Covers the placement rules without Qt or a Window: nearest valid placement
// (including the three-square oscillation case), deterministic ties, signed
// coordinates, live 16 px flush snapping, resize/orientation, provisional drag
// vs committed state, cancel, ids/cap and bulk-replacement validation/repair.
#include "arrangement.h"
#include "test_support.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace galactic;

namespace {

DisplayRect rect(const char *id, double x, double y, double width, double height,
                 double dpr = 1.0)
{
    return DisplayRect{id, x, y, width, height, dpr};
}

bool overlaps(const DisplayRect &a, const DisplayRect &b)
{
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

DisplayRect place(std::vector<DisplayRect> outputs, const DisplayRect &desired)
{
    outputs.push_back(desired);
    Arrangement arrangement;
    CHECK(arrangement.setOutputs(outputs).accepted);
    return arrangement.committed().back();
}

bool overlapsAny(const DisplayRect &r, const std::vector<DisplayRect> &others)
{
    for (const DisplayRect &o : others) {
        if (overlaps(r, o))
            return true;
    }
    return false;
}

bool near(double a, double b, double tol = 1.0e-9)
{
    return std::fabs(a - b) <= tol;
}

bool sameRect(const DisplayRect &a, const DisplayRect &b)
{
    return a.id == b.id && near(a.x, b.x) && near(a.y, b.y) && near(a.width, b.width)
        && near(a.height, b.height) && near(a.devicePixelRatio, b.devicePixelRatio);
}

bool sameSequence(const std::vector<DisplayRect> &a, const std::vector<DisplayRect> &b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!sameRect(a[i], b[i]))
            return false;
    }
    return true;
}

std::vector<DisplayRect> stationary(const std::vector<DisplayRect> &all, const std::string &id)
{
    std::vector<DisplayRect> out;
    for (const DisplayRect &r : all) {
        if (r.id != id)
            out.push_back(r);
    }
    return out;
}

} // namespace

int main()
{
    // A snapped drop changes the settled Arrangement only.
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 1000),
                            rect("V2", 1200, 0, 1000, 1000)}).accepted);

        const auto drag = a.dragOutput("V1", 190, 0);
        CHECK(drag.accepted && !drag.settledChanged);
        CHECK(drag.output && drag.output->x == 200);
        CHECK(drag.displayed.updated.size() == 1);
        CHECK(!drag.displayed.updated.empty()
              && sameRect(drag.displayed.updated.front(), rect("V1", 200, 0, 1000, 1000)));
        CHECK(drag.displayed.inserted.empty() && drag.displayed.removed.empty());
        CHECK(!drag.displayed.orderChanged);

        const auto repeated = a.dragOutput("V1", 194, 0);
        CHECK(repeated.accepted && !repeated.settledChanged && !repeated.displayed.changed());
        CHECK(repeated.output && repeated.output->x == 200);

        const auto drop = a.dropOutput("V1");
        CHECK(drop.accepted && drop.settledChanged);
        CHECK(drop.output && drop.output->x == 200);
        CHECK(!drop.displayed.changed());
        CHECK(a.committed().front().x == 200);

        const auto idle = a.dropOutput("V1");
        CHECK(idle.accepted && !idle.settledChanged && !idle.displayed.changed());
        CHECK(idle.output && idle.output->x == 200);
    }

    // Cancel, drag handoff and an equivalent resize all restore the old preview.
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 1000),
                            rect("V2", 1200, 0, 1000, 1000)}).accepted);
        CHECK(a.dragOutput("V1", 600, 0).accepted);
        CHECK(overlaps(a.provisional()[0], a.provisional()[1]));
        const auto cancel = a.cancelDrag("V1");
        CHECK(cancel.accepted && !cancel.settledChanged);
        CHECK(cancel.output && cancel.output->x == 0);
        CHECK(sameSequence(cancel.displayed.updated, {rect("V1", 0, 0, 1000, 1000)}));
        CHECK(!cancel.displayed.orderChanged && !a.dragging());

        CHECK(a.dragOutput("V1", 600, 0).accepted);
        const auto handoff = a.dragOutput("V2", 1600, 0);
        CHECK(handoff.accepted && !handoff.settledChanged && !handoff.displayed.orderChanged);
        CHECK(sameSequence(handoff.displayed.updated,
                           {rect("V1", 0, 0, 1000, 1000), rect("V2", 1600, 0, 1000, 1000)}));
        CHECK(a.draggingId() == "V2");

        const auto equivalent = a.resizeOutput("V1", 1000, 1000, 1.0);
        CHECK(equivalent.accepted && !equivalent.settledChanged);
        CHECK(equivalent.output && equivalent.output->id == "V1");
        CHECK(sameSequence(equivalent.displayed.updated, {rect("V2", 1200, 0, 1000, 1000)}));
        CHECK(!a.dragging() && sameSequence(a.committed(), a.provisional()));

        CHECK(a.dragOutput("V1", 600, 0).accepted);
        const auto overlapDrop = a.dropOutput("V1");
        CHECK(overlapDrop.accepted && overlapDrop.settledChanged);
        CHECK(overlapDrop.output && overlapDrop.output->x == 200);
        CHECK(sameSequence(overlapDrop.displayed.updated, {rect("V1", 200, 0, 1000, 1000)}));
        CHECK(a.committed().front().x == 200);
    }

    // --- Default Arrangement ------------------------------------------------
    {
        Arrangement a;
        CHECK(a.committed().size() == 1);
        CHECK(sameSequence(a.committed(), a.provisional()));
        CHECK(a.committed()[0].id == "V1");
        CHECK(near(a.committed()[0].x, 0.0) && near(a.committed()[0].y, 0.0));
        CHECK(near(a.committed()[0].width, 1920.0) && near(a.committed()[0].height, 1080.0));
        CHECK(!a.dragging());
    }

    // A replacement reports repaired rows by ID, independently of authoring order.
    {
        Arrangement a;
        const auto v1 = rect("V1", 0, 0, 1000, 1000);
        const auto v2 = rect("V2", 1200, 0, 1000, 1000);
        const auto old = rect("old", 2400, 0, 1000, 1000);
        CHECK(a.setOutputs({v1, v2, old}).accepted);

        const auto replacement = a.setOutputs({
            v2, rect("V2", 1200, 0, 1000, 1000), rect("", 4000, 0, 1000, 1000, 1.6),
        });
        const auto repairedV1 = rect("V1", 200, 0, 1000, 1000);
        const auto v3 = rect("V3", 4000, 0, 1000, 1000, 2.0);
        CHECK(replacement.accepted && replacement.settledChanged);
        CHECK(replacement.displayed.orderChanged);
        CHECK(sameSequence(replacement.displayed.updated, {repairedV1}));
        CHECK(sameSequence(replacement.displayed.inserted, {v3}));
        CHECK(replacement.displayed.removed == std::vector<std::string>{"old"});
        CHECK(sameSequence(a.provisional(), {v2, repairedV1, v3}));

        const auto reorder = a.setOutputs({repairedV1, v2, v3});
        CHECK(reorder.accepted && reorder.settledChanged && reorder.displayed.orderChanged);
        CHECK(reorder.displayed.inserted.empty() && reorder.displayed.updated.empty()
              && reorder.displayed.removed.empty());

        CHECK(a.dragOutput("V1", 600, 0).accepted);
        for (const auto &invalid : {a.dropOutput("V2"), a.cancelDrag("V2"),
                                   a.dragOutput("V2", std::numeric_limits<double>::infinity(), 0),
                                   a.resizeOutput("missing", 1000, 1000, 1),
                                   a.removeOutput("missing"), a.setOutputs({})}) {
            CHECK(!invalid.accepted && !invalid.settledChanged && !invalid.displayed.changed());
            CHECK(!invalid.output);
        }
        CHECK(a.draggingId() == "V1" && a.provisional().front().x == 600);
        CHECK(sameSequence(a.committed(), {repairedV1, v2, v3}));
    }

    // --- Three 1000px squares at x=0, 1200 and dragged to 600 on y=0 --------
    // The old sequential slide-out bounced between the stationary outputs
    // (1000 <-> 200) and gave up overlapping. Nearest-valid must settle above
    // them, with the above tie preferred over below.
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 1000), rect("V2", 1200, 0, 1000, 1000),
                            rect("V3", 2400, 0, 1000, 1000)}).accepted);
        CHECK(a.committed().size() == 3);

        const std::vector<DisplayRect> others = stationary(a.committed(), "V3");
        const DisplayRect desired = rect("V3", 600, 0, 1000, 1000);
        const DisplayRect placed = place(others, desired);
        CHECK(near(placed.x, 600) && near(placed.y, -1000));
        CHECK(!overlapsAny(placed, others));
        // Deterministic on repeat.
        const DisplayRect again = place(others, desired);
        CHECK(sameRect(placed, again));

        CHECK(a.dragOutput("V3", 600, 0).accepted);
        CHECK(a.dragging());
        CHECK(a.draggingId() == "V3");
        CHECK(a.committed().size() == 3);
        CHECK(near(a.committed()[2].x, 2400) && near(a.committed()[2].y, 0));
        CHECK(near(a.provisional()[2].x, 600) && near(a.provisional()[2].y, 0));
        // Overlap is allowed mid-drag.
        CHECK(overlaps(a.provisional()[2], a.provisional()[0]));

        CHECK(a.dropOutput("V3").accepted);
        CHECK(!a.dragging());
        CHECK(a.draggingId().empty());
        CHECK(sameSequence(a.committed(), a.provisional()));
        CHECK(near(a.committed()[2].x, 600) && near(a.committed()[2].y, -1000));
        CHECK(!overlapsAny(a.committed()[2], stationary(a.committed(), "V3")));
        // Stationary outputs never moved.
        CHECK(near(a.committed()[0].x, 0) && near(a.committed()[1].x, 1200));
    }

    // --- Deterministic tie order: horizontal, then left/right/above/below ---
    {
        const std::vector<DisplayRect> block = {rect("V1", 0, 0, 1000, 1000)};

        // Right and below are both 500 away; right (horizontal) wins.
        const DisplayRect right = place(
            block, rect("X", 500, 500, 1000, 1000));
        CHECK(near(right.x, 1000) && near(right.y, 500));

        // Left and below are tied; left wins.
        const DisplayRect left = place(
            block, rect("X", -500, 500, 1000, 1000));
        CHECK(near(left.x, -1000) && near(left.y, 500));

        // Right and above are tied; right (horizontal) wins.
        const DisplayRect rightAbove = place(
            block, rect("X", 500, -500, 1000, 1000));
        CHECK(near(rightAbove.x, 1000) && near(rightAbove.y, -500));

        // Vertical-only tie: above beats below.
        const DisplayRect above = place(
            block, rect("X", -1500, 0, 4000, 1000));
        CHECK(near(above.x, -1500) && near(above.y, -1000));
    }

    // --- Signed coordinates and negative-origin snapping --------------------
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", -1920, -1080, 1000, 1000)}).accepted);
        CHECK(near(a.committed()[0].x, -1920) && near(a.committed()[0].y, -1080));

        // No free clamping to 0: a drag to negative space stays negative.
        CHECK(a.dragOutput("V1", -2500, -300).accepted);
        CHECK(near(a.provisional()[0].x, -2500) && near(a.provisional()[0].y, -300));
        CHECK(a.dropOutput("V1").accepted);
        CHECK(near(a.committed()[0].x, -2500) && near(a.committed()[0].y, -300));

        // Flush snap works on a negative edge within 16 px.
        CHECK(a.setOutputs({rect("V1", -1920, 0, 1000, 1000),
                            rect("V2", 2000, 500, 1000, 1000)}).accepted);
        CHECK(a.dragOutput("V2", -925, 10).accepted);
        CHECK(near(a.provisional()[1].x, -920)); // V1 right edge at -920
        CHECK(near(a.provisional()[1].y, 0));
        CHECK(a.cancelDrag("V2").accepted);
    }

    // --- 16 px live snap, overlap allowed mid-drag, cancel restores ---------
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 1000),
                            rect("V2", -3000, 500, 1000, 1000)}).accepted);

        CHECK(a.dragOutput("V2", 1010, 12).accepted);
        CHECK(near(a.provisional()[1].x, 1000)); // snapped flush to V1 right
        CHECK(near(a.provisional()[1].y, 0));    // snapped flush to V1 top
        CHECK(near(a.committed()[1].x, -3000) && near(a.committed()[1].y, 500));

        // Just outside 16 px does not snap, and overlap is allowed provisionally.
        CHECK(a.dragOutput("V2", 1017, 17).accepted);
        CHECK(near(a.provisional()[1].x, 1017));
        CHECK(near(a.provisional()[1].y, 17));

        CHECK(a.dragOutput("V2", 500, 500).accepted);
        CHECK(overlaps(a.provisional()[1], a.provisional()[0]));
        CHECK(near(a.committed()[1].x, -3000) && near(a.committed()[1].y, 500));

        CHECK(a.cancelDrag("V2").accepted);
        CHECK(!a.dragging());
        CHECK(sameSequence(a.committed(), a.provisional()));
        CHECK(near(a.provisional()[1].x, -3000) && near(a.provisional()[1].y, 500));
        CHECK(!a.cancelDrag("V2").accepted);
        CHECK(!a.cancelDrag("missing").accepted);
    }

    // --- Drop resolves overlap to nearest valid; cancel never commits -------
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 1000),
                            rect("V2", 2000, 0, 1000, 1000)}).accepted);
        CHECK(a.dragOutput("V2", 500, 0).accepted);
        CHECK(overlaps(a.provisional()[1], a.provisional()[0]));
        CHECK(a.cancelDrag("V2").accepted);
        CHECK(near(a.committed()[1].x, 2000));

        CHECK(a.dragOutput("V2", 500, 0).accepted);
        CHECK(a.dropOutput("V2").accepted);
        CHECK(near(a.committed()[1].x, 1000)); // flush right of V1, 500 away
        CHECK(near(a.committed()[1].y, 0));
        CHECK(!overlapsAny(a.committed()[1], stationary(a.committed(), "V2")));
        CHECK(!a.dropOutput("missing").accepted);
        CHECK(!a.dragOutput("missing", 0, 0).accepted);
        CHECK(a.dropOutput("V2").accepted); // idempotent when no drag is active
    }

    // --- Resize, orientation, DPR and clamping ------------------------------
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 2000),
                            rect("V2", 1000, 0, 1000, 1000)}).accepted);
        // Swap V1 to 2000x1000: overlaps V2; left tie wins over above/below.
        CHECK(a.toggleOrientation("V1").accepted);
        CHECK(near(a.committed()[0].width, 2000));
        CHECK(near(a.committed()[0].height, 1000));
        CHECK(near(a.committed()[0].x, -1000) && near(a.committed()[0].y, 0));
        CHECK(!overlapsAny(a.committed()[0], stationary(a.committed(), "V1")));
        CHECK(near(a.committed()[1].x, 1000) && near(a.committed()[1].y, 0));

        CHECK(a.resizeOutput("V2", 100, 99999, 1.5).accepted);
        CHECK(near(a.committed()[1].width, Arrangement::kMinSize));
        CHECK(near(a.committed()[1].height, Arrangement::kMaxSize));
        CHECK(near(a.committed()[1].devicePixelRatio, 2.0));
        CHECK(!overlapsAny(a.committed()[1], stationary(a.committed(), "V2")));

        CHECK(a.resizeOutput("V2", 1000, 1000, 0.0).accepted);
        CHECK(near(a.committed()[1].devicePixelRatio, 1.0));
        CHECK(!a.resizeOutput("missing", 1000, 1000, 1.0).accepted);
        CHECK(!a.toggleOrientation("missing").accepted);

        // Orientation toggles back (width/height swap) without rotating.
        const double w = a.committed()[0].width;
        const double h = a.committed()[0].height;
        CHECK(a.toggleOrientation("V1").accepted);
        CHECK(near(a.committed()[0].width, h));
        CHECK(near(a.committed()[0].height, w));
        CHECK(!overlapsAny(a.committed()[0], stationary(a.committed(), "V1")));
    }

    // --- Add/remove, ids and cap --------------------------------------------
    {
        Arrangement a;
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 1000)}).accepted);
        for (int i = 2; i <= Arrangement::kMaxOutputs; ++i) {
            const auto created = a.addOutput();
            CHECK(created.accepted && created.settledChanged && created.displayed.orderChanged);
            CHECK(created.output && created.output->id == "V" + std::to_string(i));
            CHECK(created.displayed.inserted.size() == 1 && created.output
                  && sameRect(created.displayed.inserted.front(), *created.output));
        }
        CHECK(a.committed().size() == std::size_t(Arrangement::kMaxOutputs));
        CHECK(!a.addOutput().accepted);
        for (std::size_t i = 0; i < a.committed().size(); ++i) {
            CHECK(!overlapsAny(a.committed()[i], stationary(a.committed(), a.committed()[i].id)));
        }

        CHECK(a.removeOutput("V2").accepted);
        CHECK(a.committed().size() == 5);
        CHECK(!a.removeOutput("V2").accepted);
        const auto reused = a.addOutput();
        CHECK(reused.output && reused.output->id == "V2");
        CHECK(a.committed().size() == 6);

        while (!a.committed().empty())
            CHECK(a.removeOutput(a.committed().front().id).accepted);
        CHECK(a.committed().empty());
        CHECK(a.provisional().empty());
        const auto fresh = a.addOutput();
        CHECK(fresh.output && fresh.output->id == "V1");
    }

    // --- Bulk replacement: ids in author order, repair, cap, validation -----
    {
        Arrangement a;
        // Ids are repaired in authoring order: V1, duplicate -> V2, empty -> V3.
        CHECK(a.setOutputs({rect("V1", 0, 0, 1000, 1000),
                            rect("V1", 2000, 0, 1000, 1000),
                            rect("", 4000, 0, 1000, 1000)}).accepted);
        CHECK(a.committed().size() == 3);
        CHECK(a.committed()[0].id == "V1");
        CHECK(a.committed()[1].id == "V2");
        CHECK(a.committed()[2].id == "V3");
        CHECK(near(a.committed()[0].x, 0));
        CHECK(near(a.committed()[1].x, 2000));
        CHECK(near(a.committed()[2].x, 4000));

        // Overlaps repair in authoring order: the earlier output stays put and
        // the later one moves to its nearest valid place.
        CHECK(a.setOutputs({rect("A", 0, 0, 1000, 1000),
                            rect("B", 0, 0, 1000, 1000)}).accepted);
        CHECK(a.committed().size() == 2);
        CHECK(a.committed()[0].id == "A" && near(a.committed()[0].x, 0));
        CHECK(a.committed()[1].id == "B");
        CHECK(near(a.committed()[1].x, -1000) && near(a.committed()[1].y, 0));
        CHECK(!overlapsAny(a.committed()[1], {a.committed()[0]}));

        // More than the cap keeps the first six usable entries, in order.
        std::vector<DisplayRect> seven;
        for (int i = 1; i <= 7; ++i) {
            const std::string id = "V" + std::to_string(i);
            seven.push_back(DisplayRect{id, double((i - 1) * 1200), 0, 1000, 1000, 1});
        }
        CHECK(a.setOutputs(seven).accepted);
        CHECK(a.committed().size() == 6);
        CHECK(a.committed().back().id == "V6");
        CHECK(near(a.committed().back().x, 6000));

        // Invalid entries are skipped; negative signed coordinates survive and
        // sizes/DPR clamp/snap.
        CHECK(a.setOutputs({
            rect("bad", std::numeric_limits<double>::quiet_NaN(), 0, 1000, 1000),
            rect("zero", 0, 0, 0, 1000),
            rect("good", -1920, -1080, 10, 99999, 1.6),
        }).accepted);
        CHECK(a.committed().size() == 1);
        CHECK(a.committed()[0].id == "good");
        CHECK(near(a.committed()[0].x, -1920) && near(a.committed()[0].y, -1080));
        CHECK(near(a.committed()[0].width, Arrangement::kMinSize));
        CHECK(near(a.committed()[0].height, Arrangement::kMaxSize));
        CHECK(near(a.committed()[0].devicePixelRatio, 2.0));

        // A failed replacement leaves committed and provisional untouched.
        const std::vector<DisplayRect> before = a.committed();
        CHECK(!a.setOutputs({}).accepted);
        CHECK(!a.setOutputs({rect("x", 0, 0, -1, 1000)}).accepted);
        CHECK(sameSequence(a.committed(), before));
        CHECK(sameSequence(a.provisional(), before));
    }

    return gctest::report("viewer-arrangement-behavior");
}
