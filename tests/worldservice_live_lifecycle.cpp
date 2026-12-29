// Ticket #24 / #19: live, end-to-end lifecycle proof against the real
// WorldService binary on a disposable session bus (CTest runs this under
// dbus-run-session via tests/run-worldservice-lifecycle.sh).
//
// Modes:
//   ghost    seeded high-mass scenario until supernovae/black holes: a
//            connected client drops the removed star, never redraws it, and
//            sees the companion supernova remnant and black holes.
//   bigbang  a compressed cycle restarts the universe under a connected
//            client: old objects are replaced, and a pre-restart cursor
//            (QueryDelta) converges on a fresh Snapshot, including the
//            cursor-older-than-the-log fallback.
//   owner    #19: the service is killed mid-stream; the client discards its
//            cursor and stale objects, and refetches a Snapshot when a new
//            owner registers.
#include "core/starprojection.h"
#include "core/world.h"
#include "dbusdecode.h"
#include "worldserviceclient.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHash>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>

namespace {

constexpr auto kService = "org.nachotek.GalacticChaos.WorldService";
constexpr auto kPath = "/org/nachotek/GalacticChaos/World";
constexpr auto kInterface = "org.nachotek.GalacticChaos.World1";

// How long a started service may take to own kService on the bus.
constexpr int kNameOwnershipTimeoutMs = 10000;

int g_failures = 0;

void check(bool condition, const char *what)
{
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

QString serviceBinary()
{
    const QByteArray path = qgetenv("WORLDSERVICE");
    if (path.isEmpty()) {
        std::fprintf(stderr, "WORLDSERVICE is not set\n");
        std::exit(2);
    }
    return QString::fromLocal8Bit(path);
}

// Pump the event loop until predicate is true or the deadline passes.
bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (predicate()) {
            return true;
        }
        QThread::msleep(2);
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return predicate();
}

// The pid behind kService on this bus, or -1 while nobody owns it.
qint64 serviceOwnerPid()
{
    QDBusInterface bus(QStringLiteral("org.freedesktop.DBus"),
                       QStringLiteral("/org/freedesktop/DBus"),
                       QStringLiteral("org.freedesktop.DBus"), QDBusConnection::sessionBus());
    const QDBusReply<uint> reply =
        bus.call(QStringLiteral("GetConnectionUnixProcessID"), QString::fromLatin1(kService));
    return reply.isValid() ? qint64(reply.value()) : -1;
}

// True once the service this test started is the one behind kService.
bool ownsName(const QProcess *process)
{
    return serviceOwnerPid() == process->processId();
}

// The service's stderr is captured (startService), so it never reaches the test
// output by itself. Show it with the child's exit status and, when somebody
// else owns kService, who that is.
void reportService(const char *what, QProcess *process, const QByteArray &log)
{
    QByteArray captured = log;
    captured += process->readAllStandardOutput();
    if (process->state() == QProcess::NotRunning) {
        if (process->exitStatus() == QProcess::NormalExit) {
            std::fprintf(stderr, "%s: the service exited with code %d\n", what,
                         process->exitCode());
        } else {
            std::fprintf(stderr, "%s: the service was killed by a signal\n", what);
        }
    } else {
        std::fprintf(stderr, "%s: the service (pid %lld) is still running\n", what,
                     static_cast<long long>(process->processId()));
    }
    std::fprintf(stderr, "--- service output ---\n%s--- end of service output ---\n",
                 captured.constData());
    const qint64 owner = serviceOwnerPid();
    if (owner != process->processId()) {
        QString who = QStringLiteral("nobody");
        if (owner > 0) {
            const QString exe = QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(owner));
            who = exe.isEmpty() ? QStringLiteral("pid %1").arg(owner)
                                : QStringLiteral("pid %1 (%2)").arg(owner).arg(exe);
        }
        std::fprintf(stderr, "%s is owned by %s, not by the service this test started\n",
                     kService, who.toLocal8Bit().constData());
    }
}

