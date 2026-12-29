// Single-window exact seeking and repeatable Bookmark recall (#58).
//
// A seek accepts an exact tick or elapsed simulation time, advances the
// current World for forward targets and regenerates from the same seed and
// settings for backward targets, reaches the exact target paused, and matches
// uninterrupted seeded playback including across a Big Bang. Intermediate
// Frames are not rendered, progress is observable, and cancellation restores
// the previous Frame. One Bookmark can be saved or replaced, recalled
// repeatedly, and is cleared by a new run.
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "core/world.h"
#include "test_support.h"
#include "viewerworld.h"
#include "worldservice/simhost.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>

#include <cmath>
#include <functional>
#include <limits>

namespace {

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (predicate())
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return predicate();
}

void processFor(int milliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
}

// Uninterrupted seeded playback in the real ViewerWorld, used as the
// independent reference for the exact-seek path.
class PlaybackReference
{
public:
    PlaybackReference(quint64 seed, galactic::VisualScene scene, int density)
    {
        world_.setSeed(seed);
        world_.setVisualScene(scene, density);
    }

    void stepTo(quint64 target)
    {
        while (world_.tick() < target) {
            if (!world_.stepOnce())
                break;
        }
    }

    ViewerWorld &world() { return world_; }
    quint64 tick() const { return world_.tick(); }
    QVariantList objects() const { return world_.objects(); }

private:
    ViewerWorld world_{ViewerWorld::Mode::SingleWindow};
};

bool waitForSeek(ViewerWorld &world, int timeoutMs = 120000)
{
    return waitUntil([&]() { return !world.seeking(); }, timeoutMs);
}

// Independently map a core World to the Viewer's published object list.
QVariantList coreObjects(const galactic::World &world)
{
    const galactic::RenderFrame frame = galactic::buildViewModel(world);
    QVariantList list;
    for (const galactic::RenderObject &object : frame.objects)
        list.push_back(gc::objectToMap(object));
    for (const galactic::RenderObject &cloud : frame.clouds)
        list.push_back(gc::objectToMap(cloud));
    return list;
}

