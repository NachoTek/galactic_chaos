#pragma once

#include <QVariantList>
#include <QVariantMap>

namespace gc {

inline const auto frameCanvasKey = QStringLiteral("canvasObjects");
inline const auto framePointsKey = QStringLiteral("starPoints");

// A clock advance alone leaves the previous publication intact. An invalid
// points variant means Canvas-only. A valid empty byte array is still native.
inline bool sameFrameContents(const QVariantMap &published, const QVariantList &canvasObjects,
                              const QVariant &points)
{
    return !published.isEmpty() && points == published.value(framePointsKey)
        && canvasObjects == published.value(frameCanvasKey).toList();
}

// The Canvas payload may be a QVariantList or a QJsonArray. Keep its
// representation so Qt Quick can traverse dense FD scenes as JS arrays.
inline QVariantMap makeFramePublication(qulonglong tick, const QVariant &canvas,
                                        const QVariant &points)
{
    QVariantMap frame{{frameCanvasKey, canvas}, {QStringLiteral("tick"), tick}};
    if (points.isValid())
        frame.insert(framePointsKey, points);
    return frame;
}

} // namespace gc