QProcess *startService(const QStringList &args, QByteArray *log)
{
    auto *process = new QProcess;
    process->setProcessChannelMode(QProcess::MergedChannels);
    // Drain stderr so the pipe never fills; keep the banner for diagnostics.
    // Connected before start(): the ownership wait below already pumps events.
    QObject::connect(process, &QProcess::readyReadStandardOutput, [process, log]() {
        if (log) {
            log->append(process->readAllStandardOutput());
        } else {
            process->readAllStandardOutput();
        }
    });
    // These lifecycle scenarios exercise simulation/epoch behaviour, not
    // topology intake, so they opt in to the built-in fixture explicitly (the
    // activated path would otherwise defer). The activation test covers the
    // argument-less path.
    QStringList effective = args;
    if (!effective.contains(QStringLiteral("--topology"))
        && !effective.contains(QStringLiteral("--topology-json"))
        && !effective.contains(QStringLiteral("--default-topology"))) {
        effective.prepend(QStringLiteral("--default-topology"));
    }
    process->start(serviceBinary(), effective);
    if (!process->waitForStarted(5000)) {
        std::fprintf(stderr, "service failed to start\n");
        std::exit(2);
    }
    // waitForStarted() only proves the child ran exec(). Every call in these
    // scenarios goes to the well-known name, and a call that reaches the bus
    // before this child owns the name makes it start whatever the host has
    // installed under that name. With the .service file installed, that copy
    // then races this child for the name; when it wins the scenario can never
    // give it a topology (#36). So nothing calls the name until this child is
    // the owner. Stop waiting once the child has exited without it.
    waitUntil(
        [process]() {
            return process->state() == QProcess::NotRunning || ownsName(process);
        },
        kNameOwnershipTimeoutMs);
    if (!ownsName(process)) {
        reportService("started service does not own the bus name", process,
                      log ? *log : QByteArray());
        delete process;
        std::exit(2);
    }
    return process;
}

// A failed scenario shows the service's captured log before it is killed.
void stopService(QProcess *&process, const QByteArray &log)
{
    if (!process) {
        return;
    }
    if (g_failures != 0) {
        reportService("a check failed while this service was running", process, log);
    }
    process->kill();
    process->waitForFinished(5000);
    delete process;
    process = nullptr;
}

QVariantMap callSnapshot()
{
    QDBusInterface api(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QDBusConnection::sessionBus());
    const QDBusReply<QVariantMap> reply = api.call(QStringLiteral("Snapshot"));
    if (!reply.isValid()) {
        return {};
    }
    return reply.value();
}

QVariantMap callQueryDelta(qulonglong cursor)
{
    QDBusInterface api(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                       QString::fromLatin1(kInterface), QDBusConnection::sessionBus());
    const QDBusReply<QVariantMap> reply =
        api.call(QStringLiteral("QueryDelta"), QVariant::fromValue<qulonglong>(cursor));
    if (!reply.isValid()) {
        return {};
    }
    return reply.value();
}

QHash<QString, QVariantMap> objectsById(const QVariantList &objects)
{
    QHash<QString, QVariantMap> out;
    for (const QVariant &entry : objects) {
        const QVariantMap map = entry.toMap();
        out.insert(map.value(QStringLiteral("id")).toString(), map);
    }
    return out;
}

QString kindOf(const QVariantMap &map)
{
    return map.value(QStringLiteral("kind")).toString();
}

// The client's object list is a QVariantList; reuse the bridge decoder for
// lists that arrive wrapped (it handles both).
QHash<QString, QVariantMap> clientObjects(const WorldServiceClient &client)
{
    return objectsById(client.objects());
}

// --- ghost ----------------------------------------------------------------

