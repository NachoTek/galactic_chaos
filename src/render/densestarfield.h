#pragma once

#include "starpoints.h"

#include <cstring>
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
        auto *node = static_cast<QSGGeometryNode *>(previous);
        if (!node) {
            node = new QSGGeometryNode;
            auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
            geometry->setDrawingMode(QSGGeometry::DrawPoints);
            geometry->setVertexDataPattern(QSGGeometry::StreamPattern);
            node->setGeometry(geometry);
            node->setFlag(QSGNode::OwnsGeometry);
            node->setMaterial(new QSGVertexColorMaterial);
            node->setFlag(QSGNode::OwnsMaterial);
        }

        const int count = int(points_.size() / sizeof(gc::StarPoint));
        QSGGeometry *geometry = node->geometry();
        if (geometry->vertexCount() != count)
            geometry->allocate(count);
        auto *vertex = geometry->vertexDataAsColoredPoint2D();
        for (int i = 0; i < count; ++i) {
            gc::StarPoint point;
            std::memcpy(&point, points_.constData() + i * sizeof(point), sizeof(point));
            vertex++->set(float((point.x - viewX_) * viewZoom_),
                          float((point.y - viewY_) * viewZoom_),
                          point.red, point.green, point.blue, point.alpha);
        }
        geometry->markVertexDataDirty();
        node->markDirty(QSGNode::DirtyGeometry);
        return node;
    }

signals:
    void viewZoomChanged();

private:
    QByteArray points_;
    qreal viewX_ = 0;
    qreal viewY_ = 0;
    qreal viewZoom_ = 1;
};
