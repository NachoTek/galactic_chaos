#pragma once

#include "starpoints.h"

#include <cstring>
#include <vector>
#include <QQuickItem>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>

class DenseStarField : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(qreal viewZoom READ viewZoom WRITE setViewZoom NOTIFY viewZoomChanged)
public:
    explicit DenseStarField(QQuickItem *parent = nullptr) : QQuickItem(parent)
    {
        setFlag(ItemHasContents);
        setObjectName(QStringLiteral("denseStarField"));
    }

    qreal viewZoom() const { return viewZoom_; }
    void setViewZoom(qreal zoom)
    {
        if (!(zoom > 0.0) || qFuzzyCompare(viewZoom_, zoom))
            return;
        viewZoom_ = zoom;
        emit viewZoomChanged();
        update();
    }

    Q_INVOKABLE void setFrame(const QByteArray &points, qreal viewX, qreal viewY)
    {
        points_ = points;
        viewX_ = viewX;
        viewY_ = viewY;
        update();
    }

protected:
    QSGNode *updatePaintNode(QSGNode *previous, UpdatePaintNodeData *) override
    {
        if (points_.isEmpty()) {
            delete previous;
            return nullptr;
        }
        auto *node = previous;
        if (!node) {
            node = new QSGNode;
            node->appendChildNode(makeBatch(QSGGeometry::DrawPoints));
            node->appendChildNode(makeBatch(QSGGeometry::DrawTriangles));
        }
        auto *points = static_cast<QSGGeometryNode *>(node->firstChild());
        auto *discs = static_cast<QSGGeometryNode *>(points->nextSibling());
        const int count = int(points_.size() / sizeof(gc::StarPoint));
        const float viewWidth = float(width());
        const float viewHeight = float(height());
        pointVertices_.clear();
        resolvedStars_.clear();
        pointVertices_.reserve(count);
        int discVertexCount = 0;
        for (int i = 0; i < count; ++i) {
            gc::StarPoint point;
            std::memcpy(&point, points_.constData() + i * sizeof(point), sizeof(point));
            const float x = float((point.x - viewX_) * viewZoom_);
            const float y = float((point.y - viewY_) * viewZoom_);
            const float radius = float(point.radius * viewZoom_);
            const bool resolved = radius >= kResolvedRadius;
            const bool compact = radius < kDiscRadius;
            const float halo = resolved ? haloRadius(radius, point.alpha, compact) : 1.0f;
            // Same strict bounds overlap as ViewClip.js. The parent clips
            // rasterization so halos crossing a seam can paint in both Views.
            if (!(x + halo > 0 && y + halo > 0 && x - halo < viewWidth && y - halo < viewHeight))
                continue;

            if (resolved) {
                resolvedStars_.push_back({point, x, y, radius, halo, compact});
                discVertexCount += compact ? kCompactVertices : kDiscVertices;
            } else {
                const float coverage = radius > 0 ? radius / kResolvedRadius : 1.0f;
                auto *vertex = &pointVertices_.emplace_back();
                appendVertex(vertex, point, x, y, coverage);
            }
        }

        auto *pointVertex = prepareBatch(points, int(pointVertices_.size()));
        std::copy(pointVertices_.begin(), pointVertices_.end(), pointVertex);
        auto *discVertex = prepareBatch(discs, discVertexCount);
        for (const ResolvedStar &star : resolvedStars_) {
            if (star.compact)
                appendCompact(discVertex, star);
            else
                appendDisc(discVertex, star);
        }
        for (QSGGeometryNode *batch : {points, discs}) {
            batch->geometry()->markVertexDataDirty();
            batch->markDirty(QSGNode::DirtyGeometry);
        }
        return node;
    }

signals:
    void viewZoomChanged();

