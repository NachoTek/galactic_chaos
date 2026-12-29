// Ticket #82: exact Single-window Viewer replay of visible deformation.
//
// Survey seed 24301, fixed 1920x1080 World, density 1200. The production
// Viewer's native-Star Frame preparation carries Star 30420's increasing
// stretch toward central hole 2 at ticks 7900, 7908 and 7910, then the
// disrupted Star disappears at 7911 and its live debris stream is deformed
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
        CHECK(waitUntil([&]() { return viewer.tick() == tick; }, 105000));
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

    // Bound approach: Star 38721 curves toward central black hole 10; the final approach stretches toward it and is consumed at
    // tick 206.
    const QVariantList at176 = reach(176);
    const Shape boundStart = shapeOf(at176, QStringLiteral("38721"));
    const QVariantMap boundHole176 = findId(at176, QStringLiteral("10"));
    CHECK(!boundHole176.isEmpty());
    CHECK(boundStart.stretch > 1.2);
    const double boundDistance176 = checkAxis(boundStart, boundHole176);
    CHECK(boundDistance176 > boundHole176.value(QStringLiteral("radius")).toDouble());
    const QVariantList at201 = reach(201);
    const Shape boundMid = shapeOf(at201, QStringLiteral("38721"));
    const QVariantMap boundHole201 = findId(at201, QStringLiteral("10"));
    CHECK(boundMid.stretch > boundStart.stretch);
    CHECK(boundMid.narrow < boundStart.narrow);
    const double boundDistance201 = checkAxis(boundMid, boundHole201);
    CHECK(boundDistance201 < boundDistance176);
    CHECK(boundDistance201 > boundHole201.value(QStringLiteral("radius")).toDouble());
    const QVariantList at205 = reach(205);
    const Shape boundLast = shapeOf(at205, QStringLiteral("38721"));
    const QVariantMap boundHole205 = findId(at205, QStringLiteral("10"));
    CHECK(boundLast.stretch > boundMid.stretch);
    CHECK(boundLast.stretch > 3.0);
    CHECK(boundLast.narrow < 0.5);
    CHECK(boundLast.narrow < boundMid.narrow);
    const double boundDistance205 = checkAxis(boundLast, boundHole205);
    CHECK(boundDistance205 < boundDistance201);
    CHECK(boundDistance205 > boundHole205.value(QStringLiteral("radius")).toDouble());
    const QVariantList at206 = reach(206);
    CHECK(findId(at206, QStringLiteral("38721")).isEmpty());

    const QVariantList at7900 = reach(7900);
    const Shape approach = shapeOf(at7900, QStringLiteral("30420"));
    const QVariantMap hole7900 = findId(at7900, QStringLiteral("2"));
    CHECK(!hole7900.isEmpty());
    CHECK(approach.stretch > 2.0);
    CHECK(approach.narrow < 1.0);
    const double distance7900 = std::hypot(approach.x - hole7900.value(QStringLiteral("x")).toDouble(),
                                           approach.y - hole7900.value(QStringLiteral("y")).toDouble());

    const QVariantList at7908 = reach(7908);
    const Shape mid = shapeOf(at7908, QStringLiteral("30420"));
    const QVariantMap hole7908 = findId(at7908, QStringLiteral("2"));
    const double distance7908 = std::hypot(mid.x - hole7908.value(QStringLiteral("x")).toDouble(),
                                           mid.y - hole7908.value(QStringLiteral("y")).toDouble());
    CHECK(mid.stretch > approach.stretch);
    CHECK(mid.narrow < approach.narrow);
    CHECK(distance7908 < distance7900);

    const QVariantList at7910 = reach(7910);
    const Shape strongest = shapeOf(at7910, QStringLiteral("30420"));
    const QVariantMap hole7910 = findId(at7910, QStringLiteral("2"));
    const double distance7910 = std::hypot(strongest.x - hole7910.value(QStringLiteral("x")).toDouble(),
                                           strongest.y - hole7910.value(QStringLiteral("y")).toDouble());
    CHECK(strongest.stretch > mid.stretch);
    CHECK(strongest.stretch > 3.0);
    CHECK(strongest.narrow < 0.5);
    CHECK(strongest.narrow < mid.narrow);
    CHECK(distance7910 < distance7908);

    checkAxis(approach, hole7900);
    checkAxis(mid, hole7908);
    checkAxis(strongest, hole7910);

    const QVariantList at7911 = reach(7911);
    CHECK(findId(at7911, QStringLiteral("30420")).isEmpty());
    const QVariantMap hole7911 = findId(at7911, QStringLiteral("2"));
    CHECK(!hole7911.isEmpty());
    bool sawDeformedDebris = false;
    for (const QVariant &entry : at7911) {
        const QVariantMap map = entry.toMap();
        if (map.value(QStringLiteral("kind")).toString() != QStringLiteral("debris"))
            continue;
        const double stretch = map.value(QStringLiteral("stretch"), 1.0).toDouble();
        const double narrow = map.value(QStringLiteral("narrow"), 1.0).toDouble();
        if (stretch > 1.0 + 1e-12 || narrow < 1.0 - 1e-12) {
            sawDeformedDebris = true;
            const double dx = hole7911.value(QStringLiteral("x")).toDouble()
                - map.value(QStringLiteral("x")).toDouble();
            const double dy = hole7911.value(QStringLiteral("y")).toDouble()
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
