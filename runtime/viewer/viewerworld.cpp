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
#include "core/world.h"
#include "render/denseframe.h"
#include "render/framepublication.h"

#include "arrangement.h"

#include "worldservice/simhost.h"

#include "objectinspector.h"
#include "viewerworld.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <utility>

#ifndef GC_VIEWER_BUILD_REVISION
#define GC_VIEWER_BUILD_REVISION "unknown"
#endif

namespace {

constexpr double kPublishHz = 30.0;       // the shipped publish cadence
constexpr double kMinSpeed = 0.25;        // mirrors package/contents/config/main.xml
constexpr double kMaxSpeed = 60.0;
constexpr int kRegenDebounceMs = 250;     // settle time after the last edit

galactic::WorldGeometry singleWindowGeometry()
{
    return galactic::WorldGeometry::rectangle(1920, 1080);
}

std::unique_ptr<galactic::World> buildSingleWindowWorld(
    quint64 seed, int densityMultiplier, galactic::VisualScene scene,
    const galactic::WorldConfig &config)
{
    const auto geometry = singleWindowGeometry();
    return std::make_unique<galactic::World>(densityMultiplier > 0
        ? galactic::makeVisualWorld(geometry, seed, densityMultiplier, scene, config)
        : galactic::World::generate(geometry, seed, config));
}

QString defaultEventLogDirectory()
{
    const QString stateHome = qEnvironmentVariable("XDG_STATE_HOME");
    const QString base = !stateHome.isEmpty()
        ? stateHome
        : QDir::homePath() + QStringLiteral("/.local/state");
    return base + QStringLiteral("/galactic-chaos-viewer/events");
}

QJsonObject worldConfigToJson(const galactic::WorldConfig &config)
{
    QJsonObject settings;

    QJsonObject density;
    density.insert(QStringLiteral("starsPerLogicalPixelSquared"),
                   config.density.starsPerLogicalPixelSquared);
    density.insert(QStringLiteral("galaxiesPerLogicalPixelSquared"),
                   config.density.galaxiesPerLogicalPixelSquared);
    density.insert(QStringLiteral("minStarsPerGalaxy"),
                   static_cast<qint64>(config.density.minStarsPerGalaxy));
    density.insert(QStringLiteral("maxStars"),
                   static_cast<qint64>(config.density.maxStars));
    settings.insert(QStringLiteral("density"), density);
    settings.insert(QStringLiteral("visualPrototype"), config.visualPrototype);

    QJsonObject dust;
    dust.insert(QStringLiteral("dustPerLogicalPixelSquared"),
                config.dust.dustPerLogicalPixelSquared);
    dust.insert(QStringLiteral("nebulaePerLogicalPixelSquared"),
                config.dust.nebulaePerLogicalPixelSquared);
    dust.insert(QStringLiteral("minNebulae"),
                static_cast<qint64>(config.dust.minNebulae));
    dust.insert(QStringLiteral("maxNebulae"),
                static_cast<qint64>(config.dust.maxNebulae));
    dust.insert(QStringLiteral("starFormationDustCost"),
                config.dust.starFormationDustCost);
    dust.insert(QStringLiteral("starFormationMeanIntervalSeconds"),
                config.dust.starFormationMeanIntervalSeconds);
    dust.insert(QStringLiteral("starFormationReferenceArea"),
                config.dust.starFormationReferenceArea);
    dust.insert(QStringLiteral("starburstIntervalSeconds"),
                config.dust.starburstIntervalSeconds);
    dust.insert(QStringLiteral("nebulaRadiusFactor"),
                config.dust.nebulaRadiusFactor);
    if (config.dust.nebulaFocus.has_value()) {
        QJsonObject focus;
        focus.insert(QStringLiteral("x"), config.dust.nebulaFocus->x);
        focus.insert(QStringLiteral("y"), config.dust.nebulaFocus->y);
        dust.insert(QStringLiteral("nebulaFocus"), focus);
    } else {
        dust.insert(QStringLiteral("nebulaFocus"), QJsonValue(QJsonValue::Null));
    }
    dust.insert(QStringLiteral("galaxyFormationDustFraction"),
                config.dust.galaxyFormationDustFraction);
    dust.insert(QStringLiteral("galaxyFormationDustCost"),
                config.dust.galaxyFormationDustCost);
    dust.insert(QStringLiteral("galaxyFormationMinInitialDust"),
                config.dust.galaxyFormationMinInitialDust);
    dust.insert(QStringLiteral("galaxyFormationCentralMass"),
                config.dust.galaxyFormationCentralMass);
    dust.insert(QStringLiteral("galaxyFormationCentralMassPerDust"),
                config.dust.galaxyFormationCentralMassPerDust);
    dust.insert(QStringLiteral("galaxyFormationStarterStars"),
                static_cast<qint64>(config.dust.galaxyFormationStarterStars));
    dust.insert(QStringLiteral("galaxyFormationRadiusFactor"),
                config.dust.galaxyFormationRadiusFactor);
    settings.insert(QStringLiteral("dust"), dust);

    settings.insert(QStringLiteral("massiveStarMassThreshold"),
                    config.massiveStarMassThreshold);
    settings.insert(QStringLiteral("massiveStarLifespan"), config.massiveStarLifespan);
    settings.insert(QStringLiteral("minStarMass"), config.minStarMass);
    settings.insert(QStringLiteral("maxStarMass"), config.maxStarMass);
    settings.insert(QStringLiteral("minCentralMass"), config.minCentralMass);
    settings.insert(QStringLiteral("maxCentralMass"), config.maxCentralMass);
    settings.insert(QStringLiteral("supernovaBlastRadiusFactor"),
                    config.supernovaBlastRadiusFactor);
    settings.insert(QStringLiteral("supernovaImpulse"), config.supernovaImpulse);
    settings.insert(QStringLiteral("supernovaRemnantLifetime"),
                    config.supernovaRemnantLifetime);
    settings.insert(QStringLiteral("includeAnchors"), config.includeAnchors);

    settings.insert(QStringLiteral("enableBlackHoles"), config.enableBlackHoles);
    settings.insert(QStringLiteral("blackHoleStarMassThreshold"),
                    config.blackHoleStarMassThreshold);
    settings.insert(QStringLiteral("blackHoleSeedMassFactor"),
                    config.blackHoleSeedMassFactor);
    settings.insert(QStringLiteral("blackHoleHorizonScale"),
                    config.blackHoleHorizonScale);
    settings.insert(QStringLiteral("blackHoleFeedGain"), config.blackHoleFeedGain);
    settings.insert(QStringLiteral("blackHoleMaxGainPerMeal"),
                    config.blackHoleMaxGainPerMeal);
    settings.insert(QStringLiteral("blackHoleMaxGainPerGalaxy"),
                    config.blackHoleMaxGainPerGalaxy);
    settings.insert(QStringLiteral("blackHoleMaxMass"), config.blackHoleMaxMass);
    settings.insert(QStringLiteral("blackHoleIdleSeconds"), config.blackHoleIdleSeconds);
    settings.insert(QStringLiteral("blackHoleShrinkPerSecond"),
                    config.blackHoleShrinkPerSecond);
    settings.insert(QStringLiteral("blackHoleMinMass"), config.blackHoleMinMass);
    settings.insert(QStringLiteral("blackHoleDissipateIdleSeconds"),
                    config.blackHoleDissipateIdleSeconds);
    settings.insert(QStringLiteral("blackHoleInitialDriftSpeed"),
                    config.blackHoleInitialDriftSpeed);
    settings.insert(QStringLiteral("blackHoleMaxSpeed"), config.blackHoleMaxSpeed);
    settings.insert(QStringLiteral("blackHoleGalaxyPull"), config.blackHoleGalaxyPull);
    settings.insert(QStringLiteral("blackHoleGalaxySwallowFactor"),
                    config.blackHoleGalaxySwallowFactor);
    settings.insert(QStringLiteral("maxBlackHoles"),
                    static_cast<qint64>(config.maxBlackHoles));
    settings.insert(QStringLiteral("denseCoreCollapseMassThreshold"),
                    config.denseCoreCollapseMassThreshold);

    settings.insert(QStringLiteral("enableGalaxyDynamics"), config.enableGalaxyDynamics);
    settings.insert(QStringLiteral("galaxyInitialSpeedMax"),
                    config.galaxyInitialSpeedMax);
    settings.insert(QStringLiteral("galaxyMaxSpeed"), config.galaxyMaxSpeed);
    settings.insert(QStringLiteral("galaxyEncounterRadiusFactor"),
                    config.galaxyEncounterRadiusFactor);
    settings.insert(QStringLiteral("galaxyEncounterBoost"), config.galaxyEncounterBoost);
    settings.insert(QStringLiteral("galaxyMergeRadiusFactor"),
                    config.galaxyMergeRadiusFactor);
    settings.insert(QStringLiteral("galaxyMergeFlingImpulse"),
                    config.galaxyMergeFlingImpulse);

    QJsonObject cycle;
    cycle.insert(QStringLiteral("cycleDurationSeconds"),
                 config.cycle.cycleDurationSeconds);
    cycle.insert(QStringLiteral("formationStartFraction"),
                 config.cycle.formationStartFraction);
    cycle.insert(QStringLiteral("depletionStartFraction"),
                 config.cycle.depletionStartFraction);
    cycle.insert(QStringLiteral("blackHoleStartFraction"),
                 config.cycle.blackHoleStartFraction);
    cycle.insert(QStringLiteral("collapseDurationSeconds"),
                 config.cycle.collapseDurationSeconds);
    cycle.insert(QStringLiteral("endgameDustFraction"),
                 config.cycle.endgameDustFraction);
    cycle.insert(QStringLiteral("endgameSafetyHorizonSeconds"),
                 config.cycle.endgameSafetyHorizonSeconds);
    cycle.insert(QStringLiteral("blackHoleDominanceFraction"),
                 config.cycle.blackHoleDominanceFraction);
    cycle.insert(QStringLiteral("collapsePullPerSecond"),
                 config.cycle.collapsePullPerSecond);
    settings.insert(QStringLiteral("cycle"), cycle);

    settings.insert(QStringLiteral("enableStarMergers"), config.enableStarMergers);
    settings.insert(QStringLiteral("starContactRadiusScale"),
                    config.starContactRadiusScale);
    settings.insert(QStringLiteral("starContactRadiusMin"), config.starContactRadiusMin);
    settings.insert(QStringLiteral("starMergerMinMass"), config.starMergerMinMass);
    settings.insert(QStringLiteral("starMergerRadiusFactor"),
                    config.starMergerRadiusFactor);
    settings.insert(QStringLiteral("starMergerRadiusMin"), config.starMergerRadiusMin);
    settings.insert(QStringLiteral("starMergerInspiralRadiusFactor"),
                    config.starMergerInspiralRadiusFactor);
    settings.insert(QStringLiteral("starMergerInspiralSeconds"),
                    config.starMergerInspiralSeconds);
    settings.insert(QStringLiteral("starMergerMinAgeSeconds"),
                    config.starMergerMinAgeSeconds);
    settings.insert(QStringLiteral("starMergerStartSeconds"),
                    config.starMergerStartSeconds);

    settings.insert(QStringLiteral("enableTidalStripping"), config.enableTidalStripping);
    settings.insert(QStringLiteral("tidalStrippingStrength"), config.tidalStrippingStrength);
    settings.insert(QStringLiteral("tidalSelfBinding"), config.tidalSelfBinding);
    settings.insert(QStringLiteral("tidalStrippingThreshold"),
                    config.tidalStrippingThreshold);
    settings.insert(QStringLiteral("tidalDisruptionDose"), config.tidalDisruptionDose);
    settings.insert(QStringLiteral("tidalStrippingRate"), config.tidalStrippingRate);
    settings.insert(QStringLiteral("tidalDebrisChunkFraction"),
                    config.tidalDebrisChunkFraction);
    settings.insert(QStringLiteral("tidalDebrisPieces"),
                    static_cast<qint64>(config.tidalDebrisPieces));
    settings.insert(QStringLiteral("debrisLifetimeSeconds"), config.debrisLifetimeSeconds);
    settings.insert(QStringLiteral("maxDebris"),
                    static_cast<qint64>(config.maxDebris));
    settings.insert(QStringLiteral("debrisEscapeMargin"), config.debrisEscapeMargin);
    settings.insert(QStringLiteral("tidalDeformationStartRatio"),
                    config.tidalDeformationStartRatio);
    settings.insert(QStringLiteral("tidalDeformationHalfRatio"),
                    config.tidalDeformationHalfRatio);
    settings.insert(QStringLiteral("tidalDeformationMaxStretch"),
                    config.tidalDeformationMaxStretch);
    settings.insert(QStringLiteral("tidalDeformationMinNarrow"),
                    config.tidalDeformationMinNarrow);
    return settings;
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

QVariantMap outputToMap(const std::optional<galactic::DisplayRect> &output)
{
    return output ? outputToMap(*output) : QVariantMap{};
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

QJsonObject eventLogHeader(const galactic::World &world, quint64 seed,
                           const QString &seedText, const QString &scene,
                           int density, quint64 runSerial)
{
    QJsonObject header;
    header.insert(QStringLiteral("type"), QStringLiteral("run"));
    header.insert(QStringLiteral("version"), 1);
    header.insert(QStringLiteral("run"), static_cast<qint64>(runSerial + 1));
    header.insert(QStringLiteral("createdAt"),
                  QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    header.insert(QStringLiteral("buildRevision"),
                  QStringLiteral(GC_VIEWER_BUILD_REVISION));
    header.insert(QStringLiteral("physicsVersion"), galactic::kPhysicsVersion);
    header.insert(QStringLiteral("recordRoutineStarEvents"),
                  world.recordRoutineStarEvents());
    header.insert(QStringLiteral("seed"), seed <= kMaxSafeJsonInteger
                      ? QJsonValue(static_cast<qint64>(seed))
                      : QJsonValue(seedText));
    header.insert(QStringLiteral("seedText"), seedText);
    header.insert(QStringLiteral("scene"), scene);
    header.insert(QStringLiteral("density"), density);
    header.insert(QStringLiteral("fixedTimestepSeconds"),
                  galactic::kFixedTimestepSeconds);
    header.insert(QStringLiteral("settings"), worldConfigToJson(world.config()));

    const galactic::WorldBounds &bounds = world.sizing().bounds;
    QJsonObject worldInfo;
    worldInfo.insert(QStringLiteral("minX"), bounds.minX);
    worldInfo.insert(QStringLiteral("minY"), bounds.minY);
    worldInfo.insert(QStringLiteral("maxX"), bounds.maxX);
    worldInfo.insert(QStringLiteral("maxY"), bounds.maxY);
    worldInfo.insert(QStringLiteral("width"), bounds.width());
    worldInfo.insert(QStringLiteral("height"), bounds.height());
    worldInfo.insert(QStringLiteral("coveredArea"), world.sizing().coveredArea);
    worldInfo.insert(QStringLiteral("expectedStars"),
                     static_cast<qint64>(world.sizing().expectedStars));
    worldInfo.insert(QStringLiteral("expectedGalaxies"),
                     static_cast<qint64>(world.sizing().expectedGalaxies));
    header.insert(QStringLiteral("world"), worldInfo);
    return header;
}

} // namespace

class ViewerOutputModel final : public QAbstractListModel
{
public:
    explicit ViewerOutputModel(const std::vector<galactic::DisplayRect> &outputs, QObject *parent)
        : QAbstractListModel(parent), rows_(outputs)
    {
    }

    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(rows_.size());
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= rowCount())
            return {};

        const auto &output = rows_[index.row()];
        switch (role) {
        case Id: return QString::fromStdString(output.id);
        case X: return output.x;
        case Y: return output.y;
        case Width: return output.width;
        case Height: return output.height;
        case Dpr: return output.devicePixelRatio;
        default: return {};
        }
    }

    QHash<int, QByteArray> roleNames() const override
    {
        return {{Id, "tileId"}, {X, "tileX"}, {Y, "tileY"},
                {Width, "tileWidth"}, {Height, "tileHeight"}, {Dpr, "tileDpr"}};
    }

    void apply(const galactic::Arrangement::DisplayedEffects &effects)
    {
        for (const auto &id : effects.removed) {
            const int row = rowForId(id);
            beginRemoveRows({}, row, row);
            rows_.erase(rows_.begin() + row);
            endRemoveRows();
        }

        for (const auto &output : effects.updated) {
            const int row = rowForId(output.id);
            rows_[row] = output;
            const QModelIndex changed = index(row);
            emit dataChanged(changed, changed, {X, Y, Width, Height, Dpr});
        }

        if (!effects.inserted.empty()) {
            const int first = rowCount();
            const int last = first + static_cast<int>(effects.inserted.size()) - 1;
            beginInsertRows({}, first, last);
            rows_.insert(rows_.end(), effects.inserted.begin(), effects.inserted.end());
            endInsertRows();
        }
    }

private:
    enum Role { Id = Qt::UserRole + 1, X, Y, Width, Height, Dpr };

    int rowForId(const std::string &id) const
    {
        const auto row = std::find_if(rows_.begin(), rows_.end(),
                                      [&id](const auto &output) { return output.id == id; });
        Q_ASSERT(row != rows_.end());
        return static_cast<int>(row - rows_.begin());
    }

    std::vector<galactic::DisplayRect> rows_;
};

ViewerWorld::ViewerWorld(QObject *parent)
    : ViewerWorld(Mode::Arrangement, parent)
{
    setVisualScene(galactic::VisualScene::Survey, 0);
}

ViewerWorld::ViewerWorld(Mode mode, QObject *parent)
    : ViewerWorld(mode, galactic::WorldConfig{}, parent)
{
}

ViewerWorld::ViewerWorld(Mode mode, const galactic::WorldConfig &config, QObject *parent)
    : QObject(parent)
    , paused_(mode == Mode::SingleWindow)
    , config_(std::make_unique<galactic::WorldConfig>(config))
{
    inspector_ = std::make_unique<ViewerObjectInspector>();
    publishTimer_.setTimerType(Qt::PreciseTimer);
    publishTimer_.setInterval(int(std::round(1000.0 / kPublishHz)));
    connect(&publishTimer_, &QTimer::timeout, this, &ViewerWorld::publish);

    seekTimer_.setSingleShot(true);
    seekTimer_.setTimerType(Qt::PreciseTimer);
    seekTimer_.setInterval(0);
    connect(&seekTimer_, &QTimer::timeout, this, &ViewerWorld::advanceSeek);

    if (mode == Mode::Arrangement) {
        arrangement_ = std::make_unique<galactic::Arrangement>();
        outputModel_ = new ViewerOutputModel(arrangement_->provisional(), this);
        // QStandardPaths::AppStateLocation is available starting in Qt 6.6.
        const QString stateHome = qEnvironmentVariable("XDG_STATE_HOME");
        const QString base = !stateHome.isEmpty()
            ? stateHome
            : QDir::homePath() + QStringLiteral("/.local/state");
        layoutDir_ = base + QStringLiteral("/galactic-chaos-viewer/layouts");
        QDir().mkpath(layoutDir_);
        refreshLayouts();

        regenTimer_.setSingleShot(true);
        regenTimer_.setTimerType(Qt::PreciseTimer);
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
    if (firstFrame && arrangement_)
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

QAbstractListModel *ViewerWorld::outputModel() const
{
    return outputModel_;
}

bool ViewerWorld::nativeStars() const { return densityMultiplier_ >= galactic::kNativeStarDensity; }

QVariant ViewerWorld::frame() const
{
    return frame_.isEmpty() ? QVariant::fromValue(nullptr) : QVariant(frame_);
}

QVariantList ViewerWorld::objects() const
{
    return frame_.value(gc::frameCanvasKey).toList();
}

QByteArray ViewerWorld::starPoints() const
{
    return frame_.value(gc::framePointsKey).toByteArray();
}

QVariantMap ViewerWorld::objectInspector() const { return inspector_->state(); }

bool ViewerWorld::ready() const { return world_ != nullptr; }

QPointF ViewerWorld::singleWindowHome() const
{
    const auto bounds = singleWindowGeometry().bounds;
    return {bounds.minX + bounds.width() / 2.0, bounds.minY + bounds.height() / 2.0};
}

double ViewerWorld::speed() const { return speed_; }

quint64 ViewerWorld::seed() const { return seed_; }

QString ViewerWorld::seedText() const { return QString::number(seed_); }

quint64 ViewerWorld::tick() const { return world_ ? world_->tick() : 0; }

bool ViewerWorld::paused() const { return paused_; }

bool ViewerWorld::seeking() const { return seeking_; }

double ViewerWorld::seekProgress() const { return seekProgress_; }

quint64 ViewerWorld::seekTick() const { return seekTick_; }

quint64 ViewerWorld::seekTargetTick() const { return seekTargetTick_; }

bool ViewerWorld::bookmarkSet() const { return bookmarkSet_; }

quint64 ViewerWorld::bookmarkTick() const { return bookmarkTick_; }

quint64 ViewerWorld::eventLogRun() const { return runSerial_; }

QString ViewerWorld::eventLogPath() const { return eventLog_.path(); }

QVariantList ViewerWorld::eventLog() const { return eventLog_.events(); }

QVariantList ViewerWorld::eventLogSince(int offset) const
{
    return eventLog_.eventsSince(offset);
}

QVariantList ViewerWorld::eventLogGaps() const { return eventLog_.gaps(); }

int ViewerWorld::eventLogGapCount() const { return eventLog_.gapCount(); }

QString ViewerWorld::eventLogError() const { return eventLog_.error(); }

bool ViewerWorld::recordRoutineStarEvents() const { return recordRoutineStarEvents_; }

void ViewerWorld::setRecordRoutineStarEvents(bool enabled)
{
    if (recordRoutineStarEvents_ == enabled)
        return;
    recordRoutineStarEvents_ = enabled;
    if (world_)
        world_->setRecordRoutineStarEvents(enabled);
    if (seekWorld_)
        seekWorld_->setRecordRoutineStarEvents(enabled);
    emit recordRoutineStarEventsChanged();
}

QString ViewerWorld::sceneName() const
{
    return QStringLiteral("survey");
}

int ViewerWorld::physicsVersion() const { return galactic::kPhysicsVersion; }

int ViewerWorld::density() const { return densityMultiplier_; }

double ViewerWorld::elapsedSeconds() const
{
    return world_ ? world_->elapsedSeconds() : 0.0;
}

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
    if (seeking_)
        finishSeek(false);
    seekTimer_.stop();
    const auto geometry = arrangement_
        ? galactic::Topology(arrangement_->committed()).worldGeometry()
        : singleWindowGeometry();
    if (!geometry.isValid()) {
        world_.reset();
        if (!arrangement_)
            eventLog_.endRun();
        inspector_->detach();
        if (inspector_->clear())
            emit inspectorChanged();
        const bool hadFrame = !frame_.isEmpty();
        frame_.clear();
        counters_.clear();
        objectCount_ = 0;
        emit statusChanged();
        if (hadFrame)
            emit frameChanged();
        emit objectsChanged();
        emit countersChanged();
        if (!arrangement_)
            emit eventLogChanged();
        return;
    }

    // Generate a fresh World from the selected geometry and reset its clock.
    world_ = arrangement_
        ? std::make_unique<galactic::World>(densityMultiplier_ > 0
            ? galactic::makeVisualWorld(geometry, seed_, densityMultiplier_, visualScene_,
                                        *config_)
            : galactic::World::generate(geometry, seed_, *config_))
        : buildSingleWindowWorld(seed_, densityMultiplier_, visualScene_, *config_);
    // Viewer-owned Worlds use the explicit session recording policy; core,
    // service and probe Worlds keep the default full event history.
    world_->setRecordRoutineStarEvents(recordRoutineStarEvents_);
    targetSeconds_ = world_->elapsedSeconds();
    stopTick_ = std::numeric_limits<quint64>::max();
    seekTick_ = world_->tick();
    if (!arrangement_) {
        publishTimer_.stop();
        if (!paused_) {
            paused_ = true;
            emit pausedChanged();
        }
        // Every Single-window run (launch or reseed) gets its own event file.
        worldDrainCursor_ = 0;
        seekDrain_ = ViewerEventLog::DrainState{};
        eventLog_.beginRun(defaultEventLogDirectory(),
                           eventLogHeader(*world_, seed_, seedText(), sceneName(),
                                          densityMultiplier_, runSerial_),
                           seedText());
    }
    emit statusChanged();
    if (!arrangement_)
        emit eventLogChanged();
    renderFrame(true);
}

void ViewerWorld::publish()
{
    if (!world_ || paused_ || seeking_ || tick() >= stopTick_)
        return;
    // The publish target accumulates at the current pace, so a speed change
    // applies to future progression only — never a leap of the World.
    targetSeconds_ += (1.0 / kPublishHz) * speed_;
    while (world_->tick() < stopTick_
           && world_->elapsedSeconds() + 1.0e-9 < targetSeconds_) {
        world_->step();
        drainWorldEvents();
    }
    if (tick() == stopTick_) {
        publishTimer_.stop();
        targetSeconds_ = world_->elapsedSeconds();
        if (!arrangement_ && !paused_) {
            paused_ = true;
            emit pausedChanged();
        }
    }
    renderFrame();
}

void ViewerWorld::drainWorldEvents()
{
    if (arrangement_ || !world_ || !eventLog_.active())
        return;
    const quint64 before = eventLog_.revision();
    eventLog_.drain(*world_, worldDrainCursor_);
    if (eventLog_.revision() != before)
        emit eventLogChanged();
}

void ViewerWorld::renderFrame(bool newRun)
{
    if (!world_)
        return;
    const galactic::RenderFrame frame = galactic::buildViewModel(*world_);
    objectCount_ = int(frame.objects.size() + frame.clouds.size());
    QVariantMap nextCounters;
    nextCounters.insert(QStringLiteral("cyclePhase"),
                        QString::fromLatin1(galactic::cyclePhaseName(world_->cyclePhase())));
    nextCounters.insert(QStringLiteral("starCount"),
                        static_cast<qulonglong>(world_->starCount()));
    nextCounters.insert(QStringLiteral("galaxyCount"),
                        static_cast<qulonglong>(world_->galaxies().size()));
    nextCounters.insert(QStringLiteral("dustRemaining"), frame.dustRemaining);
    counters_ = std::move(nextCounters);

    QVariant points;
    QVariantList canvasObjects;
    if (nativeStars()) {
        gc::DenseFrame prepared = gc::prepareDenseFrame(frame);
        points = std::move(prepared.starPoints);
        canvasObjects = std::move(prepared.canvasObjects);
    } else {
        canvasObjects.reserve(objectCount_);
        for (const galactic::RenderObject &object : frame.objects)
            canvasObjects.push_back(gc::objectToMap(object));
        for (const galactic::RenderObject &cloud : frame.clouds)
            canvasObjects.push_back(gc::objectToMap(cloud));
    }
    const bool changed = newRun || !gc::sameFrameContents(frame_, canvasObjects, points);
    if (changed)
        frame_ = gc::makeFramePublication(frame.tick, canvasObjects, points);

    const bool inspectorChangedNow = inspector_->sync(*world_, runSerial_);
    if (changed)
        emit frameChanged();
    emit objectsChanged();
    emit countersChanged();
    if (inspectorChangedNow)
        emit inspectorChanged();
}

bool ViewerWorld::selectObjectAt(double worldX, double worldY, double tolerance)
{
    if (!world_)
        return false;
    const bool changed = inspector_->selectAt(worldX, worldY, tolerance);
    if (changed)
        emit inspectorChanged();
    return changed;
}

bool ViewerWorld::selectObject(const QString &id)
{
    if (!world_)
        return false;
    const bool changed = inspector_->selectObject(id);
    if (changed)
        emit inspectorChanged();
    return changed;
}

bool ViewerWorld::toggleObjectFollow()
{
    const bool changed = inspector_->toggleFollow();
    if (changed)
        emit inspectorChanged();
    return changed;
}

bool ViewerWorld::setObjectFollow(bool following)
{
    const bool changed = inspector_->setFollowing(following);
    if (changed)
        emit inspectorChanged();
    return changed;
}

void ViewerWorld::clearInspectedObject()
{
    if (inspector_->clear())
        emit inspectorChanged();
}

bool ViewerWorld::runToTick(quint64 tick)
{
    if (!world_ || tick <= this->tick())
        return false;
    if (seeking_)
        finishSeek(false);
    stopTick_ = tick;
    targetSeconds_ = world_->elapsedSeconds();
    if (paused_) {
        paused_ = false;
        emit pausedChanged();
    }
    if (!publishTimer_.isActive())
        publishTimer_.start();
    return true;
}

bool ViewerWorld::seekToTick(quint64 targetTick)
{
    if (arrangement_ || !started_ || !world_ || seeking_)
        return false;
    if (targetTick == tick()) {
        pause();
        return true;
    }

    // A seek holds playback paused; the displayed Frame stays as it was until
    // the target is reached or the seek is cancelled.
    publishTimer_.stop();
    stopTick_ = std::numeric_limits<quint64>::max();
    targetSeconds_ = world_->elapsedSeconds();
    if (!paused_) {
        paused_ = true;
        emit pausedChanged();
    }

    seekTargetTick_ = targetTick;
    seekBaseTick_ = 0;
    if (targetTick > world_->tick()) {
        // Forward: advance the current World's state, never replay from seed.
        // A copy keeps the previous Frame available for cancellation; the
        // current World is replaced by the target only on completion.
        seekWorld_ = std::make_unique<galactic::World>(*world_);
        seekBaseTick_ = world_->tick();
    } else {
        // Backward: regenerate from the same initial seed and simulation
        // settings, then advance without rendering intermediate Frames.
        seekWorld_ = buildSingleWindowWorld(seed_, densityMultiplier_, visualScene_,
                                            *config_);
    }
    if (!seekWorld_)
        return false;
    // A forward seek already copied the current World's policy; a backward
    // seek regenerates, so apply the persistent Viewer policy here too.
    seekWorld_->setRecordRoutineStarEvents(recordRoutineStarEvents_);
    eventLog_.beginSeekDrain(*seekWorld_, seekDrain_);
    seekTick_ = seekWorld_->tick();
    seekProgress_ = 0.0;
    seeking_ = true;
    emit seekChanged();
    emit seekProgressChanged();
    seekTimer_.start();
    return true;
}

bool ViewerWorld::seekToElapsed(double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0.0)
        return false;
    const long double timestep =
        static_cast<long double>(galactic::kFixedTimestepSeconds);
    const long double maxTick =
        static_cast<long double>(std::numeric_limits<quint64>::max());
    if (static_cast<long double>(seconds) > maxTick * timestep)
        return false;
    const long double ticks = static_cast<long double>(seconds) / timestep;
    if (!std::isfinite(ticks) || ticks < 0.0L)
        return false;
    // Round half away from zero with the floating overload so exact integer
    // quotients (including odd ticks above 2^63) are not shifted by adding
    // 0.5 at this magnitude. Reject the 2^64 boundary before converting.
    const long double rounded = std::round(ticks);
    if (rounded >= std::ldexp(1.0L, 64))
        return false;
    return seekToTick(static_cast<quint64>(rounded));
}

bool ViewerWorld::seekFromText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return false;
    if (trimmed.endsWith(QLatin1Char('s'), Qt::CaseInsensitive)) {
        const QString number = trimmed.left(trimmed.size() - 1);
        bool digit = false;
        bool dot = false;
        for (const QChar ch : number) {
            if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) {
                digit = true;
            } else if (ch == QLatin1Char('.') && !dot) {
                dot = true;
            } else {
                return false;
            }
        }
        if (!digit)
            return false;
        bool ok = false;
        const double seconds = number.toDouble(&ok);
        if (!ok || !std::isfinite(seconds) || seconds < 0.0)
            return false;
        return seekToElapsed(seconds);
    }
    const bool decimal = std::all_of(trimmed.cbegin(), trimmed.cend(), [](QChar ch) {
        return ch >= QLatin1Char('0') && ch <= QLatin1Char('9');
    });
    if (!decimal)
        return false;
    bool ok = false;
    const quint64 target = trimmed.toULongLong(&ok, 10);
    if (!ok)
        return false;
    return seekToTick(target);
}

