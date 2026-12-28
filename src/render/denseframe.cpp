#include "render/denseframe.h"

#include "render/starpoints.h"
#include "worldservice/simhost.h"

namespace gc {

DenseFrame prepareDenseFrame(const galactic::RenderFrame &frame)
{
    DenseFrame prepared;
    prepared.starPoints.reserve(qsizetype(frame.objects.size() * sizeof(StarPoint)));
    for (const galactic::RenderObject &object : frame.objects) {
        if (object.kind == galactic::RenderKind::Star
            && !galactic::hasVisibleTidalDeformation(object)) {
            appendStarPoint(prepared.starPoints, object.x, object.y, object.brightness,
                            object.red, object.green, object.blue);
            if (object.diffuseRadius <= 0.0)
                continue;
        }
        prepared.canvasObjects.append(objectToMap(object));
    }
    for (const galactic::RenderObject &cloud : frame.clouds)
        prepared.canvasObjects.append(objectToMap(cloud));
    return prepared;
}

} // namespace gc
