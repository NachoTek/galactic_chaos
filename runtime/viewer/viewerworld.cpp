// runtime/viewer/viewerworld.cpp — ViewerWorld implementation.
//
// The in-process engine: virtual Arrangement -> galactic::Topology ->
// World::generate (fresh-session sizing included) -> 30 Hz publishes of the
// core view model. The publish/step machinery mirrors the --animate mode of
// runtime/frameprobe.cpp, including the object-dictionary shape, so the
// composition receives exactly what the wallpaper client receives from the
// service.
//
// The Qt-free core headers come FIRST: Qt's `emit` keyword macro would
// otherwise rewrite Cycle::emit() and break the parse.
#include "core/topology.h"
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "render/starpoints.h"

#include "worldservice/simhost.h"

#include "viewerworld.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>

namespace {

constexpr int kMaxOutputs = 6;
constexpr double kMinSize = 200.0;
constexpr double kMaxSize = 7680.0;
constexpr double kSnapDistance = 16.0;    // logical px; KScreen-like flush snapping
constexpr double kPublishHz = 30.0;       // the shipped publish cadence
constexpr double kMinSpeed = 0.25;        // mirrors package/contents/config/main.xml
constexpr double kMaxSpeed = 60.0;
constexpr int kRegenDebounceMs = 250;     // settle time after the last edit



// Fixed 1/120 s steps only (the core's own timestep invariant); the epsilon
// absorbs floating-point representation, never a whole step.
void advanceTo(galactic::World &world, double targetSeconds, quint64 stopTick)
{
    while (world.tick() < stopTick && world.elapsedSeconds() + 1.0e-9 < targetSeconds)
        world.step();
}

double clampSize(double size)
{
    return std::min(kMaxSize, std::max(kMinSize, size));
}

QString sanitizeLayoutName(const QString &name)
{
    QString safe;
    safe.reserve(name.size());
    for (const QChar &ch : name) {
        if (ch.isLetterOrNumber() || ch == '-' || ch == '_' || ch == '.')
            safe.push_back(ch);
    }
    // No path tricks via dots: strip leading dots entirely.
    while (safe.startsWith(QLatin1Char('.')))
        safe.remove(0, 1);
    return safe;
}

} // namespace

ViewerWorld::ViewerWorld(QObject *parent)
    : QObject(parent)
{
    // QStandardPaths::AppStateLocation exists only from Qt 6.6; derive the
    // XDG state dir by hand so the viewer builds on any Qt 6.
    const QString stateHome = qEnvironmentVariable("XDG_STATE_HOME");
    const QString base = !stateHome.isEmpty()
        ? stateHome
        : QDir::homePath() + QStringLiteral("/.local/state");
    layoutDir_ = base + QStringLiteral("/galactic-chaos-viewer/layouts");
    QDir().mkpath(layoutDir_);
    refreshLayouts();

    publishTimer_.setTimerType(Qt::PreciseTimer);
    publishTimer_.setInterval(int(std::round(1000.0 / kPublishHz)));
    connect(&publishTimer_, &QTimer::timeout, this, &ViewerWorld::publish);
    publishTimer_.start();

    regenTimer_.setSingleShot(true);
    regenTimer_.setInterval(kRegenDebounceMs);
    connect(&regenTimer_, &QTimer::timeout, this, &ViewerWorld::regenerate);

    // Default Arrangement: one full-HD Virtual output at the origin — a plain
    // desktop. Generate immediately so the first frames show the World, not
    // the placeholder.
    outputs_.push_back(VirtualOutputData{QStringLiteral("V1"), 0.0, 0.0, 1920.0, 1080.0, 1.0});
    regenerate();
}

ViewerWorld::~ViewerWorld() = default;

void ViewerWorld::setVisualScene(galactic::VisualScene scene, int density)
{
    visualScene_ = scene;
    densityMultiplier_ = density;
    regenTimer_.stop();
    regenerate();
}

QVariantList ViewerWorld::outputs() const
{
    QVariantList list;
    list.reserve(outputs_.size());
    for (const VirtualOutputData &o : outputs_)
        list.push_back(o.toMap());
    return list;
}