int runGhost()
{
    QByteArray log;
    // Short massive-star lifespan plus a high mass ceiling: supernovae happen
    // within a couple of simulated seconds and the most massive progenitors
    // leave black holes (#8). Speed 4 keeps the whole event stream visible.
    QProcess *service = startService({QStringLiteral("--speed"), QStringLiteral("4"),
                                      QStringLiteral("--publish-hz"), QStringLiteral("60"),
                                      QStringLiteral("--seed"), QStringLiteral("7"),
                                      QStringLiteral("--world-config"),
                                      QStringLiteral("max-star-mass=25,star-lifespan=4")},
                                     &log);

    WorldServiceClient client;
    // Exercise the wallpaper's SnapshotRender/Delta path on a non-dense World.
    client.setProperty("renderOnly", true);
    QSet<QString> seenIds;
    QSet<QString> removedIds;
    QHash<QString, QVariantMap> previous;
    QHash<QString, QVariantMap> lastRemovedState;
    int removals = 0;
    int ghostViolations = 0;
    bool sawRemnant = false;
    bool sawBlackHole = false;
    int objectsChangedEvents = 0;
    qint64 removalEventIndex = -1;
    double removalX = 0.0;
    double removalY = 0.0;

    QObject::connect(&client, &WorldServiceClient::objectsChanged, [&]() {
        ++objectsChangedEvents;
        const QHash<QString, QVariantMap> current = clientObjects(client);
        // Detect removals and ghosts. A vanished id must never come back.
        for (auto it = previous.cbegin(); it != previous.cend(); ++it) {
            if (!current.contains(it.key())) {
                ++removals;
                removedIds.insert(it.key());
                lastRemovedState.insert(it.key(), it.value());
                if (removalEventIndex < 0) {
                    removalEventIndex = objectsChangedEvents;
                    removalX = it.value().value(QStringLiteral("x")).toDouble();
                    removalY = it.value().value(QStringLiteral("y")).toDouble();
                }
            }
        }
        for (const QString &id : removedIds) {
            if (current.contains(id)) {
                ++ghostViolations;
            }
        }
        for (const QVariantMap &map : current) {
            const QString kind = kindOf(map);
            if (kind == QLatin1String("supernova-remnant")) {
                sawRemnant = true;
            }
            if (kind == QLatin1String("blackhole")) {
                sawBlackHole = true;
            }
        }
        previous = current;
        for (const QString &id : current.keys()) {
            seenIds.insert(id);
        }
    });

    client.start();
    check(waitUntil([&]() { return client.status() == WorldServiceClient::Ready; }, 15000),
          "client becomes Ready against the live service");
    check(client.objects().size() > 1, "connected client receives the live object set");

    // Wait for a removal that has a companion dust cloud at the star's last
    // position (a supernova, not a galaxy merge).
    bool sawSupernovaRemoval = false;
    QElapsedTimer window;
    window.start();
    while (window.elapsed() < 20000 && !sawSupernovaRemoval) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (removalEventIndex < 0) {
            QThread::msleep(2);
            continue;
        }
        const QHash<QString, QVariantMap> current = clientObjects(client);
        for (auto it = lastRemovedState.cbegin(); it != lastRemovedState.cend(); ++it) {
            if (current.contains(it.key())) {
                continue;
            }
            if (kindOf(it.value()) != QLatin1String("star")) {
                continue;
            }
            const double rx = it.value().value(QStringLiteral("x")).toDouble();
            const double ry = it.value().value(QStringLiteral("y")).toDouble();
            for (const QVariantMap &map : current) {
                if (kindOf(map) != QLatin1String("supernova-remnant")) {
                    continue;
                }
                const double dx = map.value(QStringLiteral("x")).toDouble() - rx;
                const double dy = map.value(QStringLiteral("y")).toDouble() - ry;
                if (std::sqrt(dx * dx + dy * dy) < 120.0) {
                    sawSupernovaRemoval = true;
                }
            }
        }
        if (!sawSupernovaRemoval) {
            QThread::msleep(2);
        }
    }
    check(sawSupernovaRemoval, "a star disappears with a supernova remnant at its position");
    check(sawRemnant, "supernova remnants are published to the client");
    check(sawBlackHole, "black holes are published with their own kind");

    // Keep the client connected for a further window; the removed star must
    // never be redrawn ("within N publishes and never reappears").
    const int baseline = objectsChangedEvents;
    check(waitUntil([&]() { return objectsChangedEvents >= baseline + 150; }, 10000),
          "the client keeps receiving publishes after the removal");
    check(ghostViolations == 0, "no removed star is ever redrawn by the client");
    check(removals > 0, "the connected client observed removals");
    check(!removedIds.isEmpty(), "removal ids recorded");

    std::printf("ghost: removals=%d events=%d ghosts=%d remnant=%d blackhole=%d\n", removals,
                objectsChangedEvents, ghostViolations, int(sawRemnant), int(sawBlackHole));

    client.stop();
    stopService(service, log);
    return g_failures == 0 ? 0 : 1;
}

