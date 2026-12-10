#include "worldservice/service.h"
#include "worldservice/simhost.h"

#include <QDBusArgument>
#include <QDBusVariant>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariant>

#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

namespace {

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

bool validSpeed(double speed)
{
    return std::isfinite(speed) && speed >= galactic::kMinSpeedMultiplier
        && speed <= galactic::kMaxSpeedMultiplier;
}

} // namespace

WorldService::WorldService(const galactic::Topology &topology, std::uint64_t seed,
                           double publishIntervalSeconds, std::size_t logLimit, double speed,
                           const galactic::WorldConfig &config, QObject *parent)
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
                           double speed, const galactic::WorldConfig &config, QObject *parent)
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
    m_sim = std::make_unique<gc::SimulationHost>(topology, m_seed, m_config);
    m_sim->setSpeed(m_speed);
    // Publish the epoch-0 state immediately so an early Snapshot is never empty
    // and its tick lines up with the change log.
    const gc::PublishFrame frame = m_sim->publish(0.0);
    record(frame);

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
    std::fprintf(stderr, "worldservice: topology configured by first client (%zu outputs)\n",
                 parsed.displayCount());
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

QVariantMap WorldService::Snapshot()
{
    QVariantMap map;
    map.insert(QStringLiteral("tick"), tick());
    map.insert(QStringLiteral("elapsedUsec"), elapsedUsec());
    map.insert(QStringLiteral("revision"), m_sim ? uint(m_sim->revision()) : uint(0));
    map.insert(QStringLiteral("objects"), m_sim ? m_sim->publishedObjects() : QVariantList{});
    // Configured topology, so a client can clip to the same view set the
    // simulation was sized from. Empty until a topology is configured.
    map.insert(QStringLiteral("views"), m_views);
    // Additive v1.1: a client can tell a deferred service from a sized one.
    map.insert(QStringLiteral("topologyConfigured"), m_ready);
    return map;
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
    m_sim->advanceTo(now);
    if (m_sim->publishDue(now, m_publishInterval)) {
        const gc::PublishFrame frame = m_sim->publish(now);
        record(frame);
        Q_EMIT Delta(frame.tick, frame.elapsedUsec, frame.changed);
    }
}

void WorldService::record(const gc::PublishFrame &frame)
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
