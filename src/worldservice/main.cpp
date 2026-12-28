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
//
// Topology (v1.1, additive): the World is sized from the union of the output
// rectangles. A service started with an explicit topology (--topology,
// --topology-json, GALACTIC_CHAOS_TOPOLOGY[_JSON], or the explicit test-only
// --default-topology) generates immediately. A normally activated service
// (`Exec=` with no arguments) has NO topology and therefore NO World: it defers
// generation until the first client calls SetTopology(), and exits with a
// logged failure if none arrives within kTopologyWaitSeconds. There is no
// hardcoded default in that path.
#include "worldservice/service.h"
#include "worldservice/simhost.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QObject>
#include <QRandomGenerator>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr auto kServiceName = "org.nachotek.GalacticChaos.WorldService";

// How long a bus-activated service waits for a client to supply topology
// before giving up loudly (no World is ever guessed).
constexpr int kTopologyWaitSeconds = 10;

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
// Explicitly opt-in only (--default-topology): never used by the activated path.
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
        } else if (key == QLatin1String("black-hole-horizon-scale") && value >= 0.0) {
            config->blackHoleHorizonScale = value;
        } else if (key == QLatin1String("dust-per-pixel") && value >= 0.0) {
            config->dust.dustPerLogicalPixelSquared = value;
        } else if (key == QLatin1String("star-formation-interval") && value >= 0.0) {
            config->dust.starFormationMeanIntervalSeconds = value;
        } else if (key == QLatin1String("star-formation-cost") && value > 0.0) {
            config->dust.starFormationDustCost = value;
        } else if (key == QLatin1String("galaxy-formation-min-initial") && value >= 0.0) {
            config->dust.galaxyFormationMinInitialDust = value;
        } else if (key == QLatin1String("endgame-dust-fraction") && value >= 0.0) {
            config->cycle.endgameDustFraction = value;
        } else if (key == QLatin1String("endgame-safety-horizon") && value >= 0.0) {
            config->cycle.endgameSafetyHorizonSeconds = value;
        } else {
            if (error) {
                *error = QStringLiteral("unknown world-config key: %1").arg(key);
            }
            return false;
        }
    }
    return true;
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
    bool topologyConfigured = false;
    QString topologySource = QStringLiteral("deferred to first client (SetTopology)");
    QString error;
    std::uint64_t seed = 0x5EEDULL;
    bool explicitSeed = false;
    double publishInterval = 0.0;
    std::size_t logLimit = 0;
    double speed = 1.0;
    galactic::WorldConfig worldConfig;
    bool customWorldConfig = false;
    bool explicitDensity = false;
    galactic::VisualSceneSettings visual;
    QString sceneName = QStringLiteral("survey");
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
            topologyConfigured = true;
            topologySource = value;
        } else if (arg == QLatin1String("--topology-json") && next(&value)) {
            galactic::Topology parsed;
            if (!loadTopologyJson(value.toUtf8(), &parsed, &error)) {
                std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
                return 6;
            }
            topology = parsed;
            topologyConfigured = true;
            topologySource = QStringLiteral("--topology-json");
        } else if (arg == QLatin1String("--default-topology")) {
            // Explicit opt-in to the built-in 2x1920x1080 fixture. Tests and
            // the benchmark use this; the activated path never does.
            topology = defaultTopology();
            topologyConfigured = true;
            topologySource = QStringLiteral("built-in default (--default-topology)");
        } else if (arg == QLatin1String("--seed") && next(&value)) {
            seed = value.toULongLong();
            explicitSeed = true;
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
        } else if (arg == QLatin1String("--scene") && next(&value)) {
            sceneName = value;
        } else if (arg == QLatin1String("--density") && next(&value)) {
            explicitDensity = true;
            bool valid = false;
            visual.density = value.toInt(&valid);
            if (!valid)
                visual.density = -1;
        } else if (arg == QLatin1String("--world-config") && next(&value)) {
            customWorldConfig = true;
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
        topologyConfigured = true;
        topologySource = path;
    } else if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_TOPOLOGY_JSON")) {
        galactic::Topology parsed;
        if (!loadTopologyJson(qEnvironmentVariable("GALACTIC_CHAOS_TOPOLOGY_JSON").toUtf8(),
                              &parsed, &error)) {
            std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
            return 6;
        }
        topology = parsed;
        topologyConfigured = true;
        topologySource = QStringLiteral("GALACTIC_CHAOS_TOPOLOGY_JSON");
    }
    if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_SEED")) {
        seed = qEnvironmentVariable("GALACTIC_CHAOS_SEED").toULongLong();
        explicitSeed = true;
    }
    if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_SPEED")) {
        const double parsed = qEnvironmentVariable("GALACTIC_CHAOS_SPEED").toDouble();
        if (parsed > 0.0) {
            speed = parsed;
        }
    }
    if (qEnvironmentVariableIsSet("GALACTIC_CHAOS_WORLD_CONFIG")) {
        customWorldConfig = true;
        if (!applyWorldConfig(qEnvironmentVariable("GALACTIC_CHAOS_WORLD_CONFIG"), &worldConfig,
                              &error)) {
            std::fprintf(stderr, "worldservice: %s\n", error.toLocal8Bit().constData());
            return 6;
        }
    }

    // A normally launched WorldService without an explicit seed selects a
    // fresh OS-random seed for this lifetime and logs it. Explicit --seed and
    // GALACTIC_CHAOS_SEED values are preserved exactly (including the Viewer's
    // fixed default when supplied). Benchmarks keep the historical deterministic
    // default because they are a test harness, not a wallpaper Run.
    if (!explicitSeed && benchmarkSteps == 0) {
        seed = QRandomGenerator::system()->generate64();
        std::fprintf(stderr,
                     "worldservice: selected fresh seed=%llu (no explicit seed supplied)\n",
                     static_cast<unsigned long long>(seed));
    }

    if (!galactic::parseVisualScene(sceneName.toStdString(), visual.scene)
        || visual.density < 0 || visual.density > galactic::kMaxVisualDensity
        || ((visual.density == 0 || customWorldConfig) && visual.scene != galactic::VisualScene::Survey)) {
        std::fprintf(stderr, "worldservice: choose a valid visual scene and density\n");
        return 6;
    }
    // An explicit survey density opts into the visual path with lifecycle tuning.
    const bool useVisual = visual.density > 0 && (!customWorldConfig || explicitDensity);
    visual.config = worldConfig;
    const WorldService::WorldSettings settings = useVisual
        ? WorldService::WorldSettings(visual) : WorldService::WorldSettings(worldConfig);

    if (benchmarkSteps > 0 && !topologyConfigured) {
        std::fprintf(stderr,
                     "worldservice: --benchmark needs an explicit topology "
                     "(--topology/--topology-json/--default-topology)\n");
        return 6;
    }

    const bool dense = useVisual && visual.density >= galactic::kNativeStarDensity;
    const bool defaultCadence = publishInterval <= 0.0;
    if (defaultCadence)
        publishInterval = dense && benchmarkSteps == 0 ? 1.0 / 5.0 : 1.0 / 30.0;
    // A little publication headroom lets the View coalesce arrivals that miss
    // a compositor cycle while still painting about 30 distinct updates.
    const double renderInterval = dense && defaultCadence ? 1.0 / 36.0 : publishInterval;

    // Dense deltas carry tens of thousands of dictionaries. Keep the default
    // replay window short and let older cursors recover via Snapshot.
    if (logLimit == 0)
        logLimit = dense && benchmarkSteps == 0 ? 4 : 600;

    std::fprintf(stderr,
                 "worldservice: topology=%s outputs=[%s] seed=%llu publish_hz=%.2f render_hz=%.2f log_ticks=%zu "
                 "speed=%.2fx scene=%s density=%d\n",
                 topologySource.toLocal8Bit().constData(),
                 topologyConfigured
                     ? topologyStrings(topology).join(QLatin1String(",")).toLocal8Bit().constData()
                     : "",
                 static_cast<unsigned long long>(seed), 1.0 / publishInterval, 1.0 / renderInterval,
                 logLimit, speed, qPrintable(sceneName),
                 useVisual && benchmarkSteps == 0 ? visual.density : 0);

    if (benchmarkSteps > 0) {
        return runBenchmark(topology, seed, benchmarkSteps, publishInterval, logLimit);
    }

    qDBusRegisterMetaType<QDBusUnixFileDescriptor>();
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

    WorldService *service = nullptr;
    if (topologyConfigured) {
        service = new WorldService(topology, seed, publishInterval, logLimit, speed, settings,
                                   &app);
    } else {
        // Activated path: no World until a client supplies the real topology.
        service = new WorldService(seed, publishInterval, logLimit, speed, settings, &app);
        std::fprintf(stderr,
                     "worldservice: topology deferred; waiting up to %ds for the first client "
                     "SetTopology()\n",
                     kTopologyWaitSeconds);
        QTimer::singleShot(kTopologyWaitSeconds * 1000, &app, [&app, service]() {
            if (!service->topologyConfigured()) {
                std::fprintf(stderr,
                             "worldservice: FAILED - no client supplied a topology within %ds; "
                             "exiting without a World (the activated service will not guess)\n",
                             kTopologyWaitSeconds);
                QCoreApplication::exit(7);
            }
        });
    }
    service->setRenderInterval(renderInterval);
    if (!bus.registerObject(QString::fromLatin1(WorldService::kObjectPath), service,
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
