// Single-window object inspector contract (Forgejo #61).
//
// The inspector tracks one selected object through the World's published
// state, exposes its available physical details, and follows it on demand.
// When the object disappears, its last known details stay visible, it is
// marked gone and follow is released. Object identity includes the run and
// Cycle so a reused id in a later Cycle never reattaches the inspector.
#include "core/viewmodel.h"
#include "core/world.h"
#include "objectinspector.h"
#include "test_support.h"

#include <QCoreApplication>
#include <QString>
#include <QVariantMap>

using namespace galactic;

namespace {

WorldGeometry singleWindowGeometry()
{
    return WorldGeometry::rectangle(1920, 1080);
}

bool findStar(const World &world, std::uint64_t id, Star *out)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        for (const Star &star : galaxy.stars) {
            if (star.id != id)
                continue;
            if (out)
                *out = star;
            return true;
        }
    }
    return false;
}

std::uint64_t firstStarId(const World &world)
{
    for (const Galaxy &galaxy : world.galaxies()) {
        if (!galaxy.stars.empty())
            return galaxy.stars.front().id;
    }
    return 0;
}

bool hasRenderedId(const World &world, std::uint64_t id)
{
    const RenderFrame frame = buildViewModel(world);
    for (const RenderObject &object : frame.objects) {
        if (object.id == id)
            return true;
    }
    for (const RenderObject &object : frame.clouds) {
        if (object.id == id)
            return true;
    }
    return false;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // --- Select and follow a Star while the World advances -----------------
    {
        const WorldConfig config;
        World world = World::generate(singleWindowGeometry(), 24301, config);
        const std::uint64_t starId = firstStarId(world);
        CHECK(starId != 0);
        Star before;
        CHECK(findStar(world, starId, &before));

        ViewerObjectInspector inspector;
        CHECK(!inspector.hasSelection());
        inspector.sync(world, 7);
        CHECK(inspector.selectObject(QString::number(starId)));
        CHECK(inspector.hasSelection());
        CHECK(inspector.selectedId() == QString::number(starId));
        CHECK(inspector.selectedKind() == QStringLiteral("star"));
        CHECK(!inspector.gone());
        CHECK(!inspector.following());

        QVariantMap details = inspector.details();
        CHECK(details.value(QStringLiteral("id")).toString() == QString::number(starId));
        CHECK(details.value(QStringLiteral("kind")).toString() == QStringLiteral("star"));
        CHECK(details.value(QStringLiteral("x")).toDouble() == before.position.x);
        CHECK(details.value(QStringLiteral("y")).toDouble() == before.position.y);
        CHECK(details.value(QStringLiteral("hasMass")).toBool());
        CHECK(details.value(QStringLiteral("mass")).toDouble() == before.mass);
        CHECK(details.value(QStringLiteral("hasVelocity")).toBool());
        CHECK(details.value(QStringLiteral("vx")).toDouble() == before.velocity.x);
        CHECK(details.value(QStringLiteral("vy")).toDouble() == before.velocity.y);
        CHECK(details.value(QStringLiteral("massive")).toBool()
              == (before.lifeExpectancy > 0.0));

        CHECK(inspector.toggleFollow());
        CHECK(inspector.following());

        world.step();
        CHECK(inspector.sync(world, 7));
        Star after;
        CHECK(findStar(world, starId, &after));
        details = inspector.details();
        CHECK(details.value(QStringLiteral("x")).toDouble() == after.position.x);
        CHECK(details.value(QStringLiteral("y")).toDouble() == after.position.y);
        CHECK(details.value(QStringLiteral("vx")).toDouble() == after.velocity.x);
        CHECK(details.value(QStringLiteral("vy")).toDouble() == after.velocity.y);
        CHECK(!inspector.gone());
        CHECK(inspector.following());

        CHECK(inspector.setFollowing(false));
        CHECK(!inspector.following());
    }

    // --- Other inspectable kinds expose their available state --------------
    {
        const WorldConfig config;
        World world = World::generate(singleWindowGeometry(), 24301, config);
        CHECK(!world.galaxies().empty());
        CHECK(!world.nebulae().empty());
        const Galaxy &galaxy = world.galaxies().front();
        const Nebula &nebula = world.nebulae().front();

        ViewerObjectInspector inspector;
        inspector.sync(world, 1);
        CHECK(inspector.selectObject(QString::number(galaxy.central.id)));
        CHECK(inspector.selectedKind() == QStringLiteral("central"));
        QVariantMap details = inspector.details();
        CHECK(details.value(QStringLiteral("x")).toDouble() == galaxy.central.position.x);
        CHECK(details.value(QStringLiteral("y")).toDouble() == galaxy.central.position.y);
        CHECK(details.value(QStringLiteral("hasVelocity")).toBool());
        CHECK(details.value(QStringLiteral("vx")).toDouble() == galaxy.velocity.x);
        CHECK(details.value(QStringLiteral("vy")).toDouble() == galaxy.velocity.y);
        CHECK(details.value(QStringLiteral("mass")).toDouble() == galaxy.central.mass);
        CHECK(details.value(QStringLiteral("centralType")).toString().length() > 0);
        CHECK(details.value(QStringLiteral("starCount")).toULongLong()
              == galaxy.stars.size());
        CHECK(details.value(QStringLiteral("galaxyName")).toString()
              == QString::fromStdString(galaxy.name));

        CHECK(inspector.selectObject(QString::number(nebula.id)));
        CHECK(inspector.selectedKind() == QStringLiteral("nebula"));
        details = inspector.details();
        CHECK(details.value(QStringLiteral("x")).toDouble() == nebula.position.x);
        CHECK(details.value(QStringLiteral("y")).toDouble() == nebula.position.y);
        CHECK(!details.value(QStringLiteral("hasVelocity")).toBool());
        CHECK(details.value(QStringLiteral("hasMass")).toBool());
        CHECK(details.value(QStringLiteral("mass")).toDouble() == nebula.dust);
        CHECK(details.value(QStringLiteral("dust")).toDouble() == nebula.dust);
        CHECK(details.value(QStringLiteral("initialDust")).toDouble()
              == nebula.initialDust);
    }

    // --- Disappearance keeps last known details and releases follow -------
    {
        WorldConfig config;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.massiveStarMassThreshold = 0.01;
        config.massiveStarLifespan = 0.001;
        config.enableBlackHoles = false;
        config.enableStarMergers = false;
        config.enableGalaxyDynamics = false;
        World world = World::generate(singleWindowGeometry(), 4242, config);
        const std::uint64_t starId = firstStarId(world);
        CHECK(starId != 0);

        ViewerObjectInspector inspector;
        inspector.sync(world, 9);
        CHECK(inspector.selectObject(QString::number(starId)));
        CHECK(inspector.toggleFollow());
        const QVariantMap lastDetails = inspector.details();

        world.step();
        CHECK(world.cycleIndex() == 0);
        CHECK(!findStar(world, starId, nullptr));
        CHECK(inspector.sync(world, 9));
        CHECK(inspector.gone());
        CHECK(!inspector.following());
        CHECK(inspector.hasSelection());
        CHECK(inspector.details() == lastDetails);

        // Staying gone keeps the last known details visible.
        world.step();
        inspector.sync(world, 9);
        CHECK(inspector.gone());
        CHECK(!inspector.following());
        CHECK(inspector.details() == lastDetails);
    }

    // --- A later Cycle reusing the id cannot reattach the inspector --------
    {
        WorldConfig config;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.enableBlackHoles = false;
        config.enableStarMergers = false;
        config.enableGalaxyDynamics = false;
        config.cycle.endgameDustFraction = 1.0;
        config.cycle.collapseDurationSeconds = kFixedTimestepSeconds;
        World world = World::generate(singleWindowGeometry(), 777, config);
        const RenderFrame frame = buildViewModel(world);
        CHECK(!frame.objects.empty());
        const std::uint64_t reusedId = frame.objects.front().id;
        CHECK(hasRenderedId(world, reusedId));

        ViewerObjectInspector inspector;
        inspector.sync(world, 3);
        CHECK(inspector.selectObject(QString::number(reusedId)));
        CHECK(inspector.toggleFollow());
        const QVariantMap lastDetails = inspector.details();
        CHECK(lastDetails.value(QStringLiteral("cycle")).toULongLong() == 0);

        world.step();
        CHECK(world.cycleIndex() == 1);
        CHECK(hasRenderedId(world, reusedId));
        CHECK(inspector.sync(world, 3));
        CHECK(inspector.gone());
        CHECK(!inspector.following());
        CHECK(inspector.details() == lastDetails);

        world.step();
        CHECK(world.cycleIndex() == 2);
        CHECK(hasRenderedId(world, reusedId));
        inspector.sync(world, 3);
        CHECK(inspector.gone());
        CHECK(!inspector.following());
        CHECK(inspector.details() == lastDetails);

        // An explicit new selection in the new Cycle is allowed and accurate.
        CHECK(inspector.selectObject(QString::number(reusedId)));
        CHECK(!inspector.gone());
        CHECK(inspector.details().value(QStringLiteral("cycle")).toULongLong() == 2);
    }

    // --- A new run clears the selection and follow -------------------------
    {
        const WorldConfig config;
        World first = World::generate(singleWindowGeometry(), 11, config);
        World second = World::generate(singleWindowGeometry(), 12, config);
        ViewerObjectInspector inspector;
        inspector.sync(first, 1);
        CHECK(inspector.selectObject(QString::number(firstStarId(first))));
        CHECK(inspector.toggleFollow());
        CHECK(inspector.following());
        CHECK(inspector.sync(second, 2));
        CHECK(!inspector.hasSelection());
        CHECK(!inspector.following());
        CHECK(!inspector.gone());
        CHECK(inspector.details().isEmpty());
    }

    return gctest::report("viewer-object-inspector");
}
