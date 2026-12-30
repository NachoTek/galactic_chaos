// runtime/viewer/arrangement.h — the Viewer's Virtual output arrangement.
//
// Arrangement is deliberately Qt-free: it owns the committed (settled)
// Arrangement and its provisional (mid-drag) copy, all as ordered
// galactic::DisplayRect values. QML gestures and ViewerWorld drive it; the
// placement rules live here so no UI path can bypass them.
//
// A settled Arrangement is overlap-free: Virtual outputs may touch at a flush
// edge or have a gap (real World space), but never rest on top of each other.
// While one output is being dragged the provisional copy may overlap the
// stationary outputs so the tile never fights the cursor; drop resolves it to
// the nearest valid placement, and cancel restores the committed Arrangement.
#pragma once

#include "core/topology.h"

#include <optional>
#include <string>
#include <vector>

namespace galactic {

class Arrangement
{
public:
    static constexpr int kMaxOutputs = 6;
    static constexpr double kMinSize = 200.0;
    static constexpr double kMaxSize = 7680.0;
    static constexpr double kSnapDistance = 16.0; // logical px, flush edges

    struct DisplayedEffects {
        // Inserts and updates carry final geometry and normalized IDs in authoring order.
        std::vector<DisplayRect> inserted;
        std::vector<DisplayRect> updated;
        std::vector<std::string> removed;
        // The ordered sequence of displayed IDs changed, including membership.
        bool orderChanged = false;

        bool changed() const
        {
            return orderChanged || !inserted.empty() || !updated.empty() || !removed.empty();
        }
    };

    struct EditResult {
        bool accepted = false;
        // Exact comparison of the ordered committed Arrangement.
        bool settledChanged = false;
        // Resulting row for an edit that returns a Virtual output to the caller.
        std::optional<DisplayRect> output;
        DisplayedEffects displayed;
    };

    // Starts with the Viewer's default single 1920x1080 Virtual output at the
    // origin ("V1", 1x DPR).
    Arrangement();

    // Committed state is the settled Arrangement (what gets saved and what
    // regenerates the World). Provisional state is what is currently shown:
    // equal to committed except during a drag, where only the dragged output
    // moves (and may overlap stationary outputs).
    const std::vector<DisplayRect> &committed() const { return committed_; }
    const std::vector<DisplayRect> &provisional() const { return provisional_; }
    bool dragging() const { return dragging_; }
    const std::string &draggingId() const { return draggingId_; }

    const DisplayRect *findCommitted(const std::string &id) const;
    const DisplayRect *findProvisional(const std::string &id) const;

    // Accepted structural edits clear any active drag. A rejected edit
    // preserves both lists and the active drag.
    EditResult addOutput();
    EditResult removeOutput(const std::string &id);
    EditResult resizeOutput(const std::string &id, double width, double height, double dpr);
    // Orientation is a width/height swap of the resolution, never a rotation.
    EditResult toggleOrientation(const std::string &id);

    // Bulk replacement (presets, layout loading). Entries are validated and
    // repaired in authoring order: ids are made unique, sizes clamp to the
    // allowed range, DPR snaps to 1 or 2, and overlaps are resolved against
    // earlier outputs using the nearest-valid rule. The list is capped at
    // kMaxOutputs. Rejects the edit when no usable output remains.
    EditResult setOutputs(const std::vector<DisplayRect> &outputs);

    // Interactive move: the first call for an output starts a provisional
    // drag from the committed state. Whole logical pixels only; the moved
    // rect snaps to stationary flush edges within kSnapDistance. Overlap is
    // allowed mid-drag; the committed state is untouched.
    EditResult dragOutput(const std::string &id, double x, double y);
    // Settle the active drag: move only the dragged output to the nearest
    // valid placement relative to the stationary committed outputs, then
    // commit it.
    EditResult dropOutput(const std::string &id);
    // Discard any provisional geometry and restore the committed Arrangement.
    EditResult cancelDrag(const std::string &id);

private:
    // Strict overlap: touching flush edges is not overlap.
    static bool overlaps(const DisplayRect &a, const DisplayRect &b);
    // Nearest flush-edge snap per axis within kSnapDistance.
    static void snapToEdges(const std::vector<DisplayRect> &stationary, DisplayRect &moved);
    // Nearest non-overlapping placement of `desired` relative to `stationary`:
    // evaluate the Cartesian product of the desired coordinates and every
    // flush-edge coordinate on each axis, reject placements overlapping any
    // stationary rect, and minimize Euclidean displacement. Equal-distance
    // ties prefer horizontal moves, then left, right, above, below.
    static DisplayRect nearestValidPlacement(const std::vector<DisplayRect> &stationary,
                                             const DisplayRect &desired);

    static double clampSize(double size);
    static std::string nextId(const std::vector<DisplayRect> &outputs);
    void syncProvisional();
    EditResult describeEdit(const std::vector<DisplayRect> &previousDisplay, bool settledChanged,
                            std::optional<DisplayRect> output = std::nullopt) const;

    std::vector<DisplayRect> committed_;
    std::vector<DisplayRect> provisional_;
    bool dragging_ = false;
    std::string draggingId_;
};

} // namespace galactic
