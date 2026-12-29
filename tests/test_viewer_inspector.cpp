// Single-window object inspector contract (Forgejo #61).
//
// The inspector tracks one selected object through the World's published
// state, exposes its available physical details, and follows it on demand.
// When the object disappears, its last known details stay visible, it is
// marked gone and follow is released. Object identity includes the run and
// Cycle so a reused id in a later Cycle never reattaches the inspector.
#include "core/viewmodel.h"
#include "core/visualscene.h"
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

    // A one-solar-mass Star early in life has solar radius, luminosity and
    // temperature. The inspector reports the same properties as its light.
    {
        WorldConfig config;
        config.minStarMass = 1.0;
        config.maxStarMass = 1.0;
        World world = World::generate(singleWindowGeometry(), 24301, config);
        const auto &stars = world.galaxies().front().stars;
        const Star &star = *std::min_element(stars.begin(), stars.end(),
            [](const Star &a, const Star &b) { return a.age < b.age; });
        ViewerObjectInspector inspector;
        inspector.sync(world, 7);
        CHECK(inspector.selectObject(QString::number(star.id)));
        const QVariantMap details = inspector.details();
        CHECK(details.value(QStringLiteral("stellarClass")).toString() == QStringLiteral("Sun-like"));
        CHECK(details.value(QStringLiteral("lifeStage")).toString() == QStringLiteral("Main sequence"));
        CHECK(details.value(QStringLiteral("age")).toDouble() == star.age);
        CHECK_NEAR(details.value(QStringLiteral("radius")).toDouble(), 1.0, 1e-9);
        CHECK_NEAR(details.value(QStringLiteral("luminosity")).toDouble(), 1.0, 1e-9);
        CHECK_NEAR(details.value(QStringLiteral("surfaceTemperature")).toDouble(), 5772.0, 1e-9);
    }

    // A late giant stays selected through a quiet transition and cools in orbit.
    {
        WorldConfig config;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.enableBlackHoles = false;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        World world = World::generate(singleWindowGeometry(), 4242, config);
        Galaxy &galaxy = world.galaxies().front();
        world.galaxies().resize(1);
        galaxy.stars.resize(1);
        Star &star = galaxy.stars.front();
        const auto starId = star.id;
        star.mass = 1.0;
        star.lifeExpectancy = 0.0;
        star.age = 14000.0 - 0.5 * kFixedTimestepSeconds;
        const double dust = world.dustRemaining();
        const auto cursor = world.eventCursor();

        ViewerObjectInspector inspector;
        inspector.sync(world, 1);
        CHECK(inspector.selectObject(QString::number(starId)));
        CHECK(inspector.toggleFollow());
        const QVariantMap giant = inspector.details();
        CHECK(giant.value(QStringLiteral("stellarClass")).toString() == QStringLiteral("Sun-like"));
        CHECK(giant.value(QStringLiteral("lifeStage")).toString() == QStringLiteral("Giant"));
        CHECK(giant.value(QStringLiteral("radius")).toDouble() > 10.0);

        world.step();
        CHECK(inspector.sync(world, 1));
        const QVariantMap dwarf = inspector.details();
        CHECK(inspector.selectedId() == QString::number(starId));
        CHECK(inspector.following());
        CHECK(!inspector.gone());
        CHECK(dwarf.value(QStringLiteral("stellarClass")).toString() == QStringLiteral("White dwarf"));
        CHECK(dwarf.value(QStringLiteral("lifeStage")).toString() == QStringLiteral("Cooling"));
        CHECK(dwarf.value(QStringLiteral("mass")) == giant.value(QStringLiteral("mass")));
        CHECK(dwarf.value(QStringLiteral("radius")).toDouble() < 0.02);
        CHECK(dwarf.value(QStringLiteral("age")).toDouble() > giant.value(QStringLiteral("age")).toDouble());
        CHECK(dwarf.value(QStringLiteral("luminosity")).toDouble() < giant.value(QStringLiteral("luminosity")).toDouble());
        CHECK(dwarf.value(QStringLiteral("surfaceTemperature")).toDouble()
              > giant.value(QStringLiteral("surfaceTemperature")).toDouble());
        CHECK(dwarf.value(QStringLiteral("x")) != giant.value(QStringLiteral("x"))
              || dwarf.value(QStringLiteral("y")) != giant.value(QStringLiteral("y")));
        CHECK(world.cycleIndex() == 0);
        CHECK(world.eventsSince(cursor).empty());
        CHECK(world.supernovaCount() == 0);
        CHECK(galaxy.remnants.empty());
        CHECK(world.dustRemaining() == dust);

        for (int i = 0; i < 120; ++i) {
            world.step();
        }
        CHECK(inspector.sync(world, 1));
        const QVariantMap cooled = inspector.details();
        CHECK(cooled.value(QStringLiteral("surfaceTemperature")).toDouble()
              < dwarf.value(QStringLiteral("surfaceTemperature")).toDouble());
        CHECK(cooled.value(QStringLiteral("luminosity")).toDouble()
              < dwarf.value(QStringLiteral("luminosity")).toDouble());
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

    // --- Tidally stripped debris is inspectable and followable --------------
    {
        WorldConfig config;
        config.density.starsPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
        config.density.galaxiesPerLogicalPixelSquared = 1.0 / (1920.0 * 1080.0);
        config.density.minStarsPerGalaxy = 1;
        config.dust.dustPerLogicalPixelSquared = 0.0;
        config.dust.starFormationMeanIntervalSeconds = 0.0;
        config.enableGalaxyDynamics = false;
        config.enableStarMergers = false;
        config.massiveStarMassThreshold = 1.0e9;
        config.blackHoleStarMassThreshold = 1.0e9;
        config.blackHoleInitialDriftSpeed = 0.0;
        config.blackHoleGalaxyPull = 0.0;
        config.blackHoleGalaxySwallowFactor = 0.0;
        config.blackHoleIdleSeconds = 1.0e9;
        config.blackHoleDissipateIdleSeconds = 1.0e9;
        World world = World::generate(singleWindowGeometry(), 813, config);
        world.galaxies().resize(1);
        Galaxy &galaxy = world.galaxies().front();
        galaxy.stars.clear();
        galaxy.remnants.clear();
        galaxy.center = {100.0, 100.0};
        galaxy.velocity = {};
        galaxy.radius = 2000.0;
        galaxy.central.position = galaxy.center;
        galaxy.central.mass = 1.0e-9;
        galaxy.central.type = CentralMassType::DenseCore;
        world.blackHoles().clear();
        Star star;
        star.id = 904;
        star.mass = 2.0;
        star.position = {960.0, 540.0};
        galaxy.stars.push_back(star);
        BlackHole hole;
        hole.id = 804;
        hole.mass = 1000.0;
        hole.position = {900.0, 541.5};
        hole.velocity = {120.0, 0.0};
        hole.originGalaxyId = galaxy.id;
        world.blackHoles().push_back(hole);
        for (int i = 0; i < 120; ++i) {
            world.step();
        }
        CHECK(!world.debris().empty());
        if (!world.debris().empty()) {
            const std::uint64_t debrisId = world.debris().front().id;
            CHECK(hasRenderedId(world, debrisId));
            ViewerObjectInspector inspector;
            inspector.sync(world, 21);
            CHECK(inspector.selectObject(QString::number(debrisId)));
            CHECK(inspector.selectedKind() == QStringLiteral("debris"));
            QVariantMap details = inspector.details();
            CHECK(details.value(QStringLiteral("hasMass")).toBool());
            CHECK(details.value(QStringLiteral("mass")).toDouble() > 0.0);
            CHECK(details.value(QStringLiteral("hasVelocity")).toBool());
            CHECK(details.value(QStringLiteral("sourceId")).toString() == QStringLiteral("904"));
            CHECK(inspector.toggleFollow());
            CHECK(inspector.following());
            world.step();
            inspector.sync(world, 21);
            CHECK(!inspector.gone());
            CHECK(inspector.following());
            details = inspector.details();
            CHECK(details.value(QStringLiteral("age")).toDouble() > 0.0);
        }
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

    // A seeded compact body appears in an ordinary Survey's inspector and
    // Frame, follows an orbit, and is consumed on crossing an event horizon.
    {
        World world = makeVisualWorld(singleWindowGeometry(), 24301, kDefaultVisualDensity,
                                      VisualScene::Survey);
        ViewerObjectInspector inspector;
        inspector.sync(world, 22);
        std::uint64_t coreId = 0;
        for (const Galaxy &galaxy : world.galaxies()) {
            for (const Star &star : galaxy.stars) {
                if (!star.neutronStar)
                    continue;
                CHECK(inspector.selectObject(QString::number(star.id)));
                CHECK(inspector.details().value(QStringLiteral("stellarClass")).toString()
                      == QStringLiteral("Neutron star"));
                coreId = star.id;
                break;
            }
            if (coreId != 0)
                break;
        }
        CHECK(coreId != 0);
        if (coreId != 0) {
            const QVariantMap details = inspector.details();
            CHECK(details.value(QStringLiteral("lifeStage")).toString() == QStringLiteral("Cooling"));
            CHECK(details.value(QStringLiteral("mass")).toDouble() > 1.0);
            CHECK(details.value(QStringLiteral("radius")).toDouble() < 0.001);
            CHECK(details.value(QStringLiteral("speed")).toDouble() > 0.0);
            CHECK(hasRenderedId(world, coreId));
            Star before;
            CHECK(findStar(world, coreId, &before));
            world.step();
            Star after;
            CHECK(findStar(world, coreId, &after));
            CHECK((after.position - before.position).length() > 0.0);
            CHECK_NEAR(after.mass, before.mass, 0.0);

            for (Galaxy &galaxy : world.galaxies()) {
                for (Star &star : galaxy.stars) {
                    if (star.id == coreId) {
                        galaxy.central.type = CentralMassType::BlackHole;
                        star.position = galaxy.central.position;
                    }
                }
            }
            world.step();
            CHECK(!findStar(world, coreId, nullptr));
            CHECK(inspector.sync(world, 22));
            CHECK(inspector.gone());
            CHECK(std::any_of(world.events().begin(), world.events().end(), [&](const Event &event) {
                return event.kind == EventKind::StarConsumed && event.objectId == coreId
                    && event.mass == before.mass;
            }));
        }
    }

    return gctest::report("viewer-object-inspector");
}
