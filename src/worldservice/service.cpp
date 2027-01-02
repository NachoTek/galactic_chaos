#include "worldservice/service.h"
#include "render/denseframe.h"
#include "render/starpoints.h"

#include <QDataStream>
#include <QDateTime>
#include <QLoggingCategory>
#include <QJsonDocument>
#include <QIODevice>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QSet>
#include <QElapsedTimer>
#include <QFile>
#include <QTimer>
#include <QVariant>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <deque>
#include <string>
#include <vector>

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

Q_LOGGING_CATEGORY(cycleTrace, "galacticchaos.visual.cycle", QtWarningMsg)
Q_LOGGING_CATEGORY(publishTrace, "galacticchaos.pacing.publish", QtWarningMsg)
Q_LOGGING_CATEGORY(publicationTrace, "galacticchaos.pacing.publication", QtWarningMsg)
Q_LOGGING_CATEGORY(worldTrace, "galacticchaos.pacing.world", QtWarningMsg)

namespace {

qint64 monotonicNowNs()
{
#ifdef Q_OS_LINUX
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return static_cast<qint64>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
#endif
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

QDBusUnixFileDescriptor shareStarPoints(const QByteArray &points)
{
#ifdef Q_OS_LINUX
    if (QDBusConnection::sessionBus().connectionCapabilities().testFlag(QDBusConnection::UnixFileDescriptorPassing)) {
        const int fd = memfd_create("galactic-chaos-stars", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        if (fd < 0)
            return {};

        QFile file;
        if (!file.open(fd, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) {
            close(fd);
            return {};
        }

        // All containments see the same immutable byte range, even when
        // a recipient retains its descriptor after the next Frame.
        constexpr int seals = F_SEAL_WRITE | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
        if (file.write(points) == points.size() && file.flush() && fcntl(fd, F_ADD_SEALS, seals) == 0)
            return QDBusUnixFileDescriptor(fd);
    }
#else
    Q_UNUSED(points)
#endif
    return {};
}

QByteArray packObjects(const QVariantList &objects)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << objects;
    return bytes;
}

void sendCompatibilitySignals(const QDBusConnection &bus, qulonglong tick, qulonglong elapsedUsec,
                              const QByteArray &objects, const QVariantList &changes)
{
    const auto path = QString::fromLatin1(WorldService::kObjectPath);
    const auto interface = QStringLiteral("org.nachotek.GalacticChaos.World1");
    auto dense = QDBusMessage::createSignal(path, interface, QStringLiteral("DenseFrame"));
    dense << tick << elapsedUsec << objects;
    bus.send(dense);
    auto delta = QDBusMessage::createSignal(path, interface, QStringLiteral("Delta"));
    delta << tick << elapsedUsec << QVariant::fromValue(changes);
    bus.send(delta);
}

QDBusPendingCall waitForBusDrain(const QDBusConnection &bus)
{
    // A reply on the same connection confirms that the daemon has read all
    // preceding messages. Merely queuing a signal in libdbus is not enough.
    return bus.asyncCall(QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("GetId")));
}

QVariantMap deltaEntryMap(const WorldService::DeltaEntry &entry)
{
    QVariantMap map;
    map.insert(QStringLiteral("tick"), entry.tick);
    map.insert(QStringLiteral("elapsedUsec"), entry.elapsedUsec);
    map.insert(QStringLiteral("objects"), entry.changes);
    return map;
}

QVariantList topologyViewList(const galactic::Topology &topology)
{
    QVariantList views;
    for (const galactic::DisplayRect &d : topology.displays()) {
        QVariantMap view;
        view.insert(QStringLiteral("id"), QString::fromStdString(d.id));
        view.insert(QStringLiteral("x"), d.x);
        view.insert(QStringLiteral("y"), d.y);
        view.insert(QStringLiteral("w"), d.width);
        view.insert(QStringLiteral("h"), d.height);
        view.insert(QStringLiteral("dpr"), d.devicePixelRatio);
        views.append(view);
    }
    return views;
}

// Accepts a value that arrived over the bus (QDBusArgument wrapping a{sv}) or a
// plain QVariantMap (direct call from a test/QML bridge).
QVariantMap decodeDict(const QVariant &value)
{
    if (value.metaType().id() == qMetaTypeId<QDBusArgument>()) {
        QVariantMap map;
        value.value<QDBusArgument>() >> map;
        return map;
    }
    if (value.canConvert<QDBusVariant>()) {
        return decodeDict(value.value<QDBusVariant>().variant());
    }
    return value.toMap();
}

// Same validation rules as the JSON topology parser in main.cpp: entries are
// rejected, never clamped, so a malformed client cannot silently deform the
// World. `w`/`h` are accepted as aliases for width/height.
bool parseTopologyViews(const QVariantList &views, galactic::Topology *out, QString *error)
{
    std::vector<galactic::DisplayRect> displays;
    for (const QVariant &entry : views) {
        const QVariantMap object = decodeDict(entry);
        const QString id = object.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            continue;
        }
        auto number = [&object](const char *key, bool *ok) -> double {
            const QVariant v = object.value(QLatin1String(key));
            if (!v.isValid() || !v.canConvert<double>()) {
                *ok = false;
                return 0.0;
            }
            bool converted = false;
            const double d = v.toDouble(&converted);
            *ok = converted;
            return d;
        };
        bool haveX = false, haveY = false, haveW = false, haveH = false;
        const double x = number("x", &haveX);
        const double y = number("y", &haveY);
        double w = number("width", &haveW);
        if (!haveW) {
            w = number("w", &haveW);
        }
        double h = number("height", &haveH);
        if (!haveH) {
            h = number("h", &haveH);
        }
        bool haveDpr = false;
        double dpr = number("dpr", &haveDpr);
        if (!haveDpr) {
            dpr = 1.0;
        }
        if (!haveX || !haveY || !haveW || !haveH || w <= 0.0 || h <= 0.0 || dpr <= 0.0) {
            continue;
        }
        displays.push_back(galactic::DisplayRect{id.toStdString(), x, y, w, h, dpr});
    }
    if (displays.empty()) {
        if (error) {
            *error = QStringLiteral("topology contained no valid outputs");
        }
        return false;
    }
    *out = galactic::Topology(std::move(displays));
    return true;
}

// Strict parser for RefreshTopology: unlike SetTopology's tolerant ingestion
// (which preserves its historical skip-invalid-entry semantics), a refresh is
// a complete authoritative replacement and must never partially apply or
// silently drop an output. Every entry must be a dict with a unique non-empty
// string id and finite positive geometry/DPR.
bool strictNumber(const QVariantMap &object, const char *key, double *out, QString *error)
{
    const QVariant raw = object.value(QLatin1String(key));
    if (!raw.isValid()) {
        if (error) {
            *error = QStringLiteral("output is missing '%1'").arg(QLatin1String(key));
        }
        return false;
    }
    QVariant value = raw;
    if (value.metaType().id() == qMetaTypeId<QDBusVariant>()) {
        value = value.value<QDBusVariant>().variant();
    }
    const int typeId = value.metaType().id();
    if (typeId == QMetaType::QString || typeId == QMetaType::QByteArray
        || typeId == QMetaType::Bool || !value.canConvert<double>()) {
        if (error) {
            *error = QStringLiteral("output '%1' is not numeric").arg(QLatin1String(key));
        }
        return false;
    }
    bool converted = false;
    const double number = value.toDouble(&converted);
    if (!converted || !std::isfinite(number)) {
        if (error) {
            *error = QStringLiteral("output '%1' is not finite").arg(QLatin1String(key));
        }
        return false;
    }
    *out = number;
    return true;
}

bool strictAliasNumber(const QVariantMap &object, const char *primary, const char *alias,
                       double *out, QString *error)
{
    if (object.contains(QLatin1String(primary))) {
        return strictNumber(object, primary, out, error);
    }
    if (object.contains(QLatin1String(alias))) {
        return strictNumber(object, alias, out, error);
    }
    if (error) {
        *error = QStringLiteral("output is missing '%1'/'%2'")
                     .arg(QLatin1String(primary), QLatin1String(alias));
    }
    return false;
}

bool parseTopologyViewsStrict(const QVariantList &views, galactic::Topology *out, QString *error)
{
    if (views.isEmpty()) {
        if (error) {
            *error = QStringLiteral("topology contained no outputs");
        }
        return false;
    }
    std::vector<galactic::DisplayRect> displays;
    displays.reserve(static_cast<std::size_t>(views.size()));
    QSet<QString> ids;
    for (const QVariant &entry : views) {
        const QVariantMap object = decodeDict(entry);
        if (object.isEmpty()) {
            if (error) {
                *error = QStringLiteral("topology entry is not an output dict");
            }
            return false;
        }
        const QVariant idValue = object.value(QStringLiteral("id"));
        if (idValue.metaType().id() != QMetaType::QString) {
            if (error) {
                *error = QStringLiteral("output id is missing or not a string");
            }
            return false;
        }
        const QString id = idValue.toString();
        if (id.isEmpty()) {
            if (error) {
                *error = QStringLiteral("output id is empty");
            }
            return false;
        }
        if (ids.contains(id)) {
            if (error) {
                *error = QStringLiteral("duplicate output id '%1'").arg(id);
            }
            return false;
        }
        if (object.contains(QStringLiteral("enabled"))
            && !object.value(QStringLiteral("enabled")).toBool()) {
            if (error) {
                *error = QStringLiteral("output '%1' is disabled").arg(id);
            }
            return false;
        }
        double x = 0.0, y = 0.0, w = 0.0, h = 0.0, dpr = 0.0;
        if (!strictNumber(object, "x", &x, error) || !strictNumber(object, "y", &y, error)
            || !strictAliasNumber(object, "width", "w", &w, error)
            || !strictAliasNumber(object, "height", "h", &h, error)
            || !strictNumber(object, "dpr", &dpr, error)) {
            return false;
        }
        if (w <= 0.0 || h <= 0.0 || dpr <= 0.0) {
            if (error) {
                *error = QStringLiteral("output '%1' has non-positive size or dpr").arg(id);
            }
            return false;
        }
        ids.insert(id);
        displays.push_back(galactic::DisplayRect{id.toStdString(), x, y, w, h, dpr});
    }
    *out = galactic::Topology(std::move(displays));
    return true;
}

bool validSpeed(double speed)
{
    return std::isfinite(speed) && speed >= galactic::kMinSpeedMultiplier
        && speed <= galactic::kMaxSpeedMultiplier;
}

} // namespace