// The published counters (#62) share the Frame render path, so a seek landing
// on a Frame must refresh them to that Frame's values.
void checkCountersMatchWorld(const ViewerWorld &viewer, const galactic::World &reference)
{
    const QVariantMap counters = viewer.counters();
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

    // This ordinary Survey's Sun-like giant becomes a white dwarf in the
    // first Cycle. Backward seeks reproduce the Frames and inspector details.
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(68);
        world.setVisualScene(galactic::VisualScene::Survey, 1);
        constexpr quint64 transitionTick = 20070;
        const QString starId = QStringLiteral("38");
        const auto details = [&]() {
            return world.objectInspector().value(QStringLiteral("details")).toMap();
        };

        CHECK(world.seekToTick(transitionTick - 1));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == transitionTick - 1);
        CHECK(world.selectObject(starId));
        const QVariantMap giant = details();
        const QVariantList giantFrame = world.objects();
        CHECK(giant.value(QStringLiteral("stellarClass")).toString() == QStringLiteral("Sun-like"));
        CHECK(giant.value(QStringLiteral("lifeStage")).toString() == QStringLiteral("Giant"));

        CHECK(world.stepOnce());
        CHECK(world.tick() == transitionTick);
        const QVariantMap dwarf = details();
        const QVariantList dwarfFrame = world.objects();
        CHECK(dwarf.value(QStringLiteral("stellarClass")).toString() == QStringLiteral("White dwarf"));
        CHECK(dwarf.value(QStringLiteral("lifeStage")).toString() == QStringLiteral("Cooling"));
        CHECK(dwarf.value(QStringLiteral("mass")) == giant.value(QStringLiteral("mass")));

        CHECK(world.stepOnce());
        CHECK(world.seekToTick(transitionTick));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == transitionTick);
        CHECK(world.selectObject(starId));
        CHECK(details() == dwarf);
        CHECK(world.objects() == dwarfFrame);

        CHECK(world.seekToTick(transitionTick - 1));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == transitionTick - 1);
        CHECK(world.selectObject(starId));
        CHECK(details() == giant);
        CHECK(world.objects() == giantFrame);
    }

    // --- Forward seek by exact tick lands paused and matches playback ------
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(24301);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        PlaybackReference reference(24301, galactic::VisualScene::Survey, 0);

        int frames = 0;
        QObject::connect(&world, &ViewerWorld::objectsChanged, [&]() { ++frames; });
        CHECK(world.seekToTick(100));
        CHECK(world.seeking());
        CHECK(waitForSeek(world));
        CHECK(world.seeking() == false);
        CHECK(world.tick() == 100);
        CHECK(world.paused());
        CHECK(frames == 1); // only the final Frame, no intermediate renders
        reference.stepTo(100);
        CHECK(world.objects() == reference.objects());

        // Subsequent ticks agree with uninterrupted seeded playback.
        for (int i = 0; i < 5; ++i) {
            CHECK(world.stepOnce());
            reference.stepTo(world.tick());
            CHECK(world.tick() == reference.tick());
            CHECK(world.objects() == reference.objects());
        }
    }

    // --- Elapsed-time seek maps to the exact fixed-step tick ---------------
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(9721);
        world.setVisualScene(galactic::VisualScene::Survey, 12);
        PlaybackReference reference(9721, galactic::VisualScene::Survey, 12);

        CHECK(world.seekToElapsed(2.5));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 300);
        CHECK(world.paused());
        reference.stepTo(300);
        CHECK(world.objects() == reference.objects());

        CHECK(world.seekFromText(QStringLiteral(" 1.25s ")));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 150);
        CHECK(world.paused());
        // The reference cannot rewind in place: compare with fresh playback.
        ViewerWorld expected(ViewerWorld::Mode::SingleWindow);
        expected.setSeed(9721);
        expected.setVisualScene(galactic::VisualScene::Survey, 12);
        for (quint64 i = 0; i < 150; ++i)
            CHECK(expected.stepOnce());
        CHECK(world.objects() == expected.objects());
        Q_UNUSED(reference);
    }

    // --- Elapsed seeks above signed 64-bit rounding range stay exact ------
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(8181);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        const long double timestep =
            static_cast<long double>(galactic::kFixedTimestepSeconds);

        // 1e17 seconds divided by the exact double timestep is
        // 12000000000000000166 + 2562625980264186/4803839602528529
        // (fraction ~0.53345), which rounds to 12000000000000000167:
        // above LLONG_MAX, below UINT64_MAX.
        const double seconds = 1.0e17;
        const quint64 expected = quint64{12000000000000000167ULL};
        CHECK(expected > (quint64{1} << 63));
        CHECK(expected < std::numeric_limits<quint64>::max());
        CHECK(world.seekToElapsed(seconds));
        CHECK(world.seeking());
        CHECK(world.seekTargetTick() == expected);
        world.cancelSeek();
        CHECK(!world.seeking());
        CHECK(world.tick() == 0);
        CHECK(world.paused());

        // The text path uses the same exact conversion.
        CHECK(world.seekFromText(QStringLiteral("100000000000000000s")));
        CHECK(world.seeking());
        CHECK(world.seekTargetTick() == expected);
        world.cancelSeek();
        CHECK(!world.seeking());

        // An independently derived odd quotient above 2^63 stays exact on
        // platforms with a 64-bit-or-wider long double significand. The exact
        // timestep is 4803839602528529 / 2^59, and 77460000000000000 /
        // timestep = 9295200000000000128 + 4788530876348288/4803839602528529
        // (fraction ~0.9968), which rounds to odd tick 9295200000000000129.
        // On x86 64-bit long double the division already lands on that exact
        // odd integer, where adding 0.5 would tie up to the next even tick.
        if (std::numeric_limits<long double>::digits >= 64) {
            const double oddQuotientSeconds = 77460000000000000.0;
            const quint64 expectedOddTick = quint64{9295200000000000129ULL};
            CHECK(expectedOddTick > (quint64{1} << 63));
            CHECK(expectedOddTick < std::numeric_limits<quint64>::max());
            CHECK((expectedOddTick & 1) == 1);
            CHECK(world.seekToElapsed(oddQuotientSeconds));
            CHECK(world.seeking());
            CHECK(world.seekTargetTick() == expectedOddTick);
            world.cancelSeek();
            CHECK(!world.seeking());
            CHECK(world.tick() == 0);
        }

        // Seconds beyond the full unsigned tick range are rejected cleanly.
        const double maxSeconds = static_cast<double>(
            static_cast<long double>(std::numeric_limits<quint64>::max())
            * timestep);
        CHECK(!world.seekToElapsed(maxSeconds * 1.001 + 1.0));
        CHECK(!world.seekToElapsed(std::numeric_limits<double>::infinity()));
        CHECK(!world.seekToElapsed(std::numeric_limits<double>::quiet_NaN()));
        CHECK(!world.seeking());
    }

    // --- Backward seek regenerates from the seed and renders only target ---
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(4242);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.seekToTick(20000));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 20000);

        ViewerWorld reference(ViewerWorld::Mode::SingleWindow);
        reference.setSeed(4242);
        reference.setVisualScene(galactic::VisualScene::Survey, 0);
        for (quint64 i = 0; i < 120; ++i)
            CHECK(reference.stepOnce());

        int frames = 0;
        QObject::connect(&world, &ViewerWorld::objectsChanged, [&]() { ++frames; });
        const QVariantList beforeObjects = world.objects();
        CHECK(world.seekToTick(120));
        CHECK(world.seeking());
        // While seeking, the previously displayed Frame stays in place.
        CHECK(world.tick() == 20000);
        CHECK(world.objects() == beforeObjects);
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 120);
        CHECK(world.paused());
        CHECK(frames == 1); // no intermediate Frames during replay
        CHECK(world.objects() == reference.objects());

        for (int i = 0; i < 4; ++i) {
            CHECK(world.stepOnce());
            CHECK(reference.stepOnce());
            CHECK(world.tick() == reference.tick());
            CHECK(world.objects() == reference.objects());
        }
    }

    // --- Seek text validation leaves the current Frame untouched -----------
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(777);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.stepOnce());
        const QVariantList before = world.objects();
        CHECK(!world.seekFromText(QStringLiteral("")));
        CHECK(!world.seekFromText(QStringLiteral("abc")));
        CHECK(!world.seekFromText(QStringLiteral("-1s")));
        CHECK(!world.seekFromText(QStringLiteral("1.2.3s")));
        CHECK(!world.seekFromText(QStringLiteral("18446744073709551616")));
        CHECK(!world.seeking());
        CHECK(world.tick() == 1);
        CHECK(world.objects() == before);
    }

    // --- Progress and cancellation restore the previous Frame -------------
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(8585);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.seekToTick(5));
        CHECK(waitForSeek(world));
        const quint64 previousTick = world.tick();
        const QVariantList previousObjects = world.objects();
        int frames = 0;
        QObject::connect(&world, &ViewerWorld::objectsChanged, [&]() { ++frames; });

        CHECK(world.seekToTick(300000));
        CHECK(world.seeking());
        CHECK(world.seekTargetTick() == 300000);
        CHECK(waitUntil([&]() {
            return world.seeking() && world.seekProgress() > 0.0
                && world.seekProgress() < 1.0;
        }, 5000));
        CHECK(world.seekProgress() > 0.0);
        CHECK(world.seekProgress() < 1.0);
        CHECK(world.seekTick() > previousTick);
        CHECK(world.seekTick() < 300000);
        // The displayed Frame is still the previous one while progress runs.
        CHECK(world.tick() == previousTick);
        CHECK(world.objects() == previousObjects);

        world.cancelSeek();
        CHECK(!world.seeking());
        CHECK(world.tick() == previousTick);
        CHECK(world.paused());
        CHECK(world.objects() == previousObjects);
        CHECK(frames == 0); // cancellation restored without a new intermediate Frame
        processFor(80);
        CHECK(world.tick() == previousTick);
        CHECK(world.objects() == previousObjects);
        CHECK(world.stepOnce());
        CHECK(world.tick() == previousTick + 1);

        // Cancelling a backward replay also restores the previous Frame.
        CHECK(world.seekToTick(300000));
        CHECK(waitForSeek(world));
        const quint64 highTick = world.tick();
        const QVariantList highObjects = world.objects();
        CHECK(world.seekToTick(200000));
        CHECK(world.seeking());
        CHECK(waitUntil([&]() {
            return world.seeking() && world.seekProgress() > 0.0
                && world.seekProgress() < 1.0;
        }, 5000));
        CHECK(world.tick() == highTick);
        CHECK(world.objects() == highObjects);
        world.cancelSeek();
        CHECK(!world.seeking());
        CHECK(world.tick() == highTick);
        CHECK(world.objects() == highObjects);
        CHECK(world.paused());
    }

    // --- Bookmark save, repeat recall, replacement and new-run clearing ----
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(31337);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(!world.bookmarkSet());
        CHECK(world.bookmarkTick() == 0);

        // Empty recall leaves the Frame alone.
        CHECK(world.stepOnce());
        CHECK(world.stepOnce());
        const QVariantList beforeRecall = world.objects();
        CHECK(!world.recallBookmark());
        CHECK(!world.seeking());
        CHECK(world.tick() == 2);
        CHECK(world.objects() == beforeRecall);

        ViewerWorld reference(ViewerWorld::Mode::SingleWindow);
        reference.setSeed(31337);
        reference.setVisualScene(galactic::VisualScene::Survey, 0);
        for (int i = 0; i < 60; ++i)
            CHECK(reference.stepOnce());

        CHECK(world.seekToTick(60));
        CHECK(waitForSeek(world));
        CHECK(world.saveBookmark());
        CHECK(world.bookmarkSet());
        CHECK(world.bookmarkTick() == 60);
        const QVariantList bookmarkedObjects = world.objects();
        CHECK(bookmarkedObjects == reference.objects());

        CHECK(world.seekToTick(300));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 300);

        // Recall twice: the first returns, the second holds the same Frame.
        CHECK(world.recallBookmark());
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 60);
        CHECK(world.paused());
        CHECK(world.objects() == bookmarkedObjects);
        CHECK(world.recallBookmark());
        CHECK(!world.seeking());
        CHECK(world.tick() == 60);
        CHECK(world.paused());
        CHECK(world.objects() == bookmarkedObjects);

        // Save/replace at the displayed Frame.
        CHECK(world.seekToTick(90));
        CHECK(waitForSeek(world));
        CHECK(world.saveBookmark());
        CHECK(world.bookmarkTick() == 90);
        CHECK(world.seekToTick(150));
        CHECK(waitForSeek(world));
        CHECK(world.recallBookmark());
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 90);
        CHECK(world.paused());

        // A new run clears the Bookmark.
        world.setSeed(5150);
        CHECK(world.tick() == 0);
        CHECK(!world.bookmarkSet());
        CHECK(!world.recallBookmark());
        CHECK(world.tick() == 0);
        CHECK(world.paused());
    }

    // --- Seeking refreshes the published Frame's simulation counters (#62) --
    {
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(24301);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        galactic::World reference = galactic::World::generate(
            galactic::WorldGeometry::rectangle(1920, 1080), 24301);
        const QVariantMap initial = world.counters();
        checkCountersMatchWorld(world, reference);

        // Forward seek to the tick where the first Star has formed.
        CHECK(world.seekToTick(9700));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 9700);
        CHECK(world.paused());
        while (reference.tick() < 9700)
            reference.step();
        checkCountersMatchWorld(world, reference);
        const QVariantMap afterForward = world.counters();
        CHECK(afterForward.value(QStringLiteral("starCount")).toULongLong() == 35);
        CHECK(afterForward != initial);

        // Backward seek refreshes the counters to the earlier Frame.
        CHECK(world.seekToTick(100));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 100);
        CHECK(world.paused());
        galactic::World earlier = galactic::World::generate(
            galactic::WorldGeometry::rectangle(1920, 1080), 24301);
        for (quint64 i = 0; i < 100; ++i)
            earlier.step();
        checkCountersMatchWorld(world, earlier);
        CHECK(world.counters() != afterForward);
        CHECK(world.counters().value(QStringLiteral("starCount")).toULongLong() == 35);

        // A forward replay refreshes them back to the later Frame.
        CHECK(world.seekToTick(9700));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 9700);
        checkCountersMatchWorld(world, reference);
        CHECK(world.counters() == afterForward);
    }

    // --- Seeking across a Big Bang matches continuous seeded playback ------
    {
        const quint64 seed = 24301;
        galactic::World referee = galactic::World::generate(
            galactic::WorldGeometry::rectangle(1920, 1080), seed);
        quint64 restartTick = 0;
        while (referee.cycleIndex() == 0 && referee.tick() < 1000000) {
            referee.step();
            if (referee.cycleIndex() > 0)
                restartTick = referee.tick();
        }
        CHECK(restartTick > 0);
        const quint64 acrossTick = restartTick + 240;
        const quint64 laterTick = acrossTick + 120;
        while (referee.tick() < acrossTick)
            referee.step();
        CHECK(referee.tick() == acrossTick);

        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(seed);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        QElapsedTimer lateSeek;
        lateSeek.start();
        CHECK(world.seekToTick(acrossTick));
        CHECK(waitForSeek(world));
        const qint64 elapsedMs = lateSeek.elapsed();
        std::printf("viewer-single-window-seek: Big Bang seek to tick %llu took %lld ms\n",
                    static_cast<unsigned long long>(acrossTick),
                    static_cast<long long>(elapsedMs));
        CHECK(world.tick() == acrossTick);
        CHECK(world.paused());
        CHECK(world.objects() == coreObjects(referee));

        // Continue past the target: both runs must still agree.
        for (int i = 0; i < 4; ++i) {
            CHECK(world.stepOnce());
            referee.step();
            CHECK(world.tick() == referee.tick());
            CHECK(world.objects() == coreObjects(referee));
        }

        // Backward replay across the same Big Bang lands on the same Frame.
        while (referee.tick() < laterTick)
            referee.step();
        CHECK(world.seekToTick(laterTick));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == laterTick);
        CHECK(world.objects() == coreObjects(referee));
        galactic::World replayReferee = galactic::World::generate(
            galactic::WorldGeometry::rectangle(1920, 1080), seed);
        while (replayReferee.tick() < acrossTick)
            replayReferee.step();
        CHECK(world.seekToTick(acrossTick));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == acrossTick);
        CHECK(world.objects() == coreObjects(replayReferee));
        for (int i = 0; i < 3; ++i) {
            CHECK(world.stepOnce());
            replayReferee.step();
            CHECK(world.tick() == replayReferee.tick());
            CHECK(world.objects() == coreObjects(replayReferee));
        }
    }

    // --- Exact replay shows pre-contact and contact black-hole Frames ------
    // Canonical Survey seed 24301, 1920x1080, density 0: the two central
    // black holes reach horizon contact and coalesce at tick 425579. Seeking to the tick before contact
    // shows both visible horizons; the contact tick shows one combined hole
    // whose Frame radius is the World horizon for the event's combined mass.
    {
        const quint64 seed = 24301;
        const quint64 preContactTick = 425578;
        const quint64 contactTick = 425579;
        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(seed);
        world.setVisualScene(galactic::VisualScene::Survey, 0);

        CHECK(world.seekToTick(preContactTick));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == preContactTick);
        CHECK(world.paused());
        galactic::World reference = galactic::World::generate(
            galactic::WorldGeometry::rectangle(1920, 1080), seed);
        while (reference.tick() < preContactTick)
            reference.step();
        CHECK(world.objects() == coreObjects(reference));

        const auto holeObjects = [](const QVariantList &objects) {
            QVariantList holes;
            for (const QVariant &entry : objects) {
                const QVariantMap map = entry.toMap();
                if (map.value(QStringLiteral("kind")).toString()
                    == QStringLiteral("blackhole")) {
                    holes.push_back(map);
                }
            }
            return holes;
        };
        const auto mergedEvents = [](const QVariantList &log) {
            QVariantList merged;
            for (const QVariant &entry : log) {
                const QVariantMap map = entry.toMap();
                if (map.value(QStringLiteral("kind")).toString()
                    == QStringLiteral("black-hole-merged")) {
                    merged.push_back(map);
                }
            }
            return merged;
        };
        const QVariantList preContactObjects = world.objects();
        const QVariantList beforeHoles = holeObjects(preContactObjects);
        CHECK(beforeHoles.size() == 2);
        CHECK(mergedEvents(world.eventLog()).isEmpty());

        CHECK(world.seekToTick(contactTick));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == contactTick);
        CHECK(world.paused());
        reference.step();
        CHECK(world.objects() == coreObjects(reference));

        const QVariantList contactHoles = holeObjects(world.objects());
        CHECK(contactHoles.size() == 1);
        const QVariantList merged = mergedEvents(world.eventLog());
        CHECK(merged.size() == 1);
        if (contactHoles.size() == 1 && merged.size() == 1) {
            const QVariantMap hole = contactHoles.front().toMap();
            const QVariantMap event = merged.front().toMap();
            CHECK(hole.value(QStringLiteral("id")).toString() == QStringLiteral("2"));
            CHECK(event.value(QStringLiteral("objectIdText")).toString()
                  == QStringLiteral("2"));
            CHECK(event.value(QStringLiteral("tickText")).toString()
                  == QString::number(contactTick));
            CHECK(event.value(QStringLiteral("hasObjectId")).toBool());
            CHECK(event.value(QStringLiteral("hasLocation")).toBool());
            CHECK(event.value(QStringLiteral("mass")).toDouble() > 19000.0);
            CHECK_NEAR(event.value(QStringLiteral("radius")).toDouble(),
                       event.value(QStringLiteral("mass")).toDouble()
                           * reference.config().blackHoleHorizonScale,
                       1e-12);
            // The same tick's enlarged horizon also consumes a Star, so the
            // final Frame hole is fractionally heavier than the merger event.
            CHECK(hole.value(QStringLiteral("radius")).toDouble()
                  >= event.value(QStringLiteral("radius")).toDouble() - 1e-12);
            CHECK_NEAR(event.value(QStringLiteral("radius")).toDouble(),
                       hole.value(QStringLiteral("radius")).toDouble(), 1e-3);
            CHECK_NEAR(event.value(QStringLiteral("mass")).toDouble()
                           * reference.config().blackHoleHorizonScale,
                       hole.value(QStringLiteral("radius")).toDouble(), 1e-3);
            CHECK_NEAR(event.value(QStringLiteral("x")).toDouble(),
                       hole.value(QStringLiteral("x")).toDouble(), 0.01);
            CHECK_NEAR(event.value(QStringLiteral("y")).toDouble(),
                       hole.value(QStringLiteral("y")).toDouble(), 0.01);
            const QVariantMap details =
                event.value(QStringLiteral("details")).toMap();
            CHECK_NEAR(details.value(QStringLiteral("mass")).toDouble(),
                       event.value(QStringLiteral("mass")).toDouble(), 1e-9);
            CHECK_NEAR(details.value(QStringLiteral("radius")).toDouble(),
                       event.value(QStringLiteral("radius")).toDouble(), 1e-9);
        }
        const QString path = world.eventLogPath();
        QFile file(path);
        CHECK(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        CHECK(bytes.contains("\"kind\":\"black-hole-merged\""));
        // Other seeded objects can form black holes earlier in the Cycle; the
        // contact tick itself must emit only the coalescence, never a birth.
        bool formedAtContact = false;
        for (const QVariant &entry : world.eventLog()) {
            const QVariantMap record = entry.toMap();
            if (record.value(QStringLiteral("tickText")).toString()
                    == QString::number(contactTick)
                && record.value(QStringLiteral("kind")).toString()
                    == QStringLiteral("black-hole-formed")) {
                formedAtContact = true;
            }
        }
        CHECK(!formedAtContact);

        // Backward replay to the pre-contact Frame restores both holes exactly.
        CHECK(world.seekToTick(preContactTick));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == preContactTick);
        CHECK(world.paused());
        CHECK(world.objects() == preContactObjects);
        const QVariantList replayHoles = holeObjects(world.objects());
        CHECK(replayHoles.size() == 2);
        CHECK(replayHoles == beforeHoles);
    }

    return gctest::report("viewer-single-window-seek");
}