bool ViewerWorld::nativeStars() const { return densityMultiplier_ >= galactic::kNativeStarDensity; }

QVariantList ViewerWorld::objects() const { return objects_; }

bool ViewerWorld::ready() const { return world_ != nullptr; }

double ViewerWorld::speed() const { return speed_; }

quint64 ViewerWorld::seed() const { return seed_; }

quint64 ViewerWorld::tick() const { return world_ ? world_->tick() : 0; }

QString ViewerWorld::layoutDir() const { return layoutDir_; }

QStringList ViewerWorld::layouts() const { return layouts_; }

QVariantMap ViewerWorld::VirtualOutputData::toMap() const
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), id);
    map.insert(QStringLiteral("x"), x);
    map.insert(QStringLiteral("y"), y);
    map.insert(QStringLiteral("width"), width);
    map.insert(QStringLiteral("height"), height);
    map.insert(QStringLiteral("dpr"), dpr);
    return map;
}

int ViewerWorld::indexOf(const QString &id) const
{
    for (int i = 0; i < outputs_.size(); ++i)
        if (outputs_[i].id == id)
            return i;
    return -1;
}

void ViewerWorld::scheduleRegen()
{
    // Dragging mutates the Arrangement at mouse rate; the World is only
    // rebuilt once the edit settles. Between edits the views keep rendering
    // the old World shifted through the new per-view offsets.
    regenTimer_.start();
}

void ViewerWorld::regenerate()
{
    if (outputs_.isEmpty()) {
        world_.reset();
        objects_.clear();
        starPoints_.clear();
        objectCount_ = 0;
        emit statusChanged();
        emit objectsChanged();
        return;
    }

    std::vector<galactic::DisplayRect> displays;
    displays.reserve(std::size_t(outputs_.size()));
    for (const VirtualOutputData &o : outputs_) {
        galactic::DisplayRect display;
        display.id = o.id.toStdString();
        display.x = o.x;
        display.y = o.y;
        display.width = o.width;
        display.height = o.height;
        display.devicePixelRatio = o.dpr;
        displays.push_back(display);
    }
    // Fresh-session semantics: a brand-new World sized from this topology
    // (computeWorldSizing runs inside generate), elapsed reset to zero.
    const auto geometry = galactic::Topology(std::move(displays)).worldGeometry();
    world_ = std::make_unique<galactic::World>(densityMultiplier_ > 0
        ? galactic::makeVisualWorld(geometry, seed_, densityMultiplier_, visualScene_)
        : galactic::World::generate(geometry, seed_));
    targetSeconds_ = 0.0;
    emit statusChanged();
    publish();
}

void ViewerWorld::publish()
{
    if (!world_ || tick() >= stopTick_)
        return;
    // The publish target accumulates at the current pace, so a speed change
    // applies to future progression only — never a leap of the World.
    targetSeconds_ += (1.0 / kPublishHz) * speed_;
    advanceTo(*world_, targetSeconds_, stopTick_);
    if (tick() == stopTick_) {
        publishTimer_.stop();
        targetSeconds_ = world_->elapsedSeconds();
    }
    const galactic::RenderFrame frame = galactic::buildViewModel(*world_);
    objects_.clear();
    starPoints_.clear();
    objectCount_ = int(frame.objects.size() + frame.clouds.size());
    if (nativeStars())
        starPoints_.reserve(qsizetype(frame.objects.size() * sizeof(gc::StarPoint)));
    for (const galactic::RenderObject &object : frame.objects) {
        if (nativeStars() && object.kind == galactic::RenderKind::Star) {
            gc::appendStarPoint(starPoints_, object.x, object.y, object.brightness,
                                object.red, object.green, object.blue);
            if (object.diffuseRadius <= 0.0)
                continue;
        }
        objects_.push_back(gc::objectToMap(object));
    }
    for (const galactic::RenderObject &cloud : frame.clouds)
        objects_.push_back(gc::objectToMap(cloud));
    emit objectsChanged();
}