WorldService::WorldService(const galactic::Topology &topology, std::uint64_t seed,
                           double publishIntervalSeconds, std::size_t logLimit, double speed,
                           const WorldSettings &config, QObject *parent)
    : QObject(parent)
    , m_seed(seed)
    , m_publishInterval(publishIntervalSeconds)
    , m_logLimit(logLimit)
    , m_speed(speed)
    , m_config(config)
{
    init();
    generate(topology);
}

WorldService::WorldService(std::uint64_t seed, double publishIntervalSeconds, std::size_t logLimit,
                           double speed, const WorldSettings &config, QObject *parent)
    : QObject(parent)
    , m_seed(seed)
    , m_publishInterval(publishIntervalSeconds)
    , m_logLimit(logLimit)
    , m_speed(speed)
    , m_config(config)
{
    init();
}

WorldService::~WorldService() = default;

void WorldService::init()
{
    m_clock = std::make_unique<QElapsedTimer>();
    m_timer = std::make_unique<QTimer>();
    m_timer->setTimerType(Qt::PreciseTimer);
    m_timer->setInterval(4); // ~250 wakeups/s; stepping is time-based
    connect(m_timer.get(), &QTimer::timeout, this, &WorldService::onTick);
}

void WorldService::generate(const galactic::Topology &topology)
{
    m_topology = topology;
    m_views = topologyViewList(topology);
    if (const auto *visual = std::get_if<galactic::VisualSceneSettings>(&m_config)) {
        m_sim = std::make_unique<gc::SimulationHost>(
            galactic::makeVisualWorld(topology.worldGeometry(), m_seed, visual->density,
                                      visual->scene, visual->config));
        m_nativeStars = visual->density >= galactic::kNativeStarDensity;
    } else {
        m_sim = std::make_unique<gc::SimulationHost>(
            topology, m_seed, std::get<galactic::WorldConfig>(m_config));
    }
    m_sim->setSpeed(m_speed);
    // Publish the epoch-0 state immediately so an early Snapshot is never empty
    // and its tick lines up with the change log.
    const gc::PublishFrame frame = m_sim->publish(0.0);
    record(frame);
    if (m_nativeStars) {
        m_packedObjects = packObjects(frame.all);
        updateRenderFrame();
    }

    m_ready = true;
    m_clock->start();
    m_timer->start();
    Q_EMIT topologyConfiguredChanged(true);
}

