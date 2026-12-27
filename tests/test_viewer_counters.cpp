// Single-window simulation counters contract for ViewerWorld.
//
// The counters describe the published Frame: Cycle phase, Star count, Galaxy
// count and remaining Cosmic dust. A seeded Frame is checked against an
// independently generated World, stepping and playback refresh the values, a
// different seed starts a fresh run, and pausing holds the published counters.
#include "core/visualscene.h"
#include "core/world.h"
#include "test_support.h"
#include "viewerworld.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QVariantMap>

#include <functional>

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

void processFor(int milliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
}

void checkMatchesWorld(const QVariantMap &counters, const galactic::World &reference)
{
    CHECK(counters.value(QStringLiteral("cyclePhase")).toString()
          == QString::fromLatin1(galactic::cyclePhaseName(reference.cyclePhase())));
    CHECK(counters.value(QStringLiteral("starCount")).toULongLong() == reference.starCount());
    CHECK(counters.value(QStringLiteral("galaxyCount")).toULongLong()
          == reference.galaxies().size());
    CHECK_NEAR(counters.value(QStringLiteral("dustRemaining")).toDouble(),
               reference.dustRemaining(), 1e-9);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    qputenv("XDG_STATE_HOME", stateDir.path().toUtf8());

    galactic::World reference =
        galactic::World::generate(galactic::WorldGeometry::rectangle(1920, 1080), 24301);

    // --- Launch publishes counters for the paused tick-zero seeded Frame ----
    ViewerWorld world(ViewerWorld::Mode::SingleWindow);
    world.setVisualScene(galactic::VisualScene::Survey, 0);
    CHECK(world.ready());
    CHECK(world.paused());
    CHECK(world.tick() == 0);
    const QVariantMap initial = world.counters();
    CHECK(initial.size() == 4);
    CHECK(initial.value(QStringLiteral("cyclePhase")).toString()
          == QStringLiteral("dust-filled"));
    checkMatchesWorld(initial, reference);

    processFor(120);
    CHECK(world.counters() == initial);
    CHECK(world.tick() == 0);

    // --- A single step refreshes the counters with the published Frame -----
    CHECK(world.stepOnce());
    reference.step();
    CHECK(world.tick() == 1);
    checkMatchesWorld(world.counters(), reference);

    // --- Playback updates the counters; pausing holds them ------------------
    world.resume();
    CHECK(waitUntil([&]() { return world.tick() >= 24; }, 2000));
    world.pause();
    const quint64 heldTick = world.tick();
    while (reference.tick() < heldTick)
        reference.step();
    const QVariantMap held = world.counters();
    checkMatchesWorld(held, reference);
    processFor(150);
    CHECK(world.tick() == heldTick);
    CHECK(world.counters() == held);

    // --- A different seed starts a fresh Frame with refreshed counters ------
    world.setSeed(777);
    CHECK(world.paused());
    CHECK(world.tick() == 0);
    galactic::World freshReference =
        galactic::World::generate(galactic::WorldGeometry::rectangle(1920, 1080), 777);
    checkMatchesWorld(world.counters(), freshReference);

    return gctest::report("viewer-single-window-counters");
}