// --- big bang --------------------------------------------------------------

// The service world is a pure function of the step count: SimulationHost steps
// the core at the fixed timestep and the core carries no wall-clock state, so
// the published state at tick T equals World::generate(seed) stepped T times
// (the restart happens inside step()). This reference world lets the test
// compare the live client against an independently computed authority.
class ReferenceWorld {
public:
    ReferenceWorld(const galactic::WorldConfig &config, std::uint64_t seed)
        : world_(galactic::World::generate(defaultTopology(), seed, config))
    {
    }

    void advanceTo(std::uint64_t tick)
    {
        while (world_.tick() < tick) {
            world_.step();
        }
    }

    std::uint64_t tick() const { return world_.tick(); }
    std::uint64_t cycleIndex() const { return world_.cycleIndex(); }

    // id -> {kind, x, y} using the same kind strings simhost publishes.
    QHash<QString, QVariantMap> state() const
    {
        QHash<QString, QVariantMap> out;
        auto add = [&out](std::uint64_t id, const char *kind, double x, double y) {
            QVariantMap map;
            map.insert(QStringLiteral("id"), QString::number(id));
            map.insert(QStringLiteral("kind"), QString::fromLatin1(kind));
            map.insert(QStringLiteral("x"), x);
            map.insert(QStringLiteral("y"), y);
            out.insert(QString::number(id), map);
        };
        for (const galactic::Galaxy &galaxy : world_.galaxies()) {
            add(galaxy.central.id,
                galaxy.central.type == galactic::CentralMassType::BlackHole
                    ? "blackhole" : "central",
                galaxy.central.position.x, galaxy.central.position.y);
            for (const galactic::Star &star : galaxy.stars) {
                add(star.id, "star", star.position.x, star.position.y);
            }
        }
        const auto horizons = galactic::projectionHorizons(world_);
        for (const galactic::Galaxy &galaxy : world_.galaxies()) {
            const galactic::StarProjection projection(world_, galaxy);
            for (const galactic::SupernovaRemnant &remnant : galaxy.remnants) {
                if (remnant.alive()) {
                    const galactic::Vec2 drawn =
                        projection.position(remnant.position, horizons);
                    add(remnant.id, "supernova-remnant", drawn.x, drawn.y);
                }
            }
        }
        for (const galactic::BlackHole &hole : world_.blackHoles()) {
            add(hole.id, "blackhole", hole.position.x, hole.position.y);
        }
        for (const galactic::Nebula &nebula : world_.nebulae()) {
            add(nebula.id, "nebula", nebula.position.x, nebula.position.y);
        }
        for (const galactic::Debris &piece : world_.debris()) {
            add(piece.id, "debris", piece.position.x, piece.position.y);
        }
        return out;
    }

    static galactic::Topology defaultTopology()
    {
        return galactic::Topology({
            galactic::DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
            galactic::DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0},
        });
    }

private:
    galactic::World world_;
};