bool ViewerWorld::runToTick(quint64 tick)
{
    if (!world_ || tick <= this->tick())
        return false;
    stopTick_ = tick;
    if (!publishTimer_.isActive())
        publishTimer_.start();
    return true;
}

bool ViewerWorld::overlaps(const VirtualOutputData &a, const VirtualOutputData &b)
{
    // Strict: flush (seam-sharing) edges are not an overlap.
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height
        && b.y < a.y + a.height;
}

void ViewerWorld::snapToEdges(const QVector<VirtualOutputData> &outputs,
                              VirtualOutputData &moved)
{
    // Collect every flush-edge candidate within the snap distance and keep
    // the nearest, per axis. Deterministic regardless of iteration order.
    double bestX = moved.x;
    double bestDx = std::numeric_limits<double>::max();
    double bestY = moved.y;
    double bestDy = std::numeric_limits<double>::max();
    for (const VirtualOutputData &other : outputs) {
        if (other.id == moved.id)
            continue;
        const double xCandidates[] = {
            other.x,                            // left edges flush
            other.x - moved.width,              // my right edge to its left edge
            other.x + other.width,              // my left edge to its right edge
            other.x + other.width - moved.width // right edges flush
        };
        for (const double candidate : xCandidates) {
            const double d = std::abs(moved.x - candidate);
            if (d <= kSnapDistance && d < bestDx) {
                bestDx = d;
                bestX = candidate;
            }
        }
        const double yCandidates[] = {
            other.y,
            other.y - moved.height,
            other.y + other.height,
            other.y + other.height - moved.height
        };
        for (const double candidate : yCandidates) {
            const double d = std::abs(moved.y - candidate);
            if (d <= kSnapDistance && d < bestDy) {
                bestDy = d;
                bestY = candidate;
            }
        }
    }
    moved.x = bestX;
    moved.y = bestY;
}

ViewerWorld::VirtualOutputData ViewerWorld::resolveOverlaps(
    const QVector<VirtualOutputData> &outputs, const QString &selfId, VirtualOutputData moved)
{
    const VirtualOutputData original = moved;
    for (int pass = 0; pass < 16; ++pass) {
        bool collided = false;
        for (const VirtualOutputData &other : outputs) {
            if (other.id == selfId || !overlaps(moved, other))
                continue;
            collided = true;
            // Slide out along the axis with the smaller correction; the
            // rect keeps its size (KScreen-like push-out, no squash).
            struct Option
            {
                double dx;
                double dy;
                double cost;
            } options[] = {
                {other.x - moved.width - moved.x, 0.0,
                 std::abs(other.x - moved.width - moved.x)},          // move left of it
                {other.x + other.width - moved.x, 0.0,
                 std::abs(other.x + other.width - moved.x)},          // move right of it
                {0.0, other.y - moved.height - moved.y,
                 std::abs(other.y - moved.height - moved.y)},         // move above it
                {0.0, other.y + other.height - moved.y,
                 std::abs(other.y + other.height - moved.y)},         // move below it
            };
            const Option &choice =
                *std::min_element(std::begin(options), std::end(options),
                                  [](const Option &a, const Option &b) { return a.cost < b.cost; });
            moved.x += choice.dx;
            moved.y += choice.dy;
        }
        if (!collided)
            return moved;
    }
    return original; // degenerate (e.g. a larger rect fully covering the slot)
}

QVariantMap ViewerWorld::addOutput()
{
    if (outputs_.size() >= kMaxOutputs)
        return {};
    QSet<QString> used;
    double maxX = 0.0;
    for (const VirtualOutputData &o : outputs_) {
        used.insert(o.id);
        maxX = std::max(maxX, o.x + o.width);
    }
    QString id;
    for (int i = 1; i <= kMaxOutputs && id.isEmpty(); ++i) {
        const QString candidate = QStringLiteral("V%1").arg(i);
        if (!used.contains(candidate))
            id = candidate;
    }
    if (id.isEmpty())
        return {};

    // Cascade right of the current union so the new output is born visible.
    VirtualOutputData created{id, maxX + 120.0, 0.0, 1920.0, 1080.0, 1.0};
    created = resolveOverlaps(outputs_, created.id, created);
    outputs_.push_back(created);
    emit outputsChanged();
    scheduleRegen();
    return created.toMap();
}

