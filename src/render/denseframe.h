#pragma once

#include "core/viewmodel.h"

#include <QByteArray>
#include <QVariantList>

namespace gc {

// The dense Frame split: native Star points and the ordered Canvas objects.
struct DenseFrame {
    QByteArray starPoints;
    QVariantList canvasObjects;
};

// Prepare a projected Frame for dense rendering. Every Star produces one
// native point; a Star with positive diffuse radius also stays in the Canvas
// list, while point-only Stars do not. Other objects keep their Frame order,
// followed by the Frame's clouds.
DenseFrame prepareDenseFrame(const galactic::RenderFrame &frame);

} // namespace gc
