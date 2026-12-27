// Single-window playback and startup contract for ViewerWorld.
//
// The Single-window run begins paused at tick zero with a published Frame.
// Stepping advances exactly one physics tick, resume advances the existing
// World, pause holds it, and a new seed starts a fresh paused tick-zero run
// with the current scene and density. Arrangement mode keeps running.
#include "core/visualscene.h"
#include "test_support.h"
#include "viewerworld.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTemporaryDir>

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

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    qputenv("XDG_STATE_HOME", stateDir.path().toUtf8());

    // --- Launch is paused at tick zero with one published Frame -----------
    ViewerWorld world(ViewerWorld::Mode::SingleWindow);
    world.setVisualScene(galactic::VisualScene::Survey, 0);
    CHECK(world.ready());
    CHECK(world.paused());
    CHECK(world.tick() == 0);
    CHECK(!world.objects().isEmpty());
    CHECK(world.seed() == 24301);
    CHECK(world.seedText() == QStringLiteral("24301"));

    processFor(150);
    CHECK(world.tick() == 0);

    // --- Single step advances exactly one tick and stays paused -----------
    CHECK(world.stepOnce());
    CHECK(world.tick() == 1);
    CHECK(world.paused());
    processFor(120);
    CHECK(world.tick() == 1);
    CHECK(world.stepOnce());
    CHECK(world.tick() == 2);

    // --- Resume advances the World; pause holds it ------------------------
    world.resume();
    CHECK(!world.paused());
    CHECK(waitUntil([&]() { return world.tick() >= 8; }, 2000));
    world.pause();
    CHECK(world.paused());
    const quint64 heldTick = world.tick();
    processFor(150);
    CHECK(world.tick() == heldTick);
    const QVariantList heldObjects = world.objects();
    CHECK(!heldObjects.isEmpty());
    processFor(100);
    CHECK(world.objects() == heldObjects);

    // --- Speed controls the pace of resumed playback ----------------------
    world.setSpeed(1.0);
    world.resume();
    const quint64 slowStart = world.tick();
    processFor(280);
    world.pause();
    const quint64 slowDelta = world.tick() - slowStart;
    CHECK(slowDelta > 0);

    world.setSeed(4242);
    CHECK(world.paused());
    CHECK(world.tick() == 0);
    world.setSpeed(8.0);
    world.resume();
    const quint64 fastStart = world.tick();
    processFor(280);
    world.pause();
    const quint64 fastDelta = world.tick() - fastStart;
    CHECK(fastDelta > slowDelta * 2);

    // --- A different seed starts a fresh paused run with current scene ----
    world.setSpeed(1.0);
    ViewerWorld configured(ViewerWorld::Mode::SingleWindow);
    configured.setSeed(777);
    configured.setVisualScene(galactic::VisualScene::Passage, 12);
    configured.resume();
    CHECK(waitUntil([&]() { return configured.tick() >= 4; }, 2000));
    const quint64 runningTick = configured.tick();
    CHECK(runningTick >= 4);
    configured.setSeed(9007199254740993ULL);
    CHECK(configured.seed() == 9007199254740993ULL);
    CHECK(configured.seedText() == QStringLiteral("9007199254740993"));
    CHECK(configured.paused());
    CHECK(configured.tick() == 0);
    processFor(120);
    CHECK(configured.tick() == 0);

    ViewerWorld fresh(ViewerWorld::Mode::SingleWindow);
    fresh.setSeed(9007199254740993ULL);
    fresh.setVisualScene(galactic::VisualScene::Passage, 12);
    CHECK(fresh.paused());
    CHECK(fresh.tick() == 0);
    CHECK(configured.objects() == fresh.objects());

    // Setting the same seed does not restart the current run.
    configured.stepOnce();
    configured.setSeed(9007199254740993ULL);
    CHECK(configured.tick() == 1);

    // --- Seed text parsing accepts the full unsigned range ---------------
    CHECK(!configured.setSeedFromText(QStringLiteral("")));
    CHECK(!configured.setSeedFromText(QStringLiteral("-1")));
    CHECK(!configured.setSeedFromText(QStringLiteral("12x")));
    CHECK(!configured.setSeedFromText(QStringLiteral("18446744073709551616")));
    CHECK(configured.seed() == 9007199254740993ULL);
    CHECK(configured.tick() == 1);
    CHECK(configured.setSeedFromText(QStringLiteral("18446744073709551615")));
    CHECK(configured.seed() == 18446744073709551615ULL);
    CHECK(configured.seedText() == QStringLiteral("18446744073709551615"));
    CHECK(configured.paused());
    CHECK(configured.tick() == 0);

    // --- Arrangement mode continues to run on launch ----------------------
    ViewerWorld arrangement(ViewerWorld::Mode::Arrangement);
    arrangement.setVisualScene(galactic::VisualScene::Survey, 0);
    CHECK(!arrangement.paused());
    CHECK(waitUntil([&]() { return arrangement.tick() > 0; }, 2000));

    return gctest::report("viewer-single-window-playback");
}
