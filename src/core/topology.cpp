#include "core/topology.h"

#include <algorithm>
#include <limits>
#include <utility>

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

double Topology::coveredArea() const
{
    if (displays_.empty()) {
        return 0.0;
    }

    // Rectangle-union area by vertical slab decomposition: split at every
    // display edge on x, then merge the y intervals of the displays that span
    // each slab. Exact, and O(n^2 log n) for the handful of real outputs.
    std::vector<double> xs;
    xs.reserve(displays_.size() * 2);
    for (const DisplayRect &d : displays_) {
        xs.push_back(d.x);
        xs.push_back(d.right());
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

    double total = 0.0;
    std::vector<std::pair<double, double>> spans;
    for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
        const double left = xs[i];
        const double right = xs[i + 1];
        if (right <= left) {
            continue;
        }
        spans.clear();
        for (const DisplayRect &d : displays_) {
            if (d.x <= left && d.right() >= right) {
                spans.emplace_back(d.y, d.bottom());
            }
        }
        if (spans.empty()) {
            continue;
        }
        std::sort(spans.begin(), spans.end());
        double covered = 0.0;
        double start = spans.front().first;
        double end = spans.front().second;
        for (std::size_t s = 1; s < spans.size(); ++s) {
            if (spans[s].first > end) {
                covered += end - start;
                start = spans[s].first;
                end = spans[s].second;
            } else {
                end = std::max(end, spans[s].second);
            }
        }
        covered += end - start;
        total += (right - left) * covered;
    }
    return total;
}

WorldGeometry Topology::worldGeometry() const
{
    if (!isValid()) {
        return {};
    }
    return {bounds(), coveredArea()};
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