qulonglong WorldService::tick() const
{
    return m_sim ? m_sim->publishedTick() : 0;
}

qulonglong WorldService::elapsedUsec() const
{
    return m_sim ? m_sim->publishedElapsedUsec() : 0;
}

qulonglong WorldService::worldTick() const
{
    return m_sim ? m_sim->world().tick() : 0;
}

qulonglong WorldService::worldElapsedUsec() const
{
    return m_sim
        ? static_cast<qulonglong>(m_sim->world().elapsedSeconds() * 1.0e6)
        : 0;
}

double WorldService::speed() const
{
    return m_sim ? m_sim->speed() : m_speed;
}

bool WorldService::SetTopology(QVariantList outputs)
{
    if (m_ready) {
        // First writer wins: a World is never regenerated under connected
        // clients by a late topology publish.
        std::fprintf(stderr, "worldservice: SetTopology ignored; topology already configured\n");
        return false;
    }
    galactic::Topology parsed;
    QString error;
    if (!parseTopologyViews(outputs, &parsed, &error)) {
        std::fprintf(stderr, "worldservice: SetTopology rejected: %s\n",
                     error.toLocal8Bit().constData());
        return false;
    }
    generate(parsed);
    if (calledFromDBus()) {
        const QString sender = message().service();
        if (sender.startsWith(QLatin1Char(':'))) {
            m_topologyWriter = sender;
        }
    }
    std::fprintf(stderr, "worldservice: topology configured by first client (%zu outputs)\n",
                 parsed.displayCount());
    return true;
}