void ViewerWorld::advanceSeek()
{
    if (!seeking_ || !seekWorld_)
        return;

    // Advance in short bounded chunks without calling renderFrame(), so the
    // UI keeps processing input and can cancel. Drain the core event buffer
    // between chunks into pending records; completion commits them and
    // cancellation discards them with the candidate Frame (#59).
    constexpr int kMaxStepsPerChunk = 2000;
    constexpr qint64 kChunkBudgetMs = 5;
    QElapsedTimer budget;
    budget.start();
    galactic::World &candidate = *seekWorld_;
    int steps = 0;
    while (candidate.tick() < seekTargetTick_ && steps < kMaxStepsPerChunk) {
        const quint64 before = candidate.tick();
        candidate.step();
        ++steps;
        if (candidate.tick() == before) {
            // An empty World cannot reach the requested tick.
            finishSeek(false);
            return;
        }
        // Drain after every step: the core's event ring is bounded, so a
        // 2000-step chunk with bursts can otherwise drop events before the
        // chunk-end drain and create an avoidable gap. Per-step draining
        // keeps only one step's events in the ring while preserving pending
        // records for cancellation and order (#59).
        eventLog_.drainSeek(candidate, seekDrain_);
        if ((steps & 63) == 0 && budget.elapsed() >= kChunkBudgetMs)
            break;
    }
    eventLog_.drainSeek(candidate, seekDrain_);

    if (candidate.tick() >= seekTargetTick_) {
        finishSeek(true);
        return;
    }
    seekTick_ = candidate.tick();
    const quint64 span = seekTargetTick_ - seekBaseTick_;
    seekProgress_ = span > 0
        ? std::clamp(double(seekTick_ - seekBaseTick_) / double(span), 0.0, 1.0)
        : 1.0;
    emit seekProgressChanged();
    seekTimer_.start();
}

