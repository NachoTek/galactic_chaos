// Swept event-horizon crossing in World units.
//
// One geometry rule serves every body that can cross a black hole horizon:
// a point moving from `start` to `end` relative to a horizon center is
// consumed when it starts inside or on the circle, or when its swept segment
// intersects the circle. A fast crossing whose endpoints are both outside the
// horizon is therefore still resolved. Exact contact counts as a hit.
#pragma once

#include "core/vec2.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace galactic {

struct HorizonCrossing {
    bool hit = false;
    double t = 0.0; // Earliest parameter in [0, 1] along the segment.
    Vec2 point;     // First contact / inside-start position.
};

// Swept crossing against a circle of `radius` centered at the origin.
inline HorizonCrossing horizonCrossing(const Vec2 &start, const Vec2 &end, double radius)
{
    HorizonCrossing result;
    if (!(radius > 0.0) || !std::isfinite(radius) || !std::isfinite(start.x)
        || !std::isfinite(start.y) || !std::isfinite(end.x) || !std::isfinite(end.y)) {
        return result;
    }

    // Work in long double and use the closest-point form rather than the
    // textbook quadratic discriminant. Near exact tangency the discriminant
    // cancels catastrophically (b*b - 4*a*c can land just below zero for a
    // segment that really does touch the circle). The projection form keeps
    // the perpendicular distance explicit, so exact contact stays a hit while
    // a genuine near miss remains a miss.
    const long double sx = static_cast<long double>(start.x);
    const long double sy = static_cast<long double>(start.y);
    const long double ex = static_cast<long double>(end.x);
    const long double ey = static_cast<long double>(end.y);
    const long double r = static_cast<long double>(radius);
    const long double r2 = r * r;
    const long double s2 = sx * sx + sy * sy;

    const long double dx = ex - sx;
    const long double dy = ey - sy;
    const long double len2 = dx * dx + dy * dy;
    const long double e2 = ex * ex + ey * ey;
    const long double scale = std::max({r2, s2, e2, len2, 1e-300L});
    const long double tolerance = 64.0L * std::numeric_limits<long double>::epsilon() * scale;

    if (s2 <= r2 + tolerance) {
        result.hit = true;
        result.t = 0.0;
        result.point = start;
        return result;
    }
    if (!(len2 > 0.0L)) {
        return result;
    }

    // Parameter of the point on the supporting line nearest the origin.
    const long double along = sx * dx + sy * dy;
    const long double tClosest = -along / len2;
    if (tClosest < 0.0L) {
        // Start is outside and the segment moves away from the circle.
        return result;
    }
    const long double closestX = sx + dx * tClosest;
    const long double closestY = sy + dy * tClosest;
    const long double perpendicular2 = closestX * closestX + closestY * closestY;
    if (perpendicular2 > r2 + tolerance) {
        return result;
    }

    const long double halfChord2 = std::max(r2 - perpendicular2, 0.0L);
    long double entry = tClosest - std::sqrt(halfChord2 / len2);
    if (entry < 0.0L) {
        entry = 0.0L;
    }
    if (entry > 1.0L) {
        if (e2 <= r2 + tolerance) {
            entry = 1.0L;
        } else {
            return result;
        }
    }

    result.hit = true;
    result.t = static_cast<double>(std::clamp(entry, 0.0L, 1.0L));
    const long double px = sx + dx * entry;
    const long double py = sy + dy * entry;
    result.point = {static_cast<double>(px), static_cast<double>(py)};
    return result;
}

// Convenience form with an explicit center.
inline HorizonCrossing horizonCrossing(const Vec2 &start, const Vec2 &end,
                                       const Vec2 &center, double radius)
{
    HorizonCrossing result = horizonCrossing(start - center, end - center, radius);
    if (result.hit) {
        result.point += center;
    }
    return result;
}

// Static point containment with the same long-double tolerance as the swept
// rule. Callers with a cheap double-precision bounding rejection can use this
// only for nearby candidates so exact contact stays a hit.
inline bool pointInsideHorizon(const Vec2 &point, const Vec2 &center, double radius)
{
    if (!(radius > 0.0) || !std::isfinite(radius) || !std::isfinite(point.x)
        || !std::isfinite(point.y) || !std::isfinite(center.x) || !std::isfinite(center.y)) {
        return false;
    }
    const long double dx = static_cast<long double>(point.x) - static_cast<long double>(center.x);
    const long double dy = static_cast<long double>(point.y) - static_cast<long double>(center.y);
    const long double d2 = dx * dx + dy * dy;
    const long double r = static_cast<long double>(radius);
    const long double r2 = r * r;
    const long double scale = std::max({r2, d2, 1e-300L});
    const long double tolerance = 64.0L * std::numeric_limits<long double>::epsilon() * scale;
    return d2 <= r2 + tolerance;
}

} // namespace galactic