// Compares published/client objects with the reference state: same id set,
// same kind and identical World positions.
int compareStates(const QHash<QString, QVariantMap> &actual,
                  const QHash<QString, QVariantMap> &expected, const char *label)
{
    if (actual.keys().size() != expected.keys().size()) {
        std::fprintf(stderr, "state mismatch (%s): %d objects vs %d expected\n", label,
                     int(actual.size()), int(expected.size()));
        return 1;
    }
    int bad = 0;
    for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
        const auto got = actual.constFind(it.key());
        if (got == actual.cend()) {
            ++bad;
            continue;
        }
        const double dx = got->value(QStringLiteral("x")).toDouble()
            - it->value(QStringLiteral("x")).toDouble();
        const double dy = got->value(QStringLiteral("y")).toDouble()
            - it->value(QStringLiteral("y")).toDouble();
        if (kindOf(*got) != kindOf(*it) || std::fabs(dx) > 1e-9 || std::fabs(dy) > 1e-9) {
            ++bad;
        }
    }
    if (bad != 0) {
        std::fprintf(stderr, "state mismatch (%s): %d bad objects\n", label, bad);
    }
    return bad;
}

int runBigBang()
{
    galactic::WorldConfig config;
    config.cycle.cycleDurationSeconds = 30.0;
    config.cycle.collapseDurationSeconds = 2.0;
    // The endgame is dust-triggered (#26), so compress the dust economy too:
    // a tiny reservoir drained by a fast formation cadence restarts the
    // universe within tens of simulated seconds (well under one wall second at
    // --speed 60), letting the client hold a pre-restart snapshot.
    config.dust.dustPerLogicalPixelSquared = 6.0e-5;
    config.dust.starFormationMeanIntervalSeconds = 10.0;
    ReferenceWorld reference(config, 7);

    QByteArray log;
    // A short but not instantaneous universe: the client connects and holds a
    // pre-restart snapshot, then the universe restarts underneath it.
    QProcess *service = startService({QStringLiteral("--speed"), QStringLiteral("60"),
                                      QStringLiteral("--publish-hz"), QStringLiteral("60"),
                                      QStringLiteral("--seed"), QStringLiteral("7"),
                                      QStringLiteral("--world-config"),
                                      QStringLiteral("cycle-seconds=30,collapse-seconds=2,"
                                                     "dust-per-pixel=0.00006,"
                                                     "star-formation-interval=10")},
                                     &log);

    WorldServiceClient client;
    int statusDrops = 0;
    bool wasReady = false;
    QObject::connect(&client, &WorldServiceClient::statusChanged, [&]() {
        if (client.status() == WorldServiceClient::Ready) {
            wasReady = true;
        } else if (wasReady) {
            ++statusDrops;
        }
    });

    client.start();
    check(waitUntil([&]() { return client.status() == WorldServiceClient::Ready; }, 15000),
          "client becomes Ready before the restart");
    check(waitUntil([&]() { return client.tick() > 60; }, 15000),
          "client advances past the epoch before the restart");

    // Pre-restart snapshot, compared exactly against the reference world.
    const QVariantMap beforeSnapshot = callSnapshot();
    const qulonglong beforeTick = beforeSnapshot.value(QStringLiteral("tick")).toULongLong();
    const QVariantList beforeObjects =
        gc::decodeObjectArray(beforeSnapshot.value(QStringLiteral("objects")));
    check(beforeObjects.size() > 1, "pre-restart snapshot has objects");
    reference.advanceTo(beforeTick);
    check(reference.cycleIndex() == 0, "pre-restart reference is still cycle 0");
    const int preMismatch =
        compareStates(objectsById(beforeObjects), reference.state(), "pre-restart");
    check(preMismatch == 0, "pre-restart client-visible state matches the deterministic core");
    const bool preHadClouds = [&]() {
        for (const QVariant &entry : beforeObjects) {
            const QString kind = kindOf(entry.toMap());
            if (kind == QLatin1String("nebula") || kind == QLatin1String("supernova-remnant")) {
                return true;
            }
        }
        return false;
    }();
    check(preHadClouds, "clouds are published in Snapshot");

    // Wait, with the client connected, until the reference cycle restarts.
    bool restartObserved = false;
    QElapsedTimer window;
    window.start();
    while (window.elapsed() < 45000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        reference.advanceTo(client.tick());
        if (reference.cycleIndex() >= 1) {
            restartObserved = true;
            break;
        }
        QThread::msleep(2);
    }
    check(restartObserved, "the connected client observes the universe restart");
    check(statusDrops == 0, "the client stays Ready across the restart");

    // Post-restart snapshot: the new universe, not the old objects at the new
    // tick. Compare exactly against the reference world at the same tick.
    const QVariantMap afterSnapshot = callSnapshot();
    const qulonglong afterTick = afterSnapshot.value(QStringLiteral("tick")).toULongLong();
    const QVariantList afterObjects =
        gc::decodeObjectArray(afterSnapshot.value(QStringLiteral("objects")));
    check(afterTick > beforeTick, "the authority tick stays monotone across the restart");
    reference.advanceTo(afterTick);
    check(reference.cycleIndex() == 1, "post-restart reference is a fresh universe (cycle 1)");
    check(compareStates(objectsById(afterObjects), reference.state(), "post-restart") == 0,
          "post-restart client-visible state matches the fresh deterministic universe");

    // Old objects did not survive as objects: every pre-restart id that still
    // exists is at a completely different World position (the ids were reused
    // by the new universe, they do not continue the old bodies).
    const QHash<QString, QVariantMap> beforeById = objectsById(beforeObjects);
    const QHash<QString, QVariantMap> afterById = objectsById(afterObjects);
    int reused = 0;
    int stillInPlace = 0;
    for (auto it = beforeById.cbegin(); it != beforeById.cend(); ++it) {
        const auto now = afterById.constFind(it.key());
        if (now == afterById.cend()) {
            continue;
        }
        ++reused;
        const double dx = now->value(QStringLiteral("x")).toDouble()
            - it->value(QStringLiteral("x")).toDouble();
        const double dy = now->value(QStringLiteral("y")).toDouble()
            - it->value(QStringLiteral("y")).toDouble();
        if (std::sqrt(dx * dx + dy * dy) < 5.0) {
            ++stillInPlace;
        }
    }
    check(reused > 0, "object ids are reused across the restart");
    check(stillInPlace == 0, "no pre-restart object survives at its old position");

    // Pre-restart cursor: replay the retained change log and compare with the
    // reference state at the log's toTick (exact, no wall-clock race).
    const QVariantMap deltaReply = callQueryDelta(beforeTick);
    const qulonglong fromTick = deltaReply.value(QStringLiteral("fromTick")).toULongLong();
    const qulonglong toTick = deltaReply.value(QStringLiteral("toTick")).toULongLong();
    const QVariantList deltas = gc::decodeObjectArray(deltaReply.value(QStringLiteral("deltas")));
    check(fromTick <= beforeTick && toTick >= beforeTick,
          "QueryDelta covers the pre-restart cursor");

    QHash<QString, QVariantMap> replayed = beforeById;
    int replayRemovals = 0;
    for (const QVariant &entry : deltas) {
        const QVariantMap delta = entry.toMap();
        const QVariantList changes = gc::decodeObjectArray(delta.value(QStringLiteral("objects")));
        for (const QVariant &changeValue : changes) {
            const QVariantMap change = changeValue.toMap();
            const QString id = change.value(QStringLiteral("id")).toString();
            if (change.value(QStringLiteral("removed")).toBool()) {
                replayed.remove(id);
                ++replayRemovals;
            } else {
                replayed.insert(id, change);
            }
        }
    }
    reference.advanceTo(toTick);
    check(compareStates(replayed, reference.state(), "cursor replay") == 0,
          "pre-restart cursor replay yields the same state as a fresh Snapshot");

    std::printf("bigbang: tick %llu -> %llu cycle 0 -> 1 reused=%d still-in-place=%d "
                "replay-removals=%d objects=%d\n",
                static_cast<unsigned long long>(beforeTick),
                static_cast<unsigned long long>(afterTick), reused, stillInPlace, replayRemovals,
                int(afterObjects.size()));

    client.stop();
    stopService(service, log);

    // --- cursor older than the change log (fallback path) ------------------
    QByteArray logB;
    // Exercise replay rollover with the sparse protocol fixture at 60 Hz.
    QProcess *serviceB = startService({QStringLiteral("--density"), QStringLiteral("0"),
                                       QStringLiteral("--publish-hz"), QStringLiteral("60"),
                                       QStringLiteral("--log-ticks"), QStringLiteral("20")},
                                      &logB);
    WorldServiceClient clientB;
    clientB.start();
    check(waitUntil([&]() { return clientB.status() == WorldServiceClient::Ready; }, 15000),
          "fallback client becomes Ready");
    check(waitUntil([&]() { return clientB.tick() > 500; }, 15000),
          "fallback client sees the log roll over");
    const QVariantMap ancientReply = callQueryDelta(1);
    const qulonglong ancientFrom = ancientReply.value(QStringLiteral("fromTick")).toULongLong();
    const qulonglong ancientTo = ancientReply.value(QStringLiteral("toTick")).toULongLong();
    check(ancientFrom > 1, "a cursor older than the change log signals the Snapshot fallback");
    check(ancientTo >= ancientFrom, "fallback reply still reports the authority's log range");
    clientB.stop();
    stopService(serviceB, logB);

    return g_failures == 0 ? 0 : 1;
}