void ViewerWorld::finishSeek(bool completed)
{
    if (!seeking_)
        return;
    seekTimer_.stop();
    seeking_ = false;
    bool logChanged = false;
    if (completed && seekWorld_) {
        const std::uint64_t finalCursor = seekDrain_.cursor;
        logChanged = eventLog_.commitSeek(seekDrain_);
        seekDrain_ = ViewerEventLog::DrainState{};
        worldDrainCursor_ = finalCursor;
        world_ = std::move(seekWorld_);
        targetSeconds_ = world_->elapsedSeconds();
        stopTick_ = std::numeric_limits<quint64>::max();
        seekTick_ = world_->tick();
        seekProgress_ = 1.0;
        renderFrame();
    } else {
        // The previous World and rendered Frame were never mutated by the
        // candidate seek, so cancellation is immediate and exact. Its pending
        // event records are discarded with the candidate World.
        seekDrain_ = ViewerEventLog::DrainState{};
        seekWorld_.reset();
        seekProgress_ = 0.0;
        seekTick_ = world_ ? world_->tick() : 0;
    }
    if (logChanged)
        emit eventLogChanged();
    emit seekProgressChanged();
    emit seekChanged();
    emit seekFinished(completed);
}

void ViewerWorld::cancelSeek()
{
    if (!seeking_)
        return;
    finishSeek(false);
}

