// runtime/viewer/viewerworld.cpp — ViewerWorld implementation.
//
// The in-process engine uses either settled Arrangement geometry or the
// Single-window reference area to generate a World, then publishes the
// core view model at 30 Hz. The publish/step machinery mirrors the --animate mode of
// runtime/frameprobe.cpp, including the object-dictionary shape, so the
// composition receives exactly what the wallpaper client receives from the
// service.
//
// The Qt-free core headers come FIRST: Qt's `emit` keyword macro would
// otherwise rewrite Cycle::emit() and break the parse.
#include "core/topology.h"
#include "core/viewmodel.h"
#include "core/visualscene.h"
#include "render/denseframe.h"

#include "arrangement.h"

#include "worldservice/simhost.h"

#include "viewerworld.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <utility>

namespace {

constexpr double kPublishHz = 30.0;       // the shipped publish cadence
constexpr double kMinSpeed = 0.25;        // mirrors package/contents/config/main.xml
constexpr double kMaxSpeed = 60.0;
constexpr int kRegenDebounceMs = 250;     // settle time after the last edit

galactic::WorldGeometry singleWindowGeometry()
{
    return galactic::WorldGeometry::rectangle(1920, 1080);
}

// Fixed 1/120 s steps only (the core's own timestep invariant); the epsilon
// absorbs floating-point representation, never a whole step.
void advanceTo(galactic::World &world, double targetSeconds, quint64 stopTick)
{
    while (world.tick() < stopTick && world.elapsedSeconds() + 1.0e-9 < targetSeconds)
        world.step();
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

QVariantMap outputToMap(const galactic::DisplayRect &o)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), QString::fromStdString(o.id));
    map.insert(QStringLiteral("x"), o.x);
    map.insert(QStringLiteral("y"), o.y);
    map.insert(QStringLiteral("width"), o.width);
    map.insert(QStringLiteral("height"), o.height);
    map.insert(QStringLiteral("dpr"), o.devicePixelRatio);
    return map;
}

bool sameRect(const galactic::DisplayRect &a, const galactic::DisplayRect &b)
{
    return a.id == b.id && a.x == b.x && a.y == b.y && a.width == b.width
        && a.height == b.height && a.devicePixelRatio == b.devicePixelRatio;
}

bool sameOutputs(const std::vector<galactic::DisplayRect> &a,
                 const std::vector<galactic::DisplayRect> &b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!sameRect(a[i], b[i]))
            return false;
    }
    return true;
}

// Store large seeds as text so JSON readers using doubles preserve every digit.
constexpr quint64 kMaxSafeJsonInteger = (quint64{1} << 53) - 1;

bool parseLayoutSeed(const QJsonValue &value, quint64 *seed)
{
    if (value.isString()) {
        const QString text = value.toString();
        const bool decimal = std::all_of(text.cbegin(), text.cend(), [](QChar ch) {
            return ch >= QLatin1Char('0') && ch <= QLatin1Char('9');
        });
        if (text.isEmpty() || !decimal)
            return false;
        bool ok = false;
        *seed = text.toULongLong(&ok, 10);
        return ok;
    }

    const qint64 integer = value.toInteger(-1);
    if (integer >= 0) {
        *seed = static_cast<quint64>(integer);
        return true;
    }

    // Old layouts could store an in-range double above the signed integer limit.
    constexpr double unsignedLimit = 0x1p64;
    const double legacy = value.toDouble(-1.0);
    if (legacy < 0.0 || legacy >= unsignedLimit || std::trunc(legacy) != legacy)
        return false;
    *seed = static_cast<quint64>(legacy);
    return true;
}

} // namespace

ViewerWorld::ViewerWorld(QObject *parent)
    : ViewerWorld(Mode::Arrangement, parent)
{
    setVisualScene(galactic::VisualScene::Survey, 0);
}

ViewerWorld::ViewerWorld(Mode mode, QObject *parent)
    : QObject(parent)
{
    publishTimer_.setTimerType(Qt::PreciseTimer);
    publishTimer_.setInterval(int(std::round(1000.0 / kPublishHz)));
    connect(&publishTimer_, &QTimer::timeout, this, &ViewerWorld::publish);

    if (mode == Mode::Arrangement) {
        arrangement_ = std::make_unique<galactic::Arrangement>();
        // QStandardPaths::AppStateLocation is available starting in Qt 6.6.
        const QString stateHome = qEnvironmentVariable("XDG_STATE_HOME");
        const QString base = !stateHome.isEmpty()
            ? stateHome
            : QDir::homePath() + QStringLiteral("/.local/state");
        layoutDir_ = base + QStringLiteral("/galactic-chaos-viewer/layouts");
        QDir().mkpath(layoutDir_);
        refreshLayouts();

        regenTimer_.setSingleShot(true);
        regenTimer_.setInterval(kRegenDebounceMs);
        connect(&regenTimer_, &QTimer::timeout, this, &ViewerWorld::regenerate);
    }
}