bool WorldService::RefreshTopology(QVariantList outputs)
{
    if (!calledFromDBus()) {
        std::fprintf(stderr, "worldservice: RefreshTopology rejected; not called over D-Bus\n");
        return false;
    }
    if (!m_ready) {
        std::fprintf(stderr, "worldservice: RefreshTopology rejected; topology not configured\n");
        return false;
    }
    const QString sender = message().service();
    if (m_topologyWriter.isEmpty() || sender.isEmpty()
        || !sender.startsWith(QLatin1Char(':')) || sender != m_topologyWriter) {
        // Explicit-topology services have no writer at all. A different
        // connection (including the original client after it disconnected and
        // reconnected with a new unique name) is never authorized.
        std::fprintf(stderr,
                     "worldservice: RefreshTopology rejected; sender is not the first topology writer\n");
        return false;
    }
    galactic::Topology parsed;
    QString error;
    if (!parseTopologyViewsStrict(outputs, &parsed, &error)) {
        std::fprintf(stderr, "worldservice: RefreshTopology rejected: %s\n",
                     error.toLocal8Bit().constData());
        return false;
    }
    // Atomically replace the effective geometry/sizing, then the reported
    // topology/views. Never regenerate the World or touch the simulation, seed,
    // timer, clock, publication state or change log. The slot runs on the
    // service thread, serialized with stepping/capture; the encoder thread
    // works only on its captured input.
    const galactic::WorldGeometry geometry = parsed.worldGeometry();
    if (!m_sim || !m_sim->world().refreshGeometry(geometry)) {
        std::fprintf(stderr,
                     "worldservice: RefreshTopology rejected: invalid or overflowing world geometry\n");
        return false;
    }
    QVariantList views = topologyViewList(parsed);
    m_topology = std::move(parsed);
    m_views = std::move(views);
    std::fprintf(stderr, "worldservice: topology refreshed by first client (%zu outputs)\n",
                 m_topology.displayCount());
    return true;
}