bool ViewerWorld::saveBookmark()
{
    if (!world_ || seeking_)
        return false;
    const quint64 displayedTick = tick();
    if (bookmarkSet_ && bookmarkTick_ == displayedTick)
        return true;
    bookmarkSet_ = true;
    bookmarkTick_ = displayedTick;
    emit bookmarkChanged();
    return true;
}

bool ViewerWorld::recallBookmark()
{
    if (!world_ || !bookmarkSet_ || seeking_)
        return false;
    if (bookmarkTick_ == tick()) {
        pause();
        return true;
    }
    return seekToTick(bookmarkTick_);
}

void ViewerWorld::clearBookmark()
{
    clearBookmarkInternal();
}

void ViewerWorld::clearBookmarkInternal()
{
    if (!bookmarkSet_ && bookmarkTick_ == 0)
        return;
    bookmarkSet_ = false;
    bookmarkTick_ = 0;
    emit bookmarkChanged();
}

template<typename Edit>
auto ViewerWorld::editArrangement(Edit edit)
{
    if (!arrangement_ || applyingOutputModel_)
        return galactic::Arrangement::EditResult{};
    auto result = edit();
    if (result.settledChanged)
        scheduleRegen();
    if (result.displayed.changed()) {
        {
            // Model observers run synchronously while the rows are in flight.
            const QScopedValueRollback applying(applyingOutputModel_, true);
            outputModel_->apply(result.displayed);
        }
        emit outputsChanged();
    }
    return result;
}

