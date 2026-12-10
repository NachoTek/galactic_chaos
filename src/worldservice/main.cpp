// Galactic Chaos session-bus WorldService.
//
// Hosts the real headless simulation from src/core (consumed as-is) and
// publishes it through the FROZEN v1 protocol:
//   bus   org.nachotek.GalacticChaos.WorldService
//   path  /org/nachotek/GalacticChaos/World
//   iface org.nachotek.GalacticChaos.World1
//   Snapshot() -> a{sv}; QueryDelta(t) -> a{sv}; signal Delta(t, t, aa{sv})
//
// The core steps at a fixed 1/120 s. D-Bus publication is decimated (~30 Hz by
// default) and coalesced: each published Delta carries only objects whose
// rendered state changed since the previous publish. A bounded change log
// (default 600 published ticks) lets QueryDelta catch clients up; a cursor
// older than the log forces the client to fall back to a full Snapshot.
#include "worldservice/simhost.h"

#include <QCoreApplication>
#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>

namespace {

constexpr auto kServiceName = "org.nachotek.GalacticChaos.WorldService";
constexpr auto kObjectPath = "/org/nachotek/GalacticChaos/World";
constexpr auto kInterface = "org.nachotek.GalacticChaos.World1";

// Practical topology input: the JSON array schema shared with the QML
// JsonTopologySource. This is a configured/provisional topology, not a live
// compositor discovery (real KWin::Output delivery remains out of scope).
bool parseTopologyArray(const QJsonArray &array, galactic::Topology *out,
                        QString *error)
{
    std::vector<galactic::DisplayRect> displays;
    for (const QJsonValue &value : array) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject object = value.toObject();
        const QString id = object.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            continue;
        }
        auto number = [&object](const char *key, bool *ok) -> double {
            const QJsonValue v = object.value(QLatin1String(key));
            if (!v.isDouble()) {
                *ok = false;
                return 0.0;
            }
            *ok = true;
            return v.toDouble();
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

bool loadTopologyFile(const QString &path, galactic::Topology *out, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("cannot open topology file: %1").arg(path);
        }
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
        if (error) {
            *error = QStringLiteral("invalid topology JSON: %1").arg(parseError.errorString());
        }
        return false;
    }
    return parseTopologyArray(document.array(), out, error);
}

bool loadTopologyJson(const QByteArray &json, galactic::Topology *out, QString *error)
{
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
        if (error) {
            *error = QStringLiteral("invalid topology JSON: %1").arg(parseError.errorString());
        }
        return false;
    }
    return parseTopologyArray(document.array(), out, error);
}

// Two adjacent 1920x1080 logical outputs with a shared seam at x = 1920.
galactic::Topology defaultTopology()
{
    return galactic::Topology({
        galactic::DisplayRect{"DP-1", 0.0, 0.0, 1920.0, 1080.0, 1.0},
        galactic::DisplayRect{"DP-2", 1920.0, 0.0, 1920.0, 1080.0, 1.0},
    });
}

QStringList topologyStrings(const galactic::Topology &topology)
{
    QStringList ids;
    for (const galactic::DisplayRect &d : topology.displays()) {
        ids << QString::fromStdString(d.id);
    }
    return ids;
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

struct DeltaEntry {
    qulonglong tick = 0;
    qulonglong elapsedUsec = 0;
    QVariantList changes;
};

// Deterministic test knobs for World generation (#24). Only the fields the
// lifecycle tests need are exposed; everything else keeps WorldConfig defaults.
// Format: comma-separated key=value pairs.
bool applyWorldConfig(const QString &spec, galactic::WorldConfig *config, QString *error)
{
    for (const QString &pair : spec.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const int eq = pair.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            if (error) {
                *error = QStringLiteral("invalid world-config entry: %1").arg(pair);
            }
            return false;
        }
        const QString key = pair.left(eq).trimmed();
        bool ok = false;
        const double value = pair.mid(eq + 1).trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(value)) {
            if (error) {
                *error = QStringLiteral("invalid world-config value: %1").arg(pair);
            }
            return false;
        }
        if (key == QLatin1String("cycle-seconds") && value > 0.0) {
            config->cycle.cycleDurationSeconds = value;
        } else if (key == QLatin1String("collapse-seconds") && value > 0.0) {
            config->cycle.collapseDurationSeconds = value;
        } else if (key == QLatin1String("star-lifespan") && value > 0.0) {
            config->massiveStarLifespan = value;
        } else if (key == QLatin1String("max-star-mass") && value > 0.0) {
            config->maxStarMass = value;
        } else if (key == QLatin1String("blackhole-star-mass") && value > 0.0) {
            config->blackHoleStarMassThreshold = value;
        } else {
            if (error) {
                *error = QStringLiteral("unknown world-config key: %1").arg(key);
            }
            return false;
        }
    }
    return true;
}