bool WorldService::SetSpeed(double speed)
{
    if (!validSpeed(speed)) {
        return false;
    }
    if (!m_sim) {
        // Retained; applied when the World is generated from SetTopology.
        m_speed = speed;
        return true;
    }
    return m_sim->setSpeed(speed);
}

bool WorldService::SetCaptureTick(qulonglong tick)
{
    if (!m_captureEnabled || !m_sim || !m_nativeStars
        || (tick != 0 && tick <= m_sim->world().tick()))
        return false;
    m_captureTick = tick;
    return true;
}

QVariantMap WorldService::Snapshot()
{
    QVariantMap map;
    map.insert(QStringLiteral("tick"), tick());
    map.insert(QStringLiteral("elapsedUsec"), elapsedUsec());
    map.insert(QStringLiteral("revision"), m_sim ? uint(m_sim->revision()) : uint(0));
    const std::uint64_t currentSeed = m_sim ? m_sim->world().seed() : m_seed;
    map.insert(QStringLiteral("seed"), static_cast<qulonglong>(currentSeed));
    map.insert(QStringLiteral("seedText"), QString::number(static_cast<qulonglong>(currentSeed)));
    map.insert(QStringLiteral("objects"), m_sim ? m_sim->publishedObjects() : QVariantList{});
    // Configured topology, so a client can clip to the same view set the
    // simulation was sized from. Empty until a topology is configured.
    map.insert(QStringLiteral("views"), m_views);
    // Additive v1.1: a client can tell a deferred service from a sized one.
    map.insert(QStringLiteral("topologyConfigured"), m_ready);
    map.insert(QStringLiteral("nativeStars"), m_nativeStars);
    return map;
}

QVariantMap WorldService::SnapshotPacked()
{
    QVariantMap snapshot = Snapshot();
    if (m_nativeStars) {
        snapshot.remove(QStringLiteral("objects"));
        snapshot.insert(QStringLiteral("packedObjects"), m_packedObjects);
    }
    return snapshot;
}

QVariantMap WorldService::SnapshotRender()
{
    QVariantMap snapshot = Snapshot();
    if (m_nativeStars) {
        snapshot.insert(QStringLiteral("tick"), m_renderTick);
        snapshot.insert(QStringLiteral("elapsedUsec"), m_renderElapsedUsec);
        snapshot.insert(QStringLiteral("objects"), m_sceneObjects);
        snapshot.insert(QStringLiteral("starPoints"), m_starPoints);
    }
    return snapshot;
}

QVariantMap WorldService::QueryDelta(qulonglong since)
{
    QVariantMap map;
    if (m_log.empty()) {
        map.insert(QStringLiteral("fromTick"), tick());
        map.insert(QStringLiteral("toTick"), tick());
        map.insert(QStringLiteral("deltas"), QVariantList{});
        return map;
    }

    const qulonglong oldest = m_log.front().tick;
    const qulonglong latest = m_log.back().tick;

    if (since > latest) {
        map.insert(QStringLiteral("fromTick"), since);
        map.insert(QStringLiteral("toTick"), latest);
        map.insert(QStringLiteral("deltas"), QVariantList{});
        return map;
    }
    if (since < oldest) {
        map.insert(QStringLiteral("fromTick"), oldest);
        map.insert(QStringLiteral("toTick"), latest);
        map.insert(QStringLiteral("deltas"), QVariantList{});
        return map;
    }

    QVariantList deltas;
    for (const DeltaEntry &entry : m_log) {
        if (entry.tick > since) {
            deltas.append(deltaEntryMap(entry));
        }
    }
    map.insert(QStringLiteral("fromTick"), since);
    map.insert(QStringLiteral("toTick"), latest);
    map.insert(QStringLiteral("deltas"), deltas);
    return map;
}