private:
    using Vertex = QSGGeometry::ColoredPoint2D;
    static constexpr float kResolvedRadius = 0.45f;
    static constexpr float kDiscRadius = 0.75f;
    static constexpr int kCompactVertices = 4 * 3;
    static constexpr int kDiscVertices = 8 * 9;

    static QSGGeometryNode *makeBatch(unsigned int mode)
    {
        auto *batch = new QSGGeometryNode;
        auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
        geometry->setDrawingMode(mode);
        geometry->setVertexDataPattern(QSGGeometry::StreamPattern);
        batch->setGeometry(geometry);
        batch->setFlag(QSGNode::OwnsGeometry);
        auto *material = new QSGVertexColorMaterial;
        // A dense field can produce far more than the 65535 vertices a merged
        // Qt Quick batch can address with 16-bit indices. Keep each batch
        // unmerged so it draws its non-indexed geometry directly.
        material->setFlag(QSGMaterial::NoBatching);
        batch->setMaterial(material);
        batch->setFlag(QSGNode::OwnsMaterial);
        return batch;
    }

    static Vertex *prepareBatch(QSGGeometryNode *batch, int vertexCount)
    {
        QSGGeometry *geometry = batch->geometry();
        if (geometry->vertexCount() != vertexCount)
            geometry->allocate(vertexCount);
        return geometry->vertexDataAsColoredPoint2D();
    }

    struct ResolvedStar {
        gc::StarPoint point;
        float x;
        float y;
        float radius;
        float halo;
        bool compact;
    };

    static float haloRadius(float radius, quint8 alpha, bool compact)
    {
        return compact ? radius * (1.9f + alpha / 128.0f)
                       : 1.3f * radius * (1.15f + alpha / 96.0f);
    }

    static void appendVertex(Vertex *&vertex, const gc::StarPoint &point,
                             float x, float y, float opacity)
    {
        if (opacity > 1.0f && point.alpha != 0)
            opacity = std::min(opacity, 255.0f / point.alpha);
        vertex++->set(x, y, quint8(point.red * opacity + 0.5f),
                      quint8(point.green * opacity + 0.5f), quint8(point.blue * opacity + 0.5f),
                      quint8(point.alpha * opacity + 0.5f));
    }

    static void appendCompact(Vertex *&vertex, const ResolvedStar &star)
    {
        // A four-triangle falloff keeps cores around one pixel wide distinct
        // without building a full disc. More luminous Stars spread farther.
        constexpr float ring[][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 0}};
        const float centerOpacity = 1.0f + (star.radius - kResolvedRadius) / kDiscRadius;
        for (int i = 0; i < 4; ++i) {
            appendVertex(vertex, star.point, star.x, star.y, centerOpacity);
            appendVertex(vertex, star.point, star.x + ring[i][0] * star.halo,
                         star.y + ring[i][1] * star.halo, 0.0f);
            appendVertex(vertex, star.point, star.x + ring[i + 1][0] * star.halo,
                         star.y + ring[i + 1][1] * star.halo, 0.0f);
        }
    }

    static void appendDisc(Vertex *&vertex, const ResolvedStar &star)
    {
        const auto &point = star.point;
        const float x = star.x, y = star.y;
        const float radius = 1.3f * star.radius;
        const float halo = star.halo;
        // The octagon carries the core and a transparent outer edge. The
        // luminous bodies get a wider, brighter halo through vertex blending.
        constexpr float diagonal = 0.70710678f;
        constexpr float ring[][2] = {
            {1, 0}, {diagonal, diagonal}, {0, 1}, {-diagonal, diagonal}, {-1, 0},
            {-diagonal, -diagonal}, {0, -1}, {diagonal, -diagonal}, {1, 0},
        };
        for (int i = 0; i < 8; ++i) {
            const float dx = ring[i][0], dy = ring[i][1];
            const float nx = ring[i + 1][0], ny = ring[i + 1][1];
            const float coreX = x + dx * radius, coreY = y + dy * radius;
            const float nextX = x + nx * radius, nextY = y + ny * radius;
            const float haloX = x + dx * halo, haloY = y + dy * halo;
            const float haloNextX = x + nx * halo, haloNextY = y + ny * halo;
            appendVertex(vertex, point, x, y, 1.4f);
            appendVertex(vertex, point, coreX, coreY, 0.75f);
            appendVertex(vertex, point, nextX, nextY, 0.75f);
            appendVertex(vertex, point, coreX, coreY, 0.75f);
            appendVertex(vertex, point, nextX, nextY, 0.75f);
            appendVertex(vertex, point, haloX, haloY, 0.0f);
            appendVertex(vertex, point, nextX, nextY, 0.75f);
            appendVertex(vertex, point, haloNextX, haloNextY, 0.0f);
            appendVertex(vertex, point, haloX, haloY, 0.0f);
        }
    }

    QByteArray points_;
    std::vector<Vertex> pointVertices_;
    std::vector<ResolvedStar> resolvedStars_;
    qreal viewX_ = 0;
    qreal viewY_ = 0;
    qreal viewZoom_ = 1;
};