bool ViewerWorld::removeOutput(const QString &id)
{
    const int idx = indexOf(id);
    if (idx < 0)
        return false;
    outputs_.remove(idx);
    emit outputsChanged();
    scheduleRegen();
    return true;
}

QVariantMap ViewerWorld::dragOutput(const QString &id, double x, double y)
{
    const int idx = indexOf(id);
    if (idx < 0)
        return {};
    VirtualOutputData moved = outputs_[idx];
    // Whole logical pixels only: keeps drag commits stable and the publish
    // projection free of sub-pixel churn.
    moved.x = std::round(x);
    moved.y = std::round(y);
    snapToEdges(outputs_, moved);
    if (moved.x != outputs_[idx].x || moved.y != outputs_[idx].y) {
        outputs_[idx].x = moved.x;
        outputs_[idx].y = moved.y;
        emit outputsChanged();
        scheduleRegen();
    }
    return outputs_[idx].toMap();
}

QVariantMap ViewerWorld::dropOutput(const QString &id)
{
    const int idx = indexOf(id);
    if (idx < 0)
        return {};
    // Mid-drag the tile may overlap others (pass-through); on drop it must
    // never REST on one: slide it out. resolveOverlaps returns its input
    // unchanged when it is already overlap-free.
    const VirtualOutputData resolved = resolveOverlaps(outputs_, id, outputs_[idx]);
    if (resolved.x != outputs_[idx].x || resolved.y != outputs_[idx].y) {
        outputs_[idx].x = resolved.x;
        outputs_[idx].y = resolved.y;
        emit outputsChanged();
        scheduleRegen();
    }
    return outputs_[idx].toMap();
}

QVariantMap ViewerWorld::resizeOutput(const QString &id, double width, double height, double dpr)
{
    const int idx = indexOf(id);
    if (idx < 0)
        return {};
    VirtualOutputData moved = outputs_[idx];
    moved.width = clampSize(width);
    moved.height = clampSize(height);
    moved.dpr = dpr >= 1.5 ? 2.0 : 1.0;
    // A resize that cannot land without overlap is refused: resolveOverlaps
    // returns its input unchanged when stuck, so detect a residual overlap
    // against any OTHER output and keep the previous footprint instead.
    const VirtualOutputData resolved = resolveOverlaps(outputs_, moved.id, moved);
    bool stuck = false;
    for (const VirtualOutputData &other : outputs_) {
        if (other.id != moved.id && overlaps(resolved, other)) {
            stuck = true;
            break;
        }
    }
    if (!stuck) {
        outputs_[idx] = resolved;
        emit outputsChanged();
        scheduleRegen();
    }
    return outputs_[idx].toMap();
}

bool ViewerWorld::setOutputs(const QVariantList &outputs)
{
    QVector<VirtualOutputData> next;
    for (const QVariant &value : outputs) {
        if (next.size() >= kMaxOutputs)
            break;
        const QVariantMap map = value.toMap();
        if (map.isEmpty())
            continue;
        VirtualOutputData o;
        o.id = map.value(QStringLiteral("id")).toString();
        o.x = map.value(QStringLiteral("x")).toDouble();
        o.y = map.value(QStringLiteral("y")).toDouble();
        o.width = clampSize(map.value(QStringLiteral("width")).toDouble());
        o.height = clampSize(map.value(QStringLiteral("height")).toDouble());
        o.dpr = map.value(QStringLiteral("dpr")).toDouble() >= 1.5 ? 2.0 : 1.0;
        if (!std::isfinite(o.x) || !std::isfinite(o.y))
            continue;
        // Unique, non-empty ids in V<n> form.
        QSet<QString> used;
        for (const VirtualOutputData &r : next)
            used.insert(r.id);
        if (o.id.isEmpty() || used.contains(o.id)) {
            for (int i = 1; i <= kMaxOutputs; ++i) {
                const QString candidate = QStringLiteral("V%1").arg(i);
                if (!used.contains(candidate)) {
                    o.id = candidate;
                    break;
                }
            }
        }
        next.push_back(o);
    }
    if (next.isEmpty())
        return false;

    // Presets and layouts are authored clean, but resolve defensively in
    // authoring order so no persisted file can wedge the UI into overlap.
    QVector<VirtualOutputData> resolved;
    for (const VirtualOutputData &o : next)
        resolved.push_back(resolveOverlaps(resolved, o.id, o));

    outputs_ = resolved;
    emit outputsChanged();
    scheduleRegen();
    return true;
}

