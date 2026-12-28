// Single-window per-run event log (#59).
//
// Every Single-window run automatically writes one append-only event file
// containing the run settings and ordered simulation events. Long seeks drain
// the bounded core event buffer, gaps are detected and visible, replaying an
// earlier interval never duplicates events, cancelled seeks leave the retained
// Frame and log untouched, and reseeding starts a new log for the new run.
#include "core/visualscene.h"
#include "core/world.h"
#include "test_support.h"
#include "viewer_capture.h"
#include "viewerworld.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <functional>
#include <map>
#include <vector>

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

bool waitForSeek(ViewerWorld &world, int timeoutMs = 120000)
{
    return waitUntil([&]() { return !world.seeking(); }, timeoutMs);
}

void processFor(int milliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
}

QList<QJsonObject> readJsonLines(const QString &path)
{
    QList<QJsonObject> rows;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return rows;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (doc.isObject())
            rows.push_back(doc.object());
    }
    return rows;
}

QJsonObject readHeader(const QString &path)
{
    const QList<QJsonObject> rows = readJsonLines(path);
    return rows.isEmpty() ? QJsonObject{} : rows.front();
}

QList<QJsonObject> readEvents(const QString &path)
{
    QList<QJsonObject> events;
    for (const QJsonObject &row : readJsonLines(path)) {
        if (row.value(QStringLiteral("type")).toString() == QStringLiteral("event"))
            events.push_back(row);
    }
    return events;
}

QList<QJsonObject> readGaps(const QString &path)
{
    QList<QJsonObject> gaps;
    for (const QJsonObject &row : readJsonLines(path)) {
        if (row.value(QStringLiteral("type")).toString() == QStringLiteral("gap"))
            gaps.push_back(row);
    }
    return gaps;
}

// The reference run is an uninterrupted core World with the same settings.
std::vector<galactic::Event> referenceEvents(quint64 seed, quint64 steps,
                                             const galactic::WorldConfig &config)
{
    galactic::World world = galactic::World::generate(
        galactic::WorldGeometry::rectangle(1920, 1080), seed, config);
    std::vector<galactic::Event> events;
    galactic::World::EventCursor cursor = world.eventCursor();
    for (quint64 tick = 0; tick < steps; ++tick) {
        world.step();
        for (const galactic::Event &event : world.eventsSince(cursor))
            events.push_back(event);
        cursor = world.eventCursor();
    }
    return events;
}

QString kindName(galactic::EventKind kind)
{
    return QString::fromLatin1(galactic::eventKindName(kind));
}

// A deterministic config with frequent events (one formation attempt per
// tick) and plenty of dust so a run can cross the core's 4096-entry buffer.
galactic::WorldConfig busyConfig()
{
    galactic::WorldConfig config;
    config.dust.starFormationMeanIntervalSeconds = galactic::kFixedTimestepSeconds;
    config.dust.starFormationReferenceArea = 1920.0 * 1080.0;
    config.dust.dustPerLogicalPixelSquared = 0.5;
    return config;
}

// Every step ends a cycle and emits several events at one tick (dust
// depletion, endgame, phase change and Big Bang).
galactic::WorldConfig fastCycleConfig()
{
    galactic::WorldConfig config;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.cycle.endgameDustFraction = 1.0;
    config.cycle.collapseDurationSeconds = galactic::kFixedTimestepSeconds;
    return config;
}