QVariantMap ViewerWorld::addOutput()
{
    const auto edit = editArrangement([&] { return arrangement_->addOutput(); });
    return outputToMap(edit.output);
}

bool ViewerWorld::removeOutput(const QString &id)
{
    return editArrangement([&] { return arrangement_->removeOutput(id.toStdString()); }).accepted;
}

QVariantMap ViewerWorld::dragOutput(const QString &id, double x, double y)
{
    const auto edit = editArrangement([&] {
        return arrangement_->dragOutput(id.toStdString(), x, y);
    });
    return outputToMap(edit.output);
}

QVariantMap ViewerWorld::dropOutput(const QString &id)
{
    const auto edit = editArrangement([&] { return arrangement_->dropOutput(id.toStdString()); });
    return outputToMap(edit.output);
}

QVariantMap ViewerWorld::cancelDrag(const QString &id)
{
    const auto edit = editArrangement([&] { return arrangement_->cancelDrag(id.toStdString()); });
    return outputToMap(edit.output);
}

QVariantMap ViewerWorld::resizeOutput(const QString &id, double width, double height, double dpr)
{
    const auto edit = editArrangement([&] {
        return arrangement_->resizeOutput(id.toStdString(), width, height, dpr);
    });
    return outputToMap(edit.output);
}