ViewerWorld::~ViewerWorld() = default;

void ViewerWorld::setVisualScene(galactic::VisualScene scene, int density)
{
    if (started_ && !arrangement_)
        return;
    visualScene_ = scene;
    densityMultiplier_ = density;
    regenTimer_.stop();
    const bool firstFrame = !std::exchange(started_, true);
    regenerate();
    if (firstFrame)
        publishTimer_.start();
}

QVariantList ViewerWorld::outputs() const
{
    if (!arrangement_)
        return {};
    const std::vector<galactic::DisplayRect> &outs = arrangement_->provisional();
    QVariantList list;
    list.reserve(int(outs.size()));
    for (const galactic::DisplayRect &o : outs)
        list.push_back(outputToMap(o));
    return list;
}

bool ViewerWorld::nativeStars() const { return densityMultiplier_ >= galactic::kNativeStarDensity; }

QVariantList ViewerWorld::objects() const { return objects_; }

bool ViewerWorld::ready() const { return world_ != nullptr; }

QPointF ViewerWorld::singleWindowHome() const
{
    const auto bounds = singleWindowGeometry().bounds;
    return {bounds.minX + bounds.width() / 2.0, bounds.minY + bounds.height() / 2.0};
}

double ViewerWorld::speed() const { return speed_; }

quint64 ViewerWorld::seed() const { return seed_; }

quint64 ViewerWorld::tick() const { return world_ ? world_->tick() : 0; }

QString ViewerWorld::layoutDir() const { return layoutDir_; }

QStringList ViewerWorld::layouts() const { return layouts_; }

void ViewerWorld::scheduleRegen()
{
    // Committed edits are debounced so rapid resize/preset/layout changes
    // rebuild the World once the edit settles. Provisional drag geometry never
    // schedules regeneration.
    if (arrangement_ && started_)
        regenTimer_.start();
}