QByteArray fileBytes(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

// A realistic high-turnover burst: one Star forms and the previous one
// supernovae each tick (three events per tick, far below the 4096-entry ring
// per step), so a 1900-step seek accumulates >4096 ordered events. Draining
// only at 2000-step chunk boundaries would drop events and show a gap.
galactic::WorldConfig realisticBurstConfig()
{
    galactic::WorldConfig config;
    config.dust.starFormationMeanIntervalSeconds = galactic::kFixedTimestepSeconds;
    config.dust.starFormationReferenceArea = 1920.0 * 1080.0;
    config.dust.dustPerLogicalPixelSquared = 0.1;
    config.dust.starFormationDustCost = 50.0;
    config.dust.galaxyFormationMinInitialDust = 1.0e15;
    config.minStarMass = 12.0;
    config.maxStarMass = 12.0;
    config.massiveStarMassThreshold = 8.0;
    config.massiveStarLifespan = 0.001;
    config.enableBlackHoles = false;
    config.enableStarMergers = false;
    config.enableGalaxyDynamics = false;
    return config;
}

// One step emits thousands of supernova events in the same tick, exceeding
// the bounded core log so the Viewer must record a gap.
galactic::WorldConfig gapStepConfig()
{
    galactic::WorldConfig config;
    config.density.starsPerLogicalPixelSquared = 1.0;
    config.density.maxStars = 3000;
    config.minStarMass = 12.0;
    config.maxStarMass = 12.0;
    config.massiveStarMassThreshold = 8.0;
    config.massiveStarLifespan = 0.001;
    config.enableBlackHoles = false;
    config.enableStarMergers = false;
    config.enableGalaxyDynamics = false;
    config.dust.starFormationMeanIntervalSeconds = 0.0;
    config.dust.dustPerLogicalPixelSquared = 0.0;
    return config;
}

void checkLoggedEvents(const QList<QJsonObject> &logged,
                       const std::vector<galactic::Event> &expected)
{
    CHECK(logged.size() == int(expected.size()));
    for (int i = 0; i < logged.size() && i < int(expected.size()); ++i) {
        const QJsonObject &row = logged[i];
        const galactic::Event &event = expected[std::size_t(i)];
        CHECK(row.value(QStringLiteral("sequence")).toInteger() == i);
        CHECK(row.value(QStringLiteral("kind")).toString() == kindName(event.kind));
        CHECK(row.value(QStringLiteral("kindId")).toInt() == int(event.kind));
        CHECK(row.value(QStringLiteral("tick")).toInteger() == qint64(event.tick));
        CHECK(row.value(QStringLiteral("objectId")).toInteger() == qint64(event.objectId));
        CHECK(row.value(QStringLiteral("x")).toDouble() == event.x);
        CHECK(row.value(QStringLiteral("y")).toDouble() == event.y);
        CHECK(row.value(QStringLiteral("mass")).toDouble() == event.mass);
        CHECK(row.value(QStringLiteral("radius")).toDouble() == event.radius);
    }
}

void checkInMemoryMatchesFile(ViewerWorld &world)
{
    const QVariantList memory = world.eventLog();
    const QList<QJsonObject> file = readEvents(world.eventLogPath());
    CHECK(memory.size() == file.size());
    for (int i = 0; i < memory.size() && i < file.size(); ++i) {
        const QVariantMap record = memory[i].toMap();
        const QJsonObject &row = file[i];
        CHECK(record.value(QStringLiteral("sequence")).toULongLong()
              == quint64(row.value(QStringLiteral("sequence")).toInteger()));
        CHECK(record.value(QStringLiteral("kind")).toString()
              == row.value(QStringLiteral("kind")).toString());
        CHECK(record.value(QStringLiteral("tick")).toULongLong()
              == quint64(row.value(QStringLiteral("tick")).toInteger()));
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    qputenv("XDG_STATE_HOME", stateDir.path().toUtf8());

    // --- Every Single-window run creates a log with settings metadata ------
    {
        const galactic::WorldConfig config = busyConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(4242);
        world.setVisualScene(galactic::VisualScene::Survey, 0);

        CHECK(!world.eventLogPath().isEmpty());
        CHECK(world.eventLogError().isEmpty());
        CHECK(QFile::exists(world.eventLogPath()));

        const QJsonObject header = readHeader(world.eventLogPath());
        CHECK(header.value(QStringLiteral("type")).toString() == QStringLiteral("run"));
        CHECK(header.value(QStringLiteral("version")).toInt() == 1);
        CHECK(header.value(QStringLiteral("seed")).toInteger() == 4242);
        CHECK(header.value(QStringLiteral("seedText")).toString() == QStringLiteral("4242"));
        CHECK(header.value(QStringLiteral("scene")).toString() == QStringLiteral("survey"));
        CHECK(header.value(QStringLiteral("density")).toInt() == 0);
        CHECK(!header.value(QStringLiteral("buildRevision")).toString().isEmpty());
        CHECK(header.value(QStringLiteral("physicsVersion")).isDouble());
        CHECK(header.value(QStringLiteral("physicsVersion")).toInt() == 3);
        CHECK(header.value(QStringLiteral("physicsVersion")).toInt()
              == galactic::kPhysicsVersion);
        const QJsonObject settings = header.value(QStringLiteral("settings")).toObject();
        CHECK(settings.value(QStringLiteral("dust")).toObject()
                  .value(QStringLiteral("starFormationMeanIntervalSeconds")).toDouble()
              == config.dust.starFormationMeanIntervalSeconds);
        CHECK(settings.value(QStringLiteral("dust")).toObject()
                  .value(QStringLiteral("dustPerLogicalPixelSquared")).toDouble()
              == config.dust.dustPerLogicalPixelSquared);
        CHECK(settings.value(QStringLiteral("cycle")).toObject()
                  .value(QStringLiteral("cycleDurationSeconds")).toDouble()
              == config.cycle.cycleDurationSeconds);
        CHECK(settings.value(QStringLiteral("enableStarMergers")).toBool()
              == config.enableStarMergers);
        CHECK(settings.value(QStringLiteral("starContactRadiusScale")).toDouble()
              == config.starContactRadiusScale);
        CHECK(settings.value(QStringLiteral("starContactRadiusMin")).toDouble()
              == config.starContactRadiusMin);

        // Stepping records the new events in order and matches the seeded
        // uninterrupted reference run.
        for (int i = 0; i < 4; ++i)
            CHECK(world.stepOnce());

        const std::vector<galactic::Event> expected = referenceEvents(4242, 4, config);
        const QList<QJsonObject> logged = readEvents(world.eventLogPath());
        CHECK(!expected.empty());
        checkLoggedEvents(logged, expected);
        CHECK(world.eventLog().size() == int(expected.size()));
        for (int i = 0; i < logged.size() && i < int(expected.size()); ++i) {
            const QJsonObject &row = logged[i];
            const galactic::Event &event = expected[std::size_t(i)];
            CHECK(row.value(QStringLiteral("sequence")).toInteger() == i);
            CHECK(row.value(QStringLiteral("elapsedSeconds")).toDouble()
                  == double(event.tick) * galactic::kFixedTimestepSeconds);
            CHECK(row.value(QStringLiteral("hasLocation")).toBool()
                  == (event.kind != galactic::EventKind::CyclePhaseChanged
                      && event.kind != galactic::EventKind::DustDepleted
                      && event.kind != galactic::EventKind::EndgameReached));
        }
        checkInMemoryMatchesFile(world);
    }

    // --- Effective tidal/debris/deformation settings are serialized --------
    {
        galactic::WorldConfig config = busyConfig();
        config.enableTidalStripping = false;
        config.tidalStrippingStrength = 1.25;
        config.tidalSelfBinding = 2.5;
        config.tidalStrippingThreshold = 7.5;
        config.tidalDisruptionDose = 0.75;
        config.tidalStrippingRate = 0.5;
        config.tidalDebrisChunkFraction = 0.125;
        config.tidalDebrisPieces = 3;
        config.debrisLifetimeSeconds = 12.5;
        config.maxDebris = 123;
        config.debrisEscapeMargin = 75.0;
        config.tidalDeformationStartRatio = 0.5;
        config.tidalDeformationHalfRatio = 2.0;
        config.tidalDeformationMaxStretch = 2.5;
        config.tidalDeformationMinNarrow = 0.5;
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(4243);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        const QJsonObject header = readHeader(world.eventLogPath());
        CHECK(header.value(QStringLiteral("physicsVersion")).toInt()
              == galactic::kPhysicsVersion);
        const QJsonObject settings = header.value(QStringLiteral("settings")).toObject();
        CHECK(settings.value(QStringLiteral("enableTidalStripping")).toBool()
              == config.enableTidalStripping);
        CHECK(settings.value(QStringLiteral("tidalStrippingStrength")).toDouble()
              == config.tidalStrippingStrength);
        CHECK(settings.value(QStringLiteral("tidalSelfBinding")).toDouble()
              == config.tidalSelfBinding);
        CHECK(settings.value(QStringLiteral("tidalStrippingThreshold")).toDouble()
              == config.tidalStrippingThreshold);
        CHECK(settings.value(QStringLiteral("tidalDisruptionDose")).toDouble()
              == config.tidalDisruptionDose);
        CHECK(settings.value(QStringLiteral("tidalStrippingRate")).toDouble()
              == config.tidalStrippingRate);
        CHECK(settings.value(QStringLiteral("tidalDebrisChunkFraction")).toDouble()
              == config.tidalDebrisChunkFraction);
        CHECK(settings.value(QStringLiteral("tidalDebrisPieces")).toInteger()
              == qint64(config.tidalDebrisPieces));
        CHECK(settings.value(QStringLiteral("debrisLifetimeSeconds")).toDouble()
              == config.debrisLifetimeSeconds);
        CHECK(settings.value(QStringLiteral("maxDebris")).toInteger()
              == qint64(config.maxDebris));
        CHECK(settings.value(QStringLiteral("debrisEscapeMargin")).toDouble()
              == config.debrisEscapeMargin);
        CHECK(settings.value(QStringLiteral("tidalDeformationStartRatio")).toDouble()
              == config.tidalDeformationStartRatio);
        CHECK(settings.value(QStringLiteral("tidalDeformationHalfRatio")).toDouble()
              == config.tidalDeformationHalfRatio);
        CHECK(settings.value(QStringLiteral("tidalDeformationMaxStretch")).toDouble()
              == config.tidalDeformationMaxStretch);
        CHECK(settings.value(QStringLiteral("tidalDeformationMinNarrow")).toDouble()
              == config.tidalDeformationMinNarrow);
    }

    // --- Seek records same-tick events in order through a Big Bang ---------
    {
        const galactic::WorldConfig config = fastCycleConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(5150);
        world.setVisualScene(galactic::VisualScene::Survey, 0);

        CHECK(world.seekToTick(6));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 6);
        CHECK(world.paused());

        const std::vector<galactic::Event> expected = referenceEvents(5150, 6, config);
        const QList<QJsonObject> logged = readEvents(world.eventLogPath());
        checkLoggedEvents(logged, expected);
        checkInMemoryMatchesFile(world);

        std::map<qint64, int> perTick;
        bool hasBigBang = false;
        bool hasMultipleAtOneTick = false;
        bool bigBangDetailsOk = false;
        bool phaseDetailsOk = false;
        for (const QJsonObject &row : logged) {
            const qint64 tick = row.value(QStringLiteral("tick")).toInteger();
            const int count = ++perTick[tick];
            if (count > 1)
                hasMultipleAtOneTick = true;
            if (row.value(QStringLiteral("kind")).toString() == QStringLiteral("big-bang")) {
                hasBigBang = true;
                const QJsonObject details = row.value(QStringLiteral("details")).toObject();
                bigBangDetailsOk = details.value(QStringLiteral("cycleIndex")).toInteger()
                        == row.value(QStringLiteral("objectId")).toInteger()
                    && details.value(QStringLiteral("initialDust")).toDouble()
                        == row.value(QStringLiteral("mass")).toDouble()
                    && !row.value(QStringLiteral("hasObjectId")).toBool()
                    && row.value(QStringLiteral("hasLocation")).toBool();
            }
            if (row.value(QStringLiteral("kind")).toString()
                == QStringLiteral("cycle-phase-changed")) {
                const QJsonObject details = row.value(QStringLiteral("details")).toObject();
                phaseDetailsOk = !details.value(QStringLiteral("phaseName")).toString().isEmpty()
                    && details.contains(QStringLiteral("cycleElapsedSeconds"))
                    && !row.value(QStringLiteral("hasLocation")).toBool()
                    && !row.value(QStringLiteral("hasObjectId")).toBool();
            }
        }
        CHECK(logged.size() > 6);
        CHECK(hasBigBang);
        CHECK(hasMultipleAtOneTick);
        CHECK(bigBangDetailsOk);
        CHECK(phaseDetailsOk);
        CHECK(readGaps(world.eventLogPath()).isEmpty());

        // Continue past the target: the log still matches uninterrupted run.
        CHECK(world.stepOnce());
        CHECK(world.tick() == 7);
        const std::vector<galactic::Event> expectedNext = referenceEvents(5150, 7, config);
        checkLoggedEvents(readEvents(world.eventLogPath()), expectedNext);
        checkInMemoryMatchesFile(world);
    }

    // --- Replaying a logged interval adds each event exactly once ----------
    {
        const galactic::WorldConfig config = busyConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(5151);
        world.setVisualScene(galactic::VisualScene::Survey, 0);

        CHECK(world.seekToTick(12));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 12);
        const QString path = world.eventLogPath();
        const QByteArray originalBytes = fileBytes(path);
        const std::vector<galactic::Event> reference12 = referenceEvents(5151, 12, config);
        CHECK(!reference12.empty());
        checkLoggedEvents(readEvents(path), reference12);

        // Backward replay and stepping through already logged ticks leave the
        // append-only file untouched.
        CHECK(world.seekToTick(5));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 5);
        CHECK(fileBytes(path) == originalBytes);
        CHECK(world.stepOnce());
        CHECK(world.tick() == 6);
        CHECK(fileBytes(path) == originalBytes);
        CHECK(world.seekToTick(9));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 9);
        CHECK(fileBytes(path) == originalBytes);

        // Advancing past the previously logged high-water mark appends only
        // the newly reached events.
        CHECK(world.seekToTick(15));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 15);
        const std::vector<galactic::Event> reference15 = referenceEvents(5151, 15, config);
        checkLoggedEvents(readEvents(path), reference15);
        checkInMemoryMatchesFile(world);

        CHECK(world.seekToTick(7));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 7);
        CHECK(readEvents(path).size() == int(reference15.size()));
        CHECK(world.seekToTick(20));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 20);
        const std::vector<galactic::Event> reference20 = referenceEvents(5151, 20, config);
        const QList<QJsonObject> logged20 = readEvents(path);
        checkLoggedEvents(logged20, reference20);
        checkInMemoryMatchesFile(world);

        int runRows = 0;
        for (const QJsonObject &row : readJsonLines(path)) {
            if (row.value(QStringLiteral("type")).toString() == QStringLiteral("run"))
                ++runRows;
        }
        CHECK(runRows == 1);
        for (int i = 0; i < logged20.size(); ++i)
            CHECK(logged20[i].value(QStringLiteral("sequence")).toInteger() == i);
        CHECK(readGaps(path).isEmpty());
    }

    // --- A long seek drains past the bounded core event buffer -------------
    {
        const galactic::WorldConfig config = busyConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(31337);
        world.setVisualScene(galactic::VisualScene::Survey, 0);

        QElapsedTimer timer;
        timer.start();
        CHECK(world.seekToTick(4500));
        CHECK(waitForSeek(world, 120000));
        const qint64 elapsedMs = timer.elapsed();
        std::printf("viewer-single-window-events: 4500-tick buffer seek took %lld ms\n",
                    static_cast<long long>(elapsedMs));
        CHECK(world.tick() == 4500);
        CHECK(world.paused());
        CHECK(world.eventLog().size() > int(galactic::kMaxEventLogEntries));
        CHECK(world.eventLogGapCount() == 0);
        CHECK(world.eventLogGaps().isEmpty());
        CHECK(readGaps(world.eventLogPath()).isEmpty());

        const std::vector<galactic::Event> expected = referenceEvents(31337, 4500, config);
        CHECK(expected.size() > galactic::kMaxEventLogEntries);
        const QList<QJsonObject> logged = readEvents(world.eventLogPath());
        checkLoggedEvents(logged, expected);
        checkInMemoryMatchesFile(world);
    }

    // --- A realistic burst within one seek chunk keeps every event --------
    {
        const galactic::WorldConfig config = realisticBurstConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(2026);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.seekToTick(1900));
        CHECK(waitForSeek(world, 120000));
        CHECK(world.tick() == 1900);
        CHECK(world.paused());
        CHECK(world.eventLogGapCount() == 0);
        CHECK(world.eventLogGaps().isEmpty());
        CHECK(readGaps(world.eventLogPath()).isEmpty());
        CHECK(world.eventLog().size() > int(galactic::kMaxEventLogEntries));
        const std::vector<galactic::Event> expected =
            referenceEvents(2026, 1900, config);
        CHECK(expected.size() > galactic::kMaxEventLogEntries);
        const QList<QJsonObject> logged = readEvents(world.eventLogPath());
        checkLoggedEvents(logged, expected);
        checkInMemoryMatchesFile(world);

        // Cancelling a burst seek keeps the previous Frame and log intact;
        // the next step appends in order without a gap.
        ViewerWorld cancelWorld(ViewerWorld::Mode::SingleWindow, config);
        cancelWorld.setSeed(2027);
        cancelWorld.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(cancelWorld.stepOnce());
        const QString cancelPath = cancelWorld.eventLogPath();
        const QByteArray beforeBytes = fileBytes(cancelPath);
        const int beforeEvents = cancelWorld.eventLog().size();
        const QVariantList beforeObjects = cancelWorld.objects();
        CHECK(cancelWorld.seekToTick(100000));
        CHECK(cancelWorld.seeking());
        CHECK(waitUntil([&]() {
            return cancelWorld.seeking() && cancelWorld.seekProgress() > 0.0
                && cancelWorld.seekProgress() < 1.0;
        }, 5000));
        cancelWorld.cancelSeek();
        CHECK(!cancelWorld.seeking());
        CHECK(cancelWorld.tick() == 1);
        CHECK(cancelWorld.objects() == beforeObjects);
        CHECK(fileBytes(cancelPath) == beforeBytes);
        CHECK(cancelWorld.eventLog().size() == beforeEvents);
        CHECK(cancelWorld.eventLogGapCount() == 0);
        CHECK(cancelWorld.stepOnce());
        CHECK(cancelWorld.tick() == 2);
        checkLoggedEvents(readEvents(cancelPath),
                          referenceEvents(2027, 2, config));
        CHECK(readGaps(cancelPath).isEmpty());
    }

    // --- Cancelling forward and backward seeks keeps Frame and log ---------
    {
        const galactic::WorldConfig config = fastCycleConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(777);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.stepOnce());
        CHECK(world.stepOnce());
        CHECK(world.tick() == 2);

        const QString path = world.eventLogPath();
        const QByteArray beforeBytes = fileBytes(path);
        const int beforeEvents = world.eventLog().size();
        const QVariantList beforeObjects = world.objects();
        const QVariantMap beforeCounters = world.counters();
        const quint64 beforeTick = world.tick();

        CHECK(world.seekToTick(50000));
        CHECK(world.seeking());
        CHECK(waitUntil([&]() {
            return world.seeking() && world.seekProgress() > 0.0
                && world.seekProgress() < 1.0;
        }, 5000));
        CHECK(world.tick() == beforeTick);
        CHECK(world.objects() == beforeObjects);
        CHECK(world.counters() == beforeCounters);
        CHECK(fileBytes(path) == beforeBytes);
        CHECK(world.eventLog().size() == beforeEvents);
        world.cancelSeek();
        CHECK(!world.seeking());
        CHECK(world.tick() == beforeTick);
        CHECK(world.paused());
        CHECK(world.objects() == beforeObjects);
        CHECK(world.counters() == beforeCounters);
        CHECK(fileBytes(path) == beforeBytes);
        CHECK(world.eventLog().size() == beforeEvents);
        CHECK(world.eventLogGapCount() == 0);
        processFor(60);
        CHECK(world.tick() == beforeTick);
        CHECK(fileBytes(path) == beforeBytes);

        // The next step still appends exactly the retained Frame's next tick.
        CHECK(world.stepOnce());
        CHECK(world.tick() == beforeTick + 1);
        CHECK(world.eventLog().size() > beforeEvents);
        checkLoggedEvents(readEvents(path), referenceEvents(777, beforeTick + 1, config));
        CHECK(readGaps(path).isEmpty());

        // Invalid or overflowing seek requests fail without touching anything.
        const QByteArray afterStepBytes = fileBytes(path);
        const QVariantList afterStepObjects = world.objects();
        const QVariantMap afterStepCounters = world.counters();
        CHECK(!world.seekFromText(QStringLiteral("not-a-tick")));
        CHECK(!world.seekToElapsed(-1.0));
        CHECK(!world.seeking());
        CHECK(world.tick() == beforeTick + 1);
        CHECK(world.objects() == afterStepObjects);
        CHECK(world.counters() == afterStepCounters);
        CHECK(fileBytes(path) == afterStepBytes);

        // A cancelled backward replay also restores and retains the high Frame.
        CHECK(world.seekToTick(3000));
        CHECK(waitForSeek(world));
        CHECK(world.tick() == 3000);
        const QByteArray highBytes = fileBytes(path);
        const QVariantList highObjects = world.objects();
        const int highEvents = world.eventLog().size();
        CHECK(world.seekToTick(2500));
        CHECK(world.seeking());
        CHECK(waitUntil([&]() {
            return world.seeking() && world.seekProgress() > 0.0
                && world.seekProgress() < 1.0;
        }, 5000));
        CHECK(world.tick() == 3000);
        CHECK(world.objects() == highObjects);
        CHECK(fileBytes(path) == highBytes);
        world.cancelSeek();
        CHECK(!world.seeking());
        CHECK(world.tick() == 3000);
        CHECK(world.objects() == highObjects);
        CHECK(fileBytes(path) == highBytes);
        CHECK(world.eventLog().size() == highEvents);
    }

    // --- Cancelled seek through an overflowing step discards pending gap ----
    {
        const galactic::WorldConfig config = gapStepConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(2468);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.stepOnce());
        CHECK(world.tick() == 1);
        CHECK(world.eventLogGapCount() == 1);
        const QString path = world.eventLogPath();
        const QByteArray committedBytes = fileBytes(path);
        const QVariantList committedObjects = world.objects();

        // Cancel while the seek is pending and keep the committed gap.
        bool cancelledDuringSeek = false;
        const auto progressConnection = QObject::connect(
            &world, &ViewerWorld::seekProgressChanged, &world, [&]() {
                if (cancelledDuringSeek || !world.seeking()
                    || world.seekProgress() <= 0.0 || world.seekProgress() >= 1.0)
                    return;
                CHECK(world.tick() == 1);
                CHECK(world.objects() == committedObjects);
                CHECK(fileBytes(path) == committedBytes);
                cancelledDuringSeek = true;
                world.cancelSeek();
            });
        CHECK(world.seekToTick(5000));
        CHECK(world.seeking());
        CHECK(waitUntil([&]() { return cancelledDuringSeek; }, 5000));
        QObject::disconnect(progressConnection);
        CHECK(!world.seeking());
        CHECK(world.tick() == 1);
        CHECK(world.objects() == committedObjects);
        CHECK(fileBytes(path) == committedBytes);
        CHECK(world.eventLogGapCount() == 1);
    }

    // --- Gap from one overflowing step is recorded and visible -------------
    {
        const galactic::WorldConfig config = gapStepConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(2468);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.stepOnce());
        CHECK(world.tick() == 1);
        CHECK(world.eventLogGapCount() == 1);
        CHECK(world.eventLogGaps().size() == 1);

        const std::vector<galactic::Event> expected = referenceEvents(2468, 1, config);
        galactic::World reference = galactic::World::generate(
            galactic::WorldGeometry::rectangle(1920, 1080), 2468, config);
        reference.step();
        const quint64 allEvents = reference.eventCursor();
        CHECK(allEvents > galactic::kMaxEventLogEntries);
        CHECK(reference.events().size() == galactic::kMaxEventLogEntries);
        CHECK(expected.size() == int(reference.events().size()));
        const QList<QJsonObject> logged = readEvents(world.eventLogPath());
        const QList<QJsonObject> gaps = readGaps(world.eventLogPath());
        CHECK(gaps.size() == 1);
        CHECK(logged.size() == int(reference.events().size()));

        const QJsonObject gapRow = gaps.front();
        const quint64 missing =
            quint64(gapRow.value(QStringLiteral("missingCount")).toInteger());
        CHECK(missing > 0);
        CHECK(missing == allEvents - quint64(reference.events().size()));
        CHECK(quint64(gapRow.value(QStringLiteral("fromSequence")).toInteger()) == 0);
        CHECK(quint64(gapRow.value(QStringLiteral("toSequence")).toInteger()) == missing);
        CHECK(gapRow.value(QStringLiteral("tick")).toInteger() == 1);
        CHECK(gapRow.value(QStringLiteral("elapsedSeconds")).toDouble()
              == galactic::kFixedTimestepSeconds);
        CHECK(quint64(logged.size()) + missing == allEvents);
        CHECK(logged.front().value(QStringLiteral("sequence")).toInteger()
              == qint64(missing));
        CHECK(logged.back().value(QStringLiteral("sequence")).toInteger()
              == qint64(allEvents - 1));
        CHECK(logged.front().value(QStringLiteral("kind")).toString()
              == kindName(reference.events().front().kind));
        CHECK(logged.back().value(QStringLiteral("kind")).toString()
              == kindName(reference.events().back().kind));
        CHECK(logged.front().value(QStringLiteral("tick")).toInteger()
              == qint64(reference.events().front().tick));
        CHECK(logged.back().value(QStringLiteral("tick")).toInteger()
              == qint64(reference.events().back().tick));

        // The gap line precedes the retained events and the header stays first.
        const QList<QJsonObject> rows = readJsonLines(world.eventLogPath());
        CHECK(rows.size() == 2 + logged.size());
        CHECK(rows.front().value(QStringLiteral("type")).toString() == QStringLiteral("run"));
        CHECK(rows[1].value(QStringLiteral("type")).toString() == QStringLiteral("gap"));
        const QVariantMap memoryGap = world.eventLogGaps().front().toMap();
        CHECK(memoryGap.value(QStringLiteral("missingCount")).toULongLong() == missing);
        checkInMemoryMatchesFile(world);
    }

    // --- Reseeding starts a new log with new run settings ------------------
    {
        const galactic::WorldConfig config = busyConfig();
        ViewerWorld world(ViewerWorld::Mode::SingleWindow, config);
        world.setSeed(101);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        const QString firstPath = world.eventLogPath();
        CHECK(!firstPath.isEmpty());
        CHECK(readHeader(firstPath).value(QStringLiteral("run")).toInt() == 1);
        CHECK(world.stepOnce());
        CHECK(world.stepOnce());
        const QByteArray firstBytes = fileBytes(firstPath);
        CHECK(!world.eventLog().isEmpty());

        world.setSeed(9007199254740993ULL);
        CHECK(world.seed() == 9007199254740993ULL);
        CHECK(world.tick() == 0);
        CHECK(world.paused());
        const QString secondPath = world.eventLogPath();
        CHECK(!secondPath.isEmpty());
        CHECK(secondPath != firstPath);
        CHECK(fileBytes(firstPath) == firstBytes);
        CHECK(world.eventLog().isEmpty());
        CHECK(world.eventLogGapCount() == 0);

        const QJsonObject header = readHeader(secondPath);
        CHECK(header.value(QStringLiteral("run")).toInt() == 2);
        CHECK(header.value(QStringLiteral("version")).toInt() == 1);
        CHECK(header.value(QStringLiteral("physicsVersion")).toInt() == 3);
        CHECK(header.value(QStringLiteral("physicsVersion")).toInt()
              == galactic::kPhysicsVersion);
        CHECK(!header.value(QStringLiteral("buildRevision")).toString().isEmpty());
        CHECK(header.value(QStringLiteral("seed")).toString()
              == QStringLiteral("9007199254740993"));
        CHECK(header.value(QStringLiteral("seedText")).toString()
              == QStringLiteral("9007199254740993"));
        CHECK(header.value(QStringLiteral("scene")).toString() == QStringLiteral("survey"));
        CHECK(header.value(QStringLiteral("density")).toInt() == 0);
        const QJsonObject settings = header.value(QStringLiteral("settings")).toObject();
        CHECK(settings.value(QStringLiteral("dust")).toObject()
                  .value(QStringLiteral("starFormationReferenceArea")).toDouble()
              == config.dust.starFormationReferenceArea);

        CHECK(world.stepOnce());
        const std::vector<galactic::Event> expected =
            referenceEvents(9007199254740993ULL, 1, config);
        checkLoggedEvents(readEvents(secondPath), expected);
        CHECK(readEvents(secondPath).front().value(QStringLiteral("sequence")).toInteger() == 0);
        checkInMemoryMatchesFile(world);

        // Reseeding keeps the current scene and density in the new log.
        ViewerWorld configured(ViewerWorld::Mode::SingleWindow);
        configured.setVisualScene(galactic::VisualScene::Passage, 12);
        const QString passageFirst = configured.eventLogPath();
        CHECK(readHeader(passageFirst).value(QStringLiteral("scene")).toString()
              == QStringLiteral("passage"));
        CHECK(readHeader(passageFirst).value(QStringLiteral("density")).toInt() == 12);
        const QByteArray passageBytes = fileBytes(passageFirst);
        CHECK(configured.setSeedFromText(QStringLiteral("2026")));
        CHECK(configured.seed() == 2026);
        CHECK(configured.tick() == 0);
        const QString passageSecond = configured.eventLogPath();
        CHECK(passageSecond != passageFirst);
        CHECK(fileBytes(passageFirst) == passageBytes);
        const QJsonObject secondHeader = readHeader(passageSecond);
        CHECK(secondHeader.value(QStringLiteral("seed")).toInteger() == 2026);
        CHECK(secondHeader.value(QStringLiteral("scene")).toString()
              == QStringLiteral("passage"));
        CHECK(secondHeader.value(QStringLiteral("density")).toInt() == 12);
        CHECK(secondHeader.value(QStringLiteral("run")).toInt() == 2);
        CHECK(secondHeader.value(QStringLiteral("physicsVersion")).toInt()
              == galactic::kPhysicsVersion);
        const QJsonObject effective = secondHeader.value(QStringLiteral("settings")).toObject();
        CHECK(effective.value(QStringLiteral("visualPrototype")).toBool());
        CHECK(effective.value(QStringLiteral("density")).toObject()
                  .value(QStringLiteral("starsPerLogicalPixelSquared")).toDouble() > 0.0);
    }

    // --- Colliding run timestamps reserve distinct files and directories ---
    {
        QTemporaryDir collisionDir;
        CHECK(collisionDir.isValid());
        const QString stamp = QStringLiteral("20261227T000000000Z");
        const QJsonObject header{{QStringLiteral("type"), QStringLiteral("run")}};
        constexpr int kThreads = 16;
        QVector<QThread *> threads;
        std::vector<QString> paths(kThreads);
        std::vector<QString> logErrors(kThreads);
        std::atomic<int> ready{0};
        std::atomic<bool> go{false};
        for (int i = 0; i < kThreads; ++i) {
            QThread *thread = QThread::create([&, i]() {
                ready.fetch_add(1);
                while (!go.load())
                    QThread::yieldCurrentThread();
                QJsonObject tagged = header;
                tagged.insert(QStringLiteral("marker"), i);
                ViewerEventLog log;
                log.beginRunAt(collisionDir.path(), tagged, QString::number(i), stamp);
                paths[i] = log.path();
                logErrors[i] = log.error();
            });
            threads.push_back(thread);
            thread->start();
        }
        while (ready.load() < kThreads)
            QThread::yieldCurrentThread();
        go.store(true);
        for (QThread *thread : threads) {
            CHECK(thread->wait());
            delete thread;
        }
        QSet<QString> uniquePaths;
        for (int i = 0; i < kThreads; ++i) {
            CHECK(logErrors[i].isEmpty());
            CHECK(!paths[i].isEmpty());
            CHECK(QFile::exists(paths[i]));
            uniquePaths.insert(paths[i]);
            const QJsonObject written = readHeader(paths[i]);
            CHECK(written.value(QStringLiteral("marker")).toInt() == i);
        }
        CHECK(uniquePaths.size() == kThreads);

        ViewerWorld world(ViewerWorld::Mode::SingleWindow);
        world.setSeed(555);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        const QString captures = collisionDir.filePath(QStringLiteral("captures"));
        QDir().mkpath(captures);
        QVector<QThread *> captureThreads;
        std::vector<QString> captureDirs(kThreads);
        std::vector<QString> captureErrors(kThreads);
        std::atomic<int> captureReady{0};
        std::atomic<bool> captureGo{false};
        std::atomic<int> begun{0};
        for (int i = 0; i < kThreads; ++i) {
            QThread *thread = QThread::create([&, i]() {
                ViewerCapture capture;
                capture.setDirectory(captures);
                captureReady.fetch_add(1);
                while (!captureGo.load())
                    QThread::yieldCurrentThread();
                const QVariantMap plan = capture.beginCaptureAt(
                    &world, 960.0, 540.0, 1.0, 640.0, 480.0, 0, stamp);
                if (plan.value(QStringLiteral("ok")).toBool()) {
                    captureDirs[i] = plan.value(QStringLiteral("directory")).toString();
                } else {
                    captureErrors[i] = plan.value(QStringLiteral("error")).toString();
                }
                const int started = begun.fetch_add(1) + 1;
                while (begun.load() < kThreads)
                    QThread::yieldCurrentThread();
                Q_UNUSED(started);
                if (i % 2 == 1 && !captureDirs[i].isEmpty())
                    capture.cancelCapture(captureDirs[i]);
            });
            captureThreads.push_back(thread);
            thread->start();
        }
        while (captureReady.load() < kThreads)
            QThread::yieldCurrentThread();
        captureGo.store(true);
        for (QThread *thread : captureThreads) {
            CHECK(thread->wait());
            delete thread;
        }
        QSet<QString> uniqueDirs;
        for (int i = 0; i < kThreads; ++i) {
            CHECK(captureErrors[i].isEmpty());
            CHECK(!captureDirs[i].isEmpty());
            uniqueDirs.insert(captureDirs[i]);
            if (i % 2 == 0) {
                CHECK(QDir(captureDirs[i]).exists());
                CHECK(QDir(captureDirs[i]).removeRecursively());
            } else {
                CHECK(!QDir(captureDirs[i]).exists());
            }
        }
        CHECK(uniqueDirs.size() == kThreads);
    }

    // --- An unwritable log location is visible without losing events ------
    {
        const QByteArray savedStateHome = qgetenv("XDG_STATE_HOME");
        QTemporaryDir badStateDir;
        CHECK(badStateDir.isValid());
        QFile blocker(badStateDir.filePath(QStringLiteral("galactic-chaos-viewer")));
        CHECK(blocker.open(QIODevice::WriteOnly));
        blocker.write("not a directory\n");
        blocker.close();
        CHECK(qputenv("XDG_STATE_HOME", badStateDir.path().toUtf8()));

        ViewerWorld world(ViewerWorld::Mode::SingleWindow, busyConfig());
        world.setSeed(31);
        world.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(world.eventLogPath().isEmpty());
        CHECK(!world.eventLogError().isEmpty());
        CHECK(world.eventLog().isEmpty());
        CHECK(world.stepOnce());
        CHECK(world.eventLog().size() > 0);
        CHECK(!world.eventLogError().isEmpty());
        CHECK(world.eventLogPath().isEmpty());

        CHECK(qputenv("XDG_STATE_HOME", savedStateHome));
        ViewerWorld recovered(ViewerWorld::Mode::SingleWindow, busyConfig());
        recovered.setSeed(32);
        recovered.setVisualScene(galactic::VisualScene::Survey, 0);
        CHECK(!recovered.eventLogPath().isEmpty());
        CHECK(recovered.eventLogError().isEmpty());
        CHECK(QFile::exists(recovered.eventLogPath()));
    }

    return gctest::report("viewer-single-window-events");
}