QVariantMap ViewerWorld::toggleOrientation(const QString &id)
{
    const auto edit = editArrangement([&] {
        return arrangement_->toggleOrientation(id.toStdString());
    });
    return outputToMap(edit.output);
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

    return editArrangement([&] { return arrangement_->setOutputs(next); }).accepted;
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
    if (applyingOutputModel_)
        return QStringLiteral("cannot load a layout while Arrangement rows are updating");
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
    emit layoutLoaded();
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
    if (seeking_)
        finishSeek(false);
    seed_ = seed;
    emit seedChanged();
    // Starting a new run clears the per-run Bookmark (#58).
    clearBookmarkInternal();
    if (arrangement_)
        scheduleRegen();
    else if (started_) {
        ++runSerial_;
        regenerate();
    }
}

bool ViewerWorld::setSeedFromText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return false;
    for (const QChar ch : trimmed) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9'))
            return false;
    }
    bool ok = false;
    const quint64 parsed = trimmed.toULongLong(&ok, 10);
    if (!ok)
        return false;
    setSeed(parsed);
    return true;
}

void ViewerWorld::pause()
{
    if (paused_)
        return;
    paused_ = true;
    publishTimer_.stop();
    emit pausedChanged();
}

void ViewerWorld::resume()
{
    if (!started_ || !world_)
        return;
    if (seeking_)
        finishSeek(false);
    const bool changed = paused_;
    paused_ = false;
    stopTick_ = std::numeric_limits<quint64>::max();
    targetSeconds_ = world_->elapsedSeconds();
    if (!publishTimer_.isActive())
        publishTimer_.start();
    if (changed)
        emit pausedChanged();
}

void ViewerWorld::togglePause()
{
    if (paused_)
        resume();
    else
        pause();
}

void ViewerWorld::setPaused(bool paused)
{
    if (paused)
        pause();
    else
        resume();
}

bool ViewerWorld::stepOnce()
{
    if (!world_)
        return false;
    if (seeking_)
        finishSeek(false);
    if (!paused_) {
        paused_ = true;
        publishTimer_.stop();
        emit pausedChanged();
    }
    stopTick_ = std::numeric_limits<quint64>::max();
    world_->step();
    drainWorldEvents();
    targetSeconds_ = world_->elapsedSeconds();
    renderFrame();
    return true;
}