QString ViewerWorld::saveLayout(const QString &name)
{
    const QString safe = sanitizeLayoutName(name);
    if (safe.isEmpty() || outputs_.isEmpty())
        return QString();

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("seed"), double(seed_));
    root.insert(QStringLiteral("speed"), speed_);
    QJsonArray outs;
    for (const VirtualOutputData &o : outputs_) {
        QJsonObject entry;
        entry.insert(QStringLiteral("id"), o.id);
        entry.insert(QStringLiteral("x"), o.x);
        entry.insert(QStringLiteral("y"), o.y);
        entry.insert(QStringLiteral("width"), o.width);
        entry.insert(QStringLiteral("height"), o.height);
        entry.insert(QStringLiteral("dpr"), o.dpr);
        outs.append(entry);
    }
    root.insert(QStringLiteral("outputs"), outs);

    const QString path = layoutDir_ + QStringLiteral("/%1.json").arg(safe);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        std::fprintf(stderr, "viewer: cannot write %s\n", qPrintable(path));
        return QString();
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.close();
    refreshLayouts();
    return path;
}

QString ViewerWorld::loadLayout(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QStringLiteral("cannot open %1").arg(path);
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return QStringLiteral("invalid layout JSON: %1").arg(parseError.errorString());
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt() != 1)
        return QStringLiteral("unsupported layout version in %1").arg(path);
    const QJsonArray outs = root.value(QStringLiteral("outputs")).toArray();
    if (outs.isEmpty())
        return QStringLiteral("layout %1 has no outputs").arg(path);

    QVariantList list;
    for (const QJsonValue &value : outs) {
        const QJsonObject entry = value.toObject();
        QVariantMap map;
        map.insert(QStringLiteral("id"), entry.value(QStringLiteral("id")).toString());
        map.insert(QStringLiteral("x"), entry.value(QStringLiteral("x")).toDouble());
        map.insert(QStringLiteral("y"), entry.value(QStringLiteral("y")).toDouble());
        map.insert(QStringLiteral("width"), entry.value(QStringLiteral("width")).toDouble());
        map.insert(QStringLiteral("height"), entry.value(QStringLiteral("height")).toDouble());
        map.insert(QStringLiteral("dpr"), entry.value(QStringLiteral("dpr")).toDouble());
        list.push_back(map);
    }

    if (root.contains(QStringLiteral("speed")))
        setSpeed(root.value(QStringLiteral("speed")).toDouble());
    if (root.contains(QStringLiteral("seed")))
        setSeed(quint64(root.value(QStringLiteral("seed")).toDouble()));
    if (!setOutputs(list))
        return QStringLiteral("layout %1 has no usable outputs").arg(path);
    return QString();
}

void ViewerWorld::refreshLayouts()
{
    QStringList names;
    const QDir dir(layoutDir_);
    const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString &file : files)
        names.push_back(file.chopped(5)); // strip ".json"
    if (names != layouts_) {
        layouts_ = names;
        emit layoutsChanged();
    }
}

void ViewerWorld::setSpeed(double speed)
{
    const double clamped = std::clamp(speed, kMinSpeed, kMaxSpeed);
    if (std::abs(clamped - speed_) < 1.0e-9)
        return;
    speed_ = clamped;
    emit speedChanged();
}

void ViewerWorld::setSeed(quint64 seed)
{
    if (seed == seed_)
        return;
    seed_ = seed;
    emit seedChanged();
    scheduleRegen();
}
