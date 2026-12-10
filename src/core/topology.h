// Continuous World sizing across monitors.
//
// The World spans the union of every enabled logical display rectangle.
// Coordinates are signed logical desktop pixels (left/top may be negative),
// and are never scaled by device pixel ratio. A gap between displays is real
// empty desktop space: no view renders it, but the World still contains it and
// objects keep moving through it.
#pragma once

#include "core/vec2.h"

#include <cstddef>
#include <string>
#include <vector>

namespace galactic {

// One enabled compositor output, in logical desktop coordinates.
struct DisplayRect {
    std::string id;
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    double devicePixelRatio = 1.0;

    double right() const { return x + width; }
    double bottom() const { return y + height; }
    double area() const { return width * height; }
    // Physical size is only ever used for rasterization, never for simulation.
    double physicalWidth() const { return width * devicePixelRatio; }
    double physicalHeight() const { return height * devicePixelRatio; }

    bool contains(double wx, double wy) const
    {
        return wx >= x && wx < right() && wy >= y && wy < bottom();
    }
};

// Axis-aligned bounding rectangle of the World, in logical desktop coordinates.
struct WorldBounds {
    double minX = 0.0;
    double minY = 0.0;
    double maxX = 0.0;
    double maxY = 0.0;

    double width() const { return maxX - minX; }
    double height() const { return maxY - minY; }
    double area() const { return width() * height(); }
    bool contains(double wx, double wy) const
    {
        return wx >= minX && wx <= maxX && wy >= minY && wy <= maxY;
    }
};

// The set of enabled displays that defines one continuous World.
class Topology {
public:
    Topology() = default;
    explicit Topology(std::vector<DisplayRect> displays);

    const std::vector<DisplayRect> &displays() const { return displays_; }
    std::size_t displayCount() const { return displays_.size(); }

    // Union bounding rectangle of all enabled display rectangles. Gaps are not
    // compressed: the World includes the empty space between displays.
    WorldBounds bounds() const;
    // Sum of the individual display areas. Overlapping (cloned/mirrored)
    // outputs are counted once per output, so this is not the covered area.
    double totalDisplayArea() const;
    // Area of the union of the display rectangles: every point covered by at
    // least one enabled output counts exactly once. Gaps are excluded and
    // overlapping outputs are not double-counted. This is the density basis
    // (#23): population scales with the screen area a user actually sees, not
    // with the gap-inflated bounding rectangle.
    double coveredArea() const;

    // Index of the display whose rectangle contains the World point, or -1.
    int displayContaining(double wx, double wy) const;

    // Map a World point into a display's local view coordinates.
    // Returns false when the point is not inside that display.
    bool toLocal(std::size_t displayIndex, double wx, double wy, double &vx, double &vy) const;
    // Inverse of toLocal: a local view point plus the display origin.
    Vec2 toWorld(std::size_t displayIndex, double vx, double vy) const;

    bool isValid() const;

private:
    std::vector<DisplayRect> displays_;
};

} // namespace galactic