QVariantMap deltaEntryMap(const DeltaEntry &entry)
{
    QVariantMap map;
    map.insert(QStringLiteral("tick"), entry.tick);
    map.insert(QStringLiteral("elapsedUsec"), entry.elapsedUsec);
    map.insert(QStringLiteral("objects"), entry.changes);
    return map;
}

// Approximate marshalled size of one object dict, for the payload sanity check.
std::uint64_t approxObjectBytes(const QVariantMap &object)
{
    std::uint64_t bytes = 24; // dict overhead + keys + variant wrappers (approx)
    bytes += std::uint64_t(object.value(QStringLiteral("id")).toString().size());
    bytes += 5 * 8; // four doubles/reals and one int-ish kind, padded
    return bytes;
}

} // namespace

class WorldService final : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.nachotek.GalacticChaos.World1")
    Q_PROPERTY(qulonglong tick READ tick)
    Q_PROPERTY(qulonglong elapsedUsec READ elapsedUsec)
    Q_PROPERTY(double speed READ speed)

public:
    WorldService(const galactic::Topology &topology, std::uint64_t seed,
                 double publishIntervalSeconds, std::size_t logLimit,
                 double speed = 1.0, const galactic::WorldConfig &config = {},
                 QObject *parent = nullptr)
        : QObject(parent)
        , m_sim(topology, seed, config)
        , m_topology(topology)
        , m_views(topologyViewList(topology))
        , m_publishInterval(publishIntervalSeconds)
        , m_logLimit(logLimit)
    {
        m_sim.setSpeed(speed);
        // Publish the epoch-0 state immediately so an early Snapshot is never
        // empty and its tick lines up with the change log.
        const gc::PublishFrame frame = m_sim.publish(0.0);
        record(frame);

        m_clock.start();
        m_timer.setTimerType(Qt::PreciseTimer);
        m_timer.setInterval(4); // ~250 wakeups/s; stepping is time-based
        connect(&m_timer, &QTimer::timeout, this, &WorldService::onTick);
        m_timer.start();
    }

    qulonglong tick() const { return m_sim.publishedTick(); }
    qulonglong elapsedUsec() const { return m_sim.publishedElapsedUsec(); }
    double speed() const { return m_sim.speed(); }

