#pragma once

#include <QByteArray>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>

namespace gc {

struct StarPoint {
    double x;
    double y;
    quint8 red;
    quint8 green;
    quint8 blue;
    quint8 alpha;
    float radius = 0; // Uses the original padding bytes. Zero is a legacy point.
};

static_assert(sizeof(StarPoint) == 24);

inline void appendStarPoint(QByteArray &points, double x, double y, double radius,
                            double brightness,
                            double red, double green, double blue)
{
    const auto channel = [](double value) { return quint8(std::clamp(value, 0.0, 1.0) * 255); };
    const double alpha = std::clamp(brightness * 0.68, 0.0, 1.0);
    const StarPoint point{x, y, channel(red * alpha), channel(green * alpha),
                         channel(blue * alpha), channel(alpha), float(radius)};
    points.append(reinterpret_cast<const char *>(&point), sizeof(point));
}

// A wire map carries a visible tidal deformation when its shape fields put
// the body off round (#82).
inline bool objectHasVisibleDeformation(const QVariantMap &object)
{
    const double stretch = object.contains(QStringLiteral("stretch"))
        ? object.value(QStringLiteral("stretch")).toDouble()
        : 1.0;
    const double narrow = object.contains(QStringLiteral("narrow"))
        ? object.value(QStringLiteral("narrow")).toDouble()
        : 1.0;
    return stretch > 1.0 + 1e-12 || (narrow > 0.0 && narrow < 1.0 - 1e-12);
}

// Round stellar cores go to the native batch. Canvas paints the diffuse light
// and the stars whose tidal shapes require the deformation path.
inline void splitStarFrame(const QVariantList &objects, QByteArray &points, QVariantList &scene)
{
    points.clear();
    points.reserve(objects.size() * sizeof(StarPoint));
    scene.clear();
    for (const QVariant &entry : objects) {
        auto object = entry.toMap();
        if (object.value(QStringLiteral("kind")) == QStringLiteral("star")
            && !objectHasVisibleDeformation(object)) {
            appendStarPoint(points, object.value(QStringLiteral("x")).toDouble(),
                            object.value(QStringLiteral("y")).toDouble(),
                            object.value(QStringLiteral("radius")).toDouble(),
                            object.value(QStringLiteral("brightness")).toDouble(),
                            object.value(QStringLiteral("r")).toDouble(),
                            object.value(QStringLiteral("g")).toDouble(),
                            object.value(QStringLiteral("b")).toDouble());
            if (object.value(QStringLiteral("diffuseRadius")).toDouble() <= 0.0)
                continue;
            object.insert(QStringLiteral("nativeCore"), true);
            scene.append(object);
        } else {
            scene.append(entry);
        }
    }
}

} // namespace gc