// --- owner loss (#19) ------------------------------------------------------

int runOwnerLoss()
{
    QByteArray log;
    // Keep native publication and cursor handling in this epoch check.
    // The activation test covers owner replacement at the default density.
    const QStringList args{QStringLiteral("--density"), QStringLiteral("64")};
    QProcess *service = startService(args, &log);

    WorldServiceClient client;
    client.start();
    check(waitUntil([&]() { return client.status() == WorldServiceClient::Ready; }, 15000),
          "client becomes Ready against the first owner");
    const int firstObjects = int(client.objects().size());
    check(waitUntil([&]() { return client.tick() > 100; }, 8000),
          "first epoch publishes a live tick");
    const qulonglong firstLiveTick = client.tick();
    check(firstObjects > 1, "first epoch publishes a live object set");
    check(client.cursor() > 0, "client holds a cursor after the first snapshot");

    // Kill the authority mid-stream on the private test bus.
    stopService(service, log);

    check(waitUntil([&]() { return client.status() == WorldServiceClient::Disconnected; }, 10000),
          "client notices the owner is gone");
    check(client.objects().isEmpty(), "client discards its stale objects on owner loss");
    check(client.cursor() == 0, "client discards its cursor on owner loss");

    // A new owner registers: the client must reset and refetch a Snapshot.
    service = startService(args, &log);
    check(waitUntil([&]() { return client.status() == WorldServiceClient::Ready; }, 15000),
          "client refetches a Snapshot when a new owner registers");
    check(!client.objects().isEmpty(), "client has a fresh object set from the new epoch");
    check(waitUntil([&]() { return client.tick() > 0; }, 5000),
          "the new epoch publishes a live tick");
    check(client.cursor() > 0, "client cursor is re-established from the new epoch");
    check(client.tick() < firstLiveTick,
          "the new epoch restarts its tick (no stale cursor reuse)");
    check(client.revision() >= 1, "new epoch Snapshot carries a revision");

    std::printf("owner: tick %llu -> %llu objects %d -> %d\n",
                static_cast<unsigned long long>(firstLiveTick),
                static_cast<unsigned long long>(client.tick()), firstObjects,
                int(client.objects().size()));

    client.stop();
    stopService(service, log);
    return g_failures == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString mode = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("ghost");
    if (mode == QLatin1String("ghost")) {
        return runGhost();
    }
    if (mode == QLatin1String("bigbang")) {
        return runBigBang();
    }
    if (mode == QLatin1String("owner")) {
        return runOwnerLoss();
    }
    std::fprintf(stderr, "unknown mode %s\n", qPrintable(mode));
    return 2;
}
