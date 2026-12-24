#pragma once

#include <cmath>

namespace galactic {

// Axis-aligned bounding rectangle of the World, in signed logical coordinates.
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

// The simulated extent and the area used to scale population and Cosmic dust.
// A client with one rectangular View can use the entire extent.
struct WorldGeometry {
    WorldBounds bounds;
    double coveredArea = 0.0;

    static WorldGeometry rectangle(double width, double height)
    {
        return {{0.0, 0.0, width, height}, width * height};
    }

    bool isValid() const
    {
        return bounds.width() > 0.0 && bounds.height() > 0.0
            && std::isfinite(bounds.area()) && coveredArea > 0.0
            && std::isfinite(coveredArea);
    }
};

} // namespace galactic