void ViewerWorld::regenerate()
{
    const auto geometry = arrangement_
        ? galactic::Topology(arrangement_->committed()).worldGeometry()
        : singleWindowGeometry();
    if (!geometry.isValid()) {
        world_.reset();
        objects_.clear();
        starPoints_.clear();
        objectCount_ = 0;
        emit statusChanged();
        emit objectsChanged();
        return;
    }

    // Generate a fresh World from the selected geometry and reset its clock.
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
    objectCount_ = int(frame.objects.size() + frame.clouds.size());
    if (nativeStars()) {
        gc::DenseFrame prepared = gc::prepareDenseFrame(frame);
        starPoints_ = std::move(prepared.starPoints);
        objects_ = std::move(prepared.canvasObjects);
    } else {
        objects_.clear();
        starPoints_.clear();
        for (const galactic::RenderObject &object : frame.objects)
            objects_.push_back(gc::objectToMap(object));
        for (const galactic::RenderObject &cloud : frame.clouds)
            objects_.push_back(gc::objectToMap(cloud));
    }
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

// A clean drop changes only committed geometry. Cancellation changes only
// the displayed geometry. Handle both independently for every edit.
template<typename Edit>
auto ViewerWorld::editArrangement(Edit edit)
{
    if (!arrangement_)
        return decltype(edit()){};
    const auto displayed = arrangement_->provisional();
    const auto settled = arrangement_->committed();
    auto result = edit();
    if (!sameOutputs(settled, arrangement_->committed()))
        scheduleRegen();
    if (!sameOutputs(displayed, arrangement_->provisional()))
        emit outputsChanged();
    return result;
}

QVariantMap ViewerWorld::addOutput()
{
    const auto created = editArrangement([&] { return arrangement_->addOutput(); });
    return created ? outputToMap(*created) : QVariantMap{};
}

bool ViewerWorld::removeOutput(const QString &id)
{
    return editArrangement([&] { return arrangement_->removeOutput(id.toStdString()); });
}

QVariantMap ViewerWorld::dragOutput(const QString &id, double x, double y)
{
    const auto key = id.toStdString();
    if (!editArrangement([&] { return arrangement_->dragOutput(key, x, y); }))
        return {};
    const auto *output = arrangement_->findProvisional(key);
    return output ? outputToMap(*output) : QVariantMap{};
}

QVariantMap ViewerWorld::dropOutput(const QString &id)
{
    const auto key = id.toStdString();
    if (!editArrangement([&] { return arrangement_->dropOutput(key); }))
        return {};
    const auto *output = arrangement_->findProvisional(key);
    return output ? outputToMap(*output) : QVariantMap{};
}

QVariantMap ViewerWorld::cancelDrag(const QString &id)
{
    const auto key = id.toStdString();
    if (!editArrangement([&] { return arrangement_->cancelDrag(key); }))
        return {};
    const auto *output = arrangement_->findProvisional(key);
    return output ? outputToMap(*output) : QVariantMap{};
}

QVariantMap ViewerWorld::resizeOutput(const QString &id, double width, double height, double dpr)
{
    const auto key = id.toStdString();
    if (!editArrangement([&] { return arrangement_->resizeOutput(key, width, height, dpr); }))
        return {};
    const auto *output = arrangement_->findProvisional(key);
    return output ? outputToMap(*output) : QVariantMap{};
}

QVariantMap ViewerWorld::toggleOrientation(const QString &id)
{
    const auto key = id.toStdString();
    if (!editArrangement([&] { return arrangement_->toggleOrientation(key); }))
        return {};
    const auto *output = arrangement_->findProvisional(key);
    return output ? outputToMap(*output) : QVariantMap{};
}

bool ViewerWorld::setOutputs(const QVariantList &outputs)
{
    std::vector<galactic::DisplayRect> next;
    next.reserve(std::min<int>(int(outputs.size()), galactic::Arrangement::kMaxOutputs));
    for (const QVariant &value : outputs) {
        const QVariantMap map = value.toMap();
        if (map.isEmpty())
            continue;
        galactic::DisplayRect o;
        o.id = map.value(QStringLiteral("id")).toString().toStdString();
        o.x = map.value(QStringLiteral("x")).toDouble();
        o.y = map.value(QStringLiteral("y")).toDouble();
        o.width = map.value(QStringLiteral("width")).toDouble();
        o.height = map.value(QStringLiteral("height")).toDouble();
        o.devicePixelRatio = map.value(QStringLiteral("dpr")).toDouble();
        next.push_back(o);
    }

    return editArrangement([&] { return arrangement_->setOutputs(next); });
}

QString ViewerWorld::saveLayout(const QString &name)
{
    if (!arrangement_)
        return {};
    const QString safe = sanitizeLayoutName(name);
    const auto &committed = arrangement_->committed();
    if (safe.isEmpty() || committed.empty())
        return QString();

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("seed"), seed_ <= kMaxSafeJsonInteger
                    ? QJsonValue(static_cast<qint64>(seed_))
                    : QJsonValue(QString::number(seed_)));
    root.insert(QStringLiteral("speed"), speed_);
    QJsonArray outs;
    for (const galactic::DisplayRect &o : committed) {
        QJsonObject entry;
        entry.insert(QStringLiteral("id"), QString::fromStdString(o.id));
        entry.insert(QStringLiteral("x"), o.x);
        entry.insert(QStringLiteral("y"), o.y);
        entry.insert(QStringLiteral("width"), o.width);
        entry.insert(QStringLiteral("height"), o.height);
        entry.insert(QStringLiteral("dpr"), o.devicePixelRatio);
        outs.append(entry);
    }
    root.insert(QStringLiteral("outputs"), outs);

    const QString path = layoutDir_ + QStringLiteral("/%1.json").arg(safe);
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()
        || !file.commit()) {
        std::fprintf(stderr, "viewer: cannot write %s\n", qPrintable(path));
        return QString();
    }
    refreshLayouts();
    return path;
}

QString ViewerWorld::loadLayout(const QString &path)
{
    if (!arrangement_)
        return QStringLiteral("layouts require Arrangement mode");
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

    const bool hasSeed = root.contains(QStringLiteral("seed"));
    quint64 parsedSeed = 0;
    if (hasSeed
        && !parseLayoutSeed(root.value(QStringLiteral("seed")), &parsedSeed))
        return QStringLiteral("invalid seed in %1").arg(path);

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

    // Apply outputs first: if the layout has no usable output, fail before
    // touching seed or speed so a failed load preserves all three.
    if (!setOutputs(list))
        return QStringLiteral("layout %1 has no usable outputs").arg(path);
    if (root.contains(QStringLiteral("speed")))
        setSpeed(root.value(QStringLiteral("speed")).toDouble());
    if (hasSeed)
        setSeed(parsedSeed);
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
    if (seed == seed_ || (started_ && !arrangement_))
        return;
    seed_ = seed;
    emit seedChanged();
    scheduleRegen();
}