void WorldService::onTick()
{
    if (!m_sim) {
        return;
    }
    const double now = double(m_clock->elapsed()) / 1000.0;
    if (m_captureTick != 0)
        m_sim->advanceTo(now, 0.25, m_captureTick);
    else
        m_sim->advanceTo(now);
    if (worldTrace().isDebugEnabled()) {
        const qint64 monoNs = monotonicNowNs();
        if (monoNs >= m_nextWorldLogNs) {
            m_nextWorldLogNs = monoNs + 100 * 1000 * 1000LL;
            qCDebug(worldTrace)
                << monoNs << m_sim->world().tick()
                << static_cast<qulonglong>(m_sim->world().elapsedSeconds() * 1.0e6)
                << m_sim->publishedTick() << m_sim->publishedElapsedUsec()
                << m_sim->speed();
        }
    }
    // Keep only one render publication in flight. After a stall, publish
    // the latest Frame, including a capture tick held by the simulation.
    if (m_nativeStars && now >= m_nextRender && m_sim->world().tick() > m_renderTick
        && (!m_pendingRenderDrain || m_pendingRenderDrain->isFinished())) {
        // Keep the nominal cadence through timer jitter, and skip missed
        // deadlines after a stall instead of sending a burst of old Frames.
        m_nextRender += m_renderInterval;
        if (now >= m_nextRender)
            m_nextRender = now + m_renderInterval;
        updateRenderFrame();
        const auto &galaxies = m_sim->world().galaxies();
        const bool overlap = galaxies.size() == 2
            && std::hypot(galaxies[0].center.x - galaxies[1].center.x,
                          galaxies[0].center.y - galaxies[1].center.y)
                < galaxies[0].radius + galaxies[1].radius;
        qCDebug(publishTrace) << QDateTime::currentMSecsSinceEpoch() << m_renderTick
                             << m_renderElapsedUsec << m_starPoints.size() / sizeof(gc::StarPoint)
                             << galaxies.size() << int(overlap);
        qCDebug(cycleTrace) << m_renderTick << m_sim->world().cycle().cycleIndex()
                            << m_sim->world().cycle().elapsedInCycle();
        sendRenderFrame(now);
    }
    if (m_pendingSignals.valid()
        && m_pendingSignals.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        m_pendingCompatibilityDrain = m_pendingSignals.get();
    // Keep a bounded ordered outbox. Committing a ready Frame doesn't wait
    // for a prior D-Bus send unless the sender has fallen two Frames behind.
    constexpr std::size_t compatibilityQueueLimit = 2;
    if (m_compatibilityOutbox.size() < compatibilityQueueLimit && m_pendingPublication.valid()
        && m_pendingPublication.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto publication = m_pendingPublication.get();
        const auto &frame = publication.frame;
        m_sim->commit(frame, publication.capturedAt);
        m_packedObjects = publication.objects;
        record(frame);
        m_compatibilityOutbox.push_back(std::move(publication));
    }
    if (!m_pendingSignals.valid() && !m_compatibilityOutbox.empty()
        && (!m_pendingCompatibilityDrain || m_pendingCompatibilityDrain->isFinished())) {
        auto publication = std::move(m_compatibilityOutbox.front());
        m_compatibilityOutbox.pop_front();
        const auto bus = QDBusConnection::sessionBus();
        if (auto *dispatcher = bus.interface()) {
            // Qt's bus interface lives on the D-Bus thread. Sending there
            // lets libdbus update the socket notifiers when its write buffer
            // fills. Keep only one pair queued there and retain the bounded
            // outbox so a slow dispatch thread cannot accumulate Frames.
            auto send = std::make_shared<std::packaged_task<QDBusPendingCall()>>(
                [bus, tick = publication.frame.tick, elapsed = publication.frame.elapsedUsec,
                 objects = std::move(publication.objects),
                 changes = std::move(publication.frame.changed)]() {
                    sendCompatibilitySignals(bus, tick, elapsed, objects, changes);
                    return waitForBusDrain(bus);
                });
            m_pendingSignals = send->get_future();
            if (!QMetaObject::invokeMethod(dispatcher, [send]() { (*send)(); }, Qt::QueuedConnection))
                m_pendingSignals = {};
        }
    }
    if (!m_pendingPublication.valid() && m_sim->publishDue(now, m_publishInterval)) {
        if (m_nativeStars) {
            // Only one encoder may update the delta baseline at a time.
            m_pendingPublication = std::async(std::launch::async,
                [sim = m_sim.get(), input = m_sim->capture(), now]() mutable {
                    auto frame = sim->encode(std::move(input));
                    auto objects = packObjects(frame.all);
                    return PackedPublication{std::move(frame), std::move(objects), now};
                });
        } else {
            const auto frame = m_sim->publish(now);
            record(frame);
            Q_EMIT Delta(frame.tick, frame.elapsedUsec, frame.changed);
        }
    }
}

void WorldService::sendRenderFrame(double now)
{
    const auto bus = QDBusConnection::sessionBus();
    const auto points = shareStarPoints(m_starPoints);
    bool sentFd = false;
    if (points.isValid()) {
        // The Qt 6.4 exported-signal relay copies the marshalled descriptor
        // message and aborts if the copy fails. Send with the final path.
        auto message = QDBusMessage::createSignal(
            QString::fromLatin1(kObjectPath), QStringLiteral("org.nachotek.GalacticChaos.World1"),
            QStringLiteral("RenderFrameFd"));
        message << m_renderTick << m_renderElapsedUsec << QVariant::fromValue(points)
                << QJsonDocument::fromVariant(m_sceneObjects).toJson(QJsonDocument::Compact);
        sentFd = bus.send(message);
    }

    // Retain the inline signal for older bridges and transports without
    // descriptor support. A newer client drops the duplicate tick.
    const bool inlineDue = now >= m_nextInlineRender;
    if (inlineDue) {
        m_nextInlineRender += m_publishInterval;
        if (now >= m_nextInlineRender)
            m_nextInlineRender = now + m_publishInterval;
    }
    if (!sentFd || inlineDue)
        Q_EMIT RenderFrame(m_renderTick, m_renderElapsedUsec, m_starPoints, m_sceneObjects);
    m_pendingRenderDrain = waitForBusDrain(bus);
}

void WorldService::updateRenderFrame()
{
    // Prepare native points directly from the same projection as the Viewer
    // through the shared dense Frame module.
    const auto frame = galactic::buildViewModel(m_sim->world());
    m_renderTick = frame.tick;
    m_renderElapsedUsec = static_cast<qulonglong>(frame.elapsedSeconds * 1.0e6);
    gc::DenseFrame prepared = gc::prepareDenseFrame(frame);
    m_starPoints = std::move(prepared.starPoints);
    m_sceneObjects = std::move(prepared.canvasObjects);
}

void WorldService::record(const gc::PublishFrame &frame)
{
    qCDebug(publicationTrace)
        << monotonicNowNs() << frame.tick << frame.elapsedUsec
        << worldTick() << worldElapsedUsec() << speed();
    DeltaEntry entry;
    entry.tick = frame.tick;
    entry.elapsedUsec = frame.elapsedUsec;
    entry.changes = frame.changed;
    m_log.push_back(std::move(entry));
    while (m_log.size() > m_logLimit) {
        m_log.pop_front();
    }
}
