#include "core/topology.h"

#include <algorithm>
#include <limits>

namespace galactic {

Topology::Topology(std::vector<DisplayRect> displays) : displays_(std::move(displays)) {}

WorldBounds Topology::bounds() const
{
    WorldBounds b;
    if (displays_.empty()) {
        return b;
    }
    b.minX = std::numeric_limits<double>::infinity();
    b.minY = std::numeric_limits<double>::infinity();
    b.maxX = -std::numeric_limits<double>::infinity();
    b.maxY = -std::numeric_limits<double>::infinity();
    for (const DisplayRect &d : displays_) {
        b.minX = std::min(b.minX, d.x);
        b.minY = std::min(b.minY, d.y);
        b.maxX = std::max(b.maxX, d.right());
        b.maxY = std::max(b.maxY, d.bottom());
    }
    return b;
}

double Topology::totalDisplayArea() const
{
    double total = 0.0;
    for (const DisplayRect &d : displays_) {
        total += d.area();
    }
    return total;
}

int Topology::displayContaining(double wx, double wy) const
{
    for (std::size_t i = 0; i < displays_.size(); ++i) {
        if (displays_[i].contains(wx, wy)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Topology::toLocal(std::size_t displayIndex, double wx, double wy, double &vx, double &vy) const
{
    if (displayIndex >= displays_.size()) {
        return false;
    }
    const DisplayRect &d = displays_[displayIndex];
    if (!d.contains(wx, wy)) {
        return false;
    }
    vx = wx - d.x;
    vy = wy - d.y;
    return true;
}

Vec2 Topology::toWorld(std::size_t displayIndex, double vx, double vy) const
{
    if (displayIndex >= displays_.size()) {
        return {};
    }
    const DisplayRect &d = displays_[displayIndex];
    return {d.x + vx, d.y + vy};
}

bool Topology::isValid() const
{
    if (displays_.empty()) {
        return false;
    }
    for (const DisplayRect &d : displays_) {
        if (d.width <= 0.0 || d.height <= 0.0 || d.devicePixelRatio <= 0.0) {
            return false;
        }
    }
    return true;
}

} // namespace galactic