public Q_SLOTS:
    // Runtime debug speed (#11). Additive method on the frozen v1 interface:
    // clients that never call it are unaffected and run at 1x.
    bool SetSpeed(double speed) { return m_sim.setSpeed(speed); }

    QVariantMap Snapshot()
    {
        QVariantMap map;
        map.insert(QStringLiteral("tick"), qulonglong(m_sim.publishedTick()));
        map.insert(QStringLiteral("elapsedUsec"), m_sim.publishedElapsedUsec());
        map.insert(QStringLiteral("revision"), uint(m_sim.revision()));
        map.insert(QStringLiteral("objects"), m_sim.publishedObjects());
        // Configured topology, so a client can clip to the same view set the
        // simulation was sized from. Extra field; the frozen decoder ignores it.
        map.insert(QStringLiteral("views"), m_views);
        return map;
    }

    QVariantMap QueryDelta(qulonglong since)
    {
        QVariantMap map;
        if (m_log.empty()) {
            map.insert(QStringLiteral("fromTick"), qulonglong(m_sim.publishedTick()));
            map.insert(QStringLiteral("toTick"), qulonglong(m_sim.publishedTick()));
            map.insert(QStringLiteral("deltas"), QVariantList{});
            return map;
        }

        const qulonglong oldest = m_log.front().tick;
        const qulonglong latest = m_log.back().tick;

        if (since > latest) {
            // A cursor ahead of the authority is an epoch mismatch; report a
            // toTick behind it so a conforming client re-fetches a Snapshot.
            map.insert(QStringLiteral("fromTick"), since);
            map.insert(QStringLiteral("toTick"), latest);
            map.insert(QStringLiteral("deltas"), QVariantList{});
            return map;
        }
        if (since < oldest) {
            // The cursor predates retained history: the entries needed to reach
            // it are gone. Signal a gap via fromTick > since so the client
            // falls back to a full Snapshot.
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

Q_SIGNALS:
    void Delta(qulonglong tick, qulonglong elapsedUsec, QVariantList changes);

private Q_SLOTS:
    void onTick()
    {
        const double now = double(m_clock.elapsed()) / 1000.0;
        m_sim.advanceTo(now);
        if (m_sim.publishDue(now, m_publishInterval)) {
            const gc::PublishFrame frame = m_sim.publish(now);
            record(frame);
            Q_EMIT Delta(frame.tick, frame.elapsedUsec, frame.changed);
        }
    }

private:
    void record(const gc::PublishFrame &frame)
    {
        DeltaEntry entry;
        entry.tick = frame.tick;
        entry.elapsedUsec = frame.elapsedUsec;
        entry.changes = frame.changed;
        m_log.push_back(std::move(entry));
        while (m_log.size() > m_logLimit) {
            m_log.pop_front();
        }
    }

    gc::SimulationHost m_sim;
    galactic::Topology m_topology;
    QVariantList m_views;
    QElapsedTimer m_clock;
    QTimer m_timer;
    double m_publishInterval;
    std::size_t m_logLimit;
    std::deque<DeltaEntry> m_log;
};

namespace {

// Runs the simulation without D-Bus and prints measured step/publish cost plus
// a payload estimate. Used by CTest as the performance/payload sanity check.
int runBenchmark(const galactic::Topology &topology, std::uint64_t seed,
                 int steps, double publishInterval, std::size_t logLimit)
{
    Q_UNUSED(logLimit)
    gc::SimulationHost sim(topology, seed);

    const double stepSeconds = 1.0 / 120.0;
    const auto cpuNow = []() { return double(std::clock()) / double(CLOCKS_PER_SEC); };

    std::uint64_t published = 0;
    std::uint64_t changedObjects = 0;
    std::uint64_t payloadBytes = 0;
    double lastPublish = -1.0e9;
    double nextPublishAt = 0.0;

    const double cpuStart = cpuNow();
    for (int i = 0; i < steps; ++i) {
        sim.stepOnce();
        const double t = double(i + 1) * stepSeconds;
        if (t >= nextPublishAt) {
            const gc::PublishFrame frame = sim.publish(t);
            ++published;
            changedObjects += std::uint64_t(frame.changed.size());
            for (const QVariant &entry : frame.changed) {
                payloadBytes += approxObjectBytes(entry.toMap());
            }
            lastPublish = t;
            nextPublishAt = lastPublish + publishInterval;
        }
    }
    const double cpuEnd = cpuNow();

    const double wall = double(steps) * stepSeconds;
    const double cpuSeconds = cpuEnd - cpuStart;
    const std::uint64_t objects = sim.publishedObjects().size();
    const double objectsPerDelta = published ? double(changedObjects) / double(published) : 0.0;
    const double deltasPerSecond = wall > 0.0 ? double(published) / wall : 0.0;
    const double bytesPerSecond = wall > 0.0 ? double(payloadBytes) / wall : 0.0;

    std::printf("benchmark: objects=%llu steps=%d sim_seconds=%.3f\n",
                static_cast<unsigned long long>(objects), steps, wall);
    std::printf("benchmark: published_ticks=%llu deltas_per_second=%.2f objects_per_delta=%.2f\n",
                static_cast<unsigned long long>(published), deltasPerSecond, objectsPerDelta);
    std::printf("benchmark: cpu_seconds=%.6f cpu_us_per_step=%.3f cpu_us_per_publish=%.3f\n",
                cpuSeconds, steps ? (cpuSeconds * 1.0e6 / double(steps)) : 0.0,
                published ? (cpuSeconds * 1.0e6 / double(published)) : 0.0);
    std::printf("benchmark: approx_payload_bytes_per_second=%.0f (objects_per_delta=%.2f)\n",
                bytesPerSecond, objectsPerDelta);
    return objects > 0 && published > 0 ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    galactic::Topology topology = defaultTopology();
    QString topologySource = QStringLiteral("built-in default");
    QString error;
    std::uint64_t seed = 0x5EEDULL;
    double publishInterval = 1.0 / 30.0;
    std::size_t logLimit = 600;
    double speed = 1.0;
    galactic::WorldConfig worldConfig;
    int benchmarkSteps = 0;

    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        const auto next = [&](QString *value) -> bool {
            if (i + 1 >= argc) {
                return false;
            }
            *value = QString::fromLocal8Bit(argv[++i]);
            return true;
        };
        QString value;
        if (arg == QLatin1String("--topology") && next(&value)) {
            galactic::Topology parsed;
            if (!loadTopologyFile(value, &parsed, &error)) {
                std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
                return 6;
            }
            topology = parsed;
            topologySource = value;
        } else if (arg == QLatin1String("--topology-json") && next(&value)) {
            galactic::Topology parsed;
            if (!loadTopologyJson(value.toUtf8(), &parsed, &error)) {
                std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
                return 6;
            }
            topology = parsed;
            topologySource = QStringLiteral("--topology-json");
        } else if (arg == QLatin1String("--seed") && next(&value)) {
            seed = value.toULongLong();
        } else if (arg == QLatin1String("--publish-hz") && next(&value)) {
            const double hz = value.toDouble();
            if (hz > 0.0) {
                publishInterval = 1.0 / hz;
            }
        } else if (arg == QLatin1String("--log-ticks") && next(&value)) {
            const uint n = value.toUInt();
            if (n > 0) {
                logLimit = n;
            }
        } else if (arg == QLatin1String("--speed") && next(&value)) {
            const double parsed = value.toDouble();
            if (parsed > 0.0) {
                speed = parsed;
            }
        } else if (arg == QLatin1String("--benchmark") && next(&value)) {
            benchmarkSteps = value.toInt();
        } else if (arg == QLatin1String("--world-config") && next(&value)) {
            if (!applyWorldConfig(value, &worldConfig, &error)) {
                std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
                return 6;
            }
        }
    }

    // Environment fallbacks (useful for tests and packaging without argv).
    if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_TOPOLOGY")) {
        galactic::Topology parsed;
        const QString path = qEnvironmentVariable("GALACTIC_CHAOS_TOPOLOGY");
        if (!loadTopologyFile(path, &parsed, &error)) {
            std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
            return 6;
        }
        topology = parsed;
        topologySource = path;
    } else if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_TOPOLOGY_JSON")) {
        galactic::Topology parsed;
        if (!loadTopologyJson(qEnvironmentVariable("GALACTIC_CHAOS_TOPOLOGY_JSON").toUtf8(),
                              &parsed, &error)) {
            std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
            return 6;
        }
        topology = parsed;
        topologySource = QStringLiteral("GALACTIC_CHAOS_TOPOLOGY_JSON");
    }
    if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_SEED")) {
        seed = qEnvironmentVariable("GALACTIC_CHAOS_SEED").toULongLong();
    }
    if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_SPEED")) {
        const double parsed = qEnvironmentVariable("GALACTIC_CHAOS_SPEED").toDouble();
        if (parsed > 0.0) {
            speed = parsed;
        }
    }
    if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_WORLD_CONFIG")) {
        if (!applyWorldConfig(qEnvironmentVariable("GALACTIC_CHAOS_WORLD_CONFIG"), &worldConfig,
                              &error)) {
            std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
            return 6;
        }
    }

    std::fprintf(stderr,
                 "worldservice: topology=%s outputs=[%s] seed=%llu publish_hz=%.2f log_ticks=%zu speed=%.2fx\n",
                 topologySource.toLocal8Bit().constData(),
                 topologyStrings(topology).join(QLatin1String(",")).toLocal8Bit().constData(),
                 static_cast<unsigned long long>(seed), 1.0 / publishInterval, logLimit, speed);

    if (benchmarkSteps > 0) {
        return runBenchmark(topology, seed, benchmarkSteps, publishInterval, logLimit);
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        std::fprintf(stderr, "worldservice: no session bus connection\n");
        return 2;
    }
    const QString name = QString::fromLatin1(kServiceName);
    if (bus.interface() && bus.interface()->isServiceRegistered(name).value()) {
        std::fprintf(stderr, "worldservice: %s already owned; exiting (single-owner)\n",
                     kServiceName);
        return 3;
    }

    auto *service = new WorldService(topology, seed, publishInterval, logLimit, speed, worldConfig,
                                     &app);
    if (!bus.registerObject(QString::fromLatin1(kObjectPath), service,
                            QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals
                                | QDBusConnection::ExportAllProperties)) {
        std::fprintf(stderr, "worldservice: failed to register object\n");
        return 4;
    }
    if (!bus.registerService(name)) {
        std::fprintf(stderr, "worldservice: failed to register bus name\n");
        return 5;
    }
    return app.exec();
}

#include "main.moc"
