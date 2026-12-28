// Ticket #82: exact Single-window Viewer replay of visible deformation.
//
// Survey seed 24301, fixed 1920x1080 World, density 1200. The production
// Viewer's native-Star Frame preparation carries Star 12643's increasing
// stretch toward roaming hole 41485 at ticks 2340, 2345 and 2349, then the
// disrupted Star disappears at 2350 and its live debris stream is deformed
// along the same radial direction.
#include "core/visualscene.h"
#include "test_support.h"
#include "viewerworld.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QString>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
#include <cstdint>
#include <functional>

using namespace galactic;

namespace {

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (predicate())
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return predicate();
}

QVariantMap findId(const QVariantList &list, const QString &id)
{
    for (const QVariant &entry : list) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("id")).toString() == id)
            return map;
    }
    return {};
}

struct Shape {
    double x = 0.0;
    double y = 0.0;
    double stretch = 1.0;
    double narrow = 1.0;
    double angle = 0.0;
};

Shape shapeOf(const QVariantList &objects, const QString &id)
{
    const QVariantMap map = findId(objects, id);
    Shape shape;
    shape.x = map.value(QStringLiteral("x")).toDouble();
    shape.y = map.value(QStringLiteral("y")).toDouble();
    shape.stretch = map.value(QStringLiteral("stretch"), 1.0).toDouble();
    shape.narrow = map.value(QStringLiteral("narrow"), 1.0).toDouble();
    shape.angle = map.value(QStringLiteral("stretchAngle"), 0.0).toDouble();
    return shape;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    if (!stateDir.isValid())
        return gctest::report("viewer-deformation-replay");
    const QByteArray previousStateHome = qgetenv("XDG_STATE_HOME");
    qputenv("XDG_STATE_HOME", stateDir.path().toUtf8());

    ViewerWorld viewer(ViewerWorld::Mode::SingleWindow);
    viewer.setSeed(24301);
    viewer.setVisualScene(VisualScene::Survey, 1200);
    viewer.setSpeed(60.0);
    CHECK(viewer.nativeStars());
    CHECK(viewer.sceneName() == QStringLiteral("survey"));
    CHECK(viewer.density() == 1200);
    CHECK(viewer.tick() == 0);

    const auto reach = [&](std::uint64_t tick) {
        CHECK(viewer.runToTick(tick));
        CHECK(waitUntil([&]() { return viewer.tick() == tick; }, 30000));
        return viewer.objects();
    };

    const auto checkAxis = [](const Shape &shape, const QVariantMap &hole) {
        const double dx = hole.value(QStringLiteral("x")).toDouble() - shape.x;
        const double dy = hole.value(QStringLiteral("y")).toDouble() - shape.y;
        const double d = std::max(std::hypot(dx, dy), 1e-12);
        CHECK_NEAR(std::cos(shape.angle), dx / d, 1e-9);
        CHECK_NEAR(std::sin(shape.angle), dy / d, 1e-9);
        return d;
    };

    // Direct plunge: Star 32375 falls into the central black hole 10 and is
    // consumed on its horizon at tick 11.
    const QVariantList at0 = viewer.objects();
    const Shape directStart = shapeOf(at0, QStringLiteral("32375"));
    const QVariantMap directHole0 = findId(at0, QStringLiteral("10"));
    CHECK(!directHole0.isEmpty());
    CHECK(directStart.stretch > 2.0);
    CHECK(directStart.narrow < 0.8);
    const double directDistance0 = checkAxis(directStart, directHole0);
    CHECK(directDistance0 > directHole0.value(QStringLiteral("radius")).toDouble());
    const QVariantList at10 = reach(10);
    const Shape directLast = shapeOf(at10, QStringLiteral("32375"));
    const QVariantMap directHole10 = findId(at10, QStringLiteral("10"));
    CHECK(!directHole10.isEmpty());
    CHECK(directLast.stretch > directStart.stretch);
    CHECK(directLast.narrow < directStart.narrow);
    const double directDistance10 = checkAxis(directLast, directHole10);
    CHECK(directDistance10 < directDistance0);
    CHECK(directDistance10 > directHole10.value(QStringLiteral("radius")).toDouble());
    const QVariantList at11 = reach(11);
    CHECK(findId(at11, QStringLiteral("32375")).isEmpty());

    // Bound approach: Star 21659 makes repeated curved passes around central
    // black hole 6; the final approach stretches toward it and is consumed at
    // tick 530.
    const QVariantList at500 = reach(500);
    const Shape boundStart = shapeOf(at500, QStringLiteral("21659"));
    const QVariantMap boundHole500 = findId(at500, QStringLiteral("6"));
    CHECK(!boundHole500.isEmpty());
    CHECK(boundStart.stretch > 1.2);
    const double boundDistance500 = checkAxis(boundStart, boundHole500);
    CHECK(boundDistance500 > boundHole500.value(QStringLiteral("radius")).toDouble());
    const QVariantList at525 = reach(525);
    const Shape boundMid = shapeOf(at525, QStringLiteral("21659"));
    const QVariantMap boundHole525 = findId(at525, QStringLiteral("6"));
    CHECK(boundMid.stretch > boundStart.stretch);
    CHECK(boundMid.narrow < boundStart.narrow);
    const double boundDistance525 = checkAxis(boundMid, boundHole525);
    CHECK(boundDistance525 < boundDistance500);
    CHECK(boundDistance525 > boundHole525.value(QStringLiteral("radius")).toDouble());
    const QVariantList at529 = reach(529);
    const Shape boundLast = shapeOf(at529, QStringLiteral("21659"));
    const QVariantMap boundHole529 = findId(at529, QStringLiteral("6"));
    CHECK(boundLast.stretch > boundMid.stretch);
    CHECK(boundLast.stretch > 3.0);
    CHECK(boundLast.narrow < 0.5);
    CHECK(boundLast.narrow < boundMid.narrow);
    const double boundDistance529 = checkAxis(boundLast, boundHole529);
    CHECK(boundDistance529 < boundDistance525);
    CHECK(boundDistance529 > boundHole529.value(QStringLiteral("radius")).toDouble());
    const QVariantList at530 = reach(530);
    CHECK(findId(at530, QStringLiteral("21659")).isEmpty());

    const QVariantList at2340 = reach(2340);
    const Shape approach = shapeOf(at2340, QStringLiteral("12643"));
    const QVariantMap hole2340 = findId(at2340, QStringLiteral("41485"));
    CHECK(!hole2340.isEmpty());
    CHECK(approach.stretch > 2.0);
    CHECK(approach.narrow < 1.0);
    const double distance2340 = std::hypot(approach.x - hole2340.value(QStringLiteral("x")).toDouble(),
                                           approach.y - hole2340.value(QStringLiteral("y")).toDouble());

    const QVariantList at2345 = reach(2345);
    const Shape mid = shapeOf(at2345, QStringLiteral("12643"));
    const QVariantMap hole2345 = findId(at2345, QStringLiteral("41485"));
    const double distance2345 = std::hypot(mid.x - hole2345.value(QStringLiteral("x")).toDouble(),
                                           mid.y - hole2345.value(QStringLiteral("y")).toDouble());
    CHECK(mid.stretch > approach.stretch);
    CHECK(mid.narrow < approach.narrow);
    CHECK(distance2345 < distance2340);

    const QVariantList at2349 = reach(2349);
    const Shape strongest = shapeOf(at2349, QStringLiteral("12643"));
    const QVariantMap hole2349 = findId(at2349, QStringLiteral("41485"));
    const double distance2349 = std::hypot(strongest.x - hole2349.value(QStringLiteral("x")).toDouble(),
                                           strongest.y - hole2349.value(QStringLiteral("y")).toDouble());
    CHECK(strongest.stretch > mid.stretch);
    CHECK(strongest.stretch > 3.0);
    CHECK(strongest.narrow < 0.5);
    CHECK(strongest.narrow < mid.narrow);
    CHECK(distance2349 < distance2345);

    checkAxis(approach, hole2340);
    checkAxis(mid, hole2345);
    checkAxis(strongest, hole2349);

    const QVariantList at2350 = reach(2350);
    CHECK(findId(at2350, QStringLiteral("12643")).isEmpty());
    const QVariantMap hole2350 = findId(at2350, QStringLiteral("41485"));
    CHECK(!hole2350.isEmpty());
    bool sawDeformedDebris = false;
    for (const QVariant &entry : at2350) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("kind")).toString() != QStringLiteral("debris"))
            continue;
        const double stretch = map.value(QStringLiteral("stretch"), 1.0).toDouble();
        const double narrow = map.value(QStringLiteral("narrow"), 1.0).toDouble();
        if (stretch > 1.0 + 1e-12 || narrow < 1.0 - 1e-12) {
            sawDeformedDebris = true;
            const double dx = hole2350.value(QStringLiteral("x")).toDouble()
                - map.value(QStringLiteral("x")).toDouble();
            const double dy = hole2350.value(QStringLiteral("y")).toDouble()
                - map.value(QStringLiteral("y")).toDouble();
            const double d = std::max(std::hypot(dx, dy), 1e-12);
            const double angle = map.value(QStringLiteral("stretchAngle")).toDouble();
            CHECK_NEAR(std::cos(angle), dx / d, 1e-9);
            CHECK_NEAR(std::sin(angle), dy / d, 1e-9);
        }
    }
    CHECK(sawDeformedDebris);
    CHECK(!viewer.starPoints().isEmpty());

    if (previousStateHome.isEmpty())
        qunsetenv("XDG_STATE_HOME");
    else
        qputenv("XDG_STATE_HOME", previousStateHome);
    return gctest::report("viewer-deformation-replay");
}
