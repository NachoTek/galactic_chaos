// runtime/viewer/objectinspector.h — the Single-window object inspector model
// (Forgejo #61).
//
// Selects one simulated object from the live World, exposes its available
// physical state and tracks it while the World advances. A selected object's
// identity includes the run and Cycle; when it disappears its last known
// details stay visible, it is marked gone and camera follow is released. A
// later object reusing its id in another Cycle must never reattach it.
//
// Plain C++ (no QObject) so the ViewerWorld adapter can expose a single
// snapshot map to QML while the selection rules stay directly testable.
#pragma once

#include "core/stellar.h"
#include "core/viewmodel.h"
#include "core/world.h"

#include <QString>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

class ViewerObjectInspector
{
public:
    bool sync(const galactic::World &world, quint64 runId);
    bool selectObject(const QString &id);
    bool selectAt(double x, double y, double tolerance);
    bool toggleFollow() { return setFollowing(!following_); }
    bool setFollowing(bool following);
    bool clear();

    bool hasSelection() const { return !selectedId_.isEmpty(); }
    void detach() { world_ = nullptr; }
    QString selectedId() const { return selectedId_; }
    QString selectedKind() const { return selectedKind_; }
    QVariantMap details() const { return details_; }
    bool gone() const { return gone_; }
    bool following() const { return following_; }

    QVariantMap state() const
    {
        QVariantMap map;
        map.insert(QStringLiteral("hasSelection"), hasSelection());
        map.insert(QStringLiteral("id"), selectedId_);
        map.insert(QStringLiteral("kind"), selectedKind_);
        map.insert(QStringLiteral("details"), details_);
        map.insert(QStringLiteral("gone"), gone_);
        map.insert(QStringLiteral("following"), following_);
        return map;
    }

private:
    static QVariantMap baseDetails(const galactic::World &world, std::uint64_t id,
                                   const char *kind, double x, double y)
    {
        QVariantMap map;
        map.insert(QStringLiteral("id"), QString::number(id));
        map.insert(QStringLiteral("kind"), QString::fromLatin1(kind));
        map.insert(QStringLiteral("cycle"),
                   QVariant::fromValue<qulonglong>(world.cycle().cycleIndex()));
        map.insert(QStringLiteral("x"), x);
        map.insert(QStringLiteral("y"), y);
        map.insert(QStringLiteral("hasVelocity"), false);
        map.insert(QStringLiteral("hasMass"), false);
        return map;
    }

    static bool inspectObject(const galactic::World &world, const QString &id,
                              QString *kind, QVariantMap *details)
    {
        bool ok = false;
        const std::uint64_t numeric = id.toULongLong(&ok, 10);
        if (!ok)
            return false;

        const auto finish = [&](const QString &foundKind, const QVariantMap &map) {
            if (kind)
                *kind = foundKind;
            if (details)
                *details = map;
            return true;
        };

        for (const galactic::Galaxy &galaxy : world.galaxies()) {
            if (galaxy.id == numeric) {
                QVariantMap map = baseDetails(world, galaxy.id, "galaxy",
                                              galaxy.center.x, galaxy.center.y);
                map.insert(QStringLiteral("hasVelocity"), true);
                map.insert(QStringLiteral("vx"), galaxy.velocity.x);
                map.insert(QStringLiteral("vy"), galaxy.velocity.y);
                map.insert(QStringLiteral("speed"),
                           std::hypot(galaxy.velocity.x, galaxy.velocity.y));
                map.insert(QStringLiteral("hasMass"), true);
                map.insert(QStringLiteral("mass"), galaxy.central.mass);
                map.insert(QStringLiteral("massLabel"), QStringLiteral("Central mass"));
                map.insert(QStringLiteral("galaxyId"), QString::number(galaxy.id));
                map.insert(QStringLiteral("galaxyName"), QString::fromStdString(galaxy.name));
                map.insert(QStringLiteral("galaxyRadius"), galaxy.radius);
                map.insert(QStringLiteral("starCount"),
                           QVariant::fromValue<qulonglong>(galaxy.stars.size()));
                map.insert(QStringLiteral("centralId"), QString::number(galaxy.central.id));
                map.insert(QStringLiteral("centralType"),
                           QString::fromLatin1(galactic::centralMassTypeName(galaxy.central.type)));
                map.insert(QStringLiteral("morphology"),
                           QString::fromLatin1(galactic::galaxyMorphologyName(galaxy.morphology)));
                map.insert(QStringLiteral("color"),
                           QString::fromLatin1(galactic::galaxyColorName(galaxy.color)));
                map.insert(QStringLiteral("anchor"), galaxy.anchor);
                return finish(QStringLiteral("galaxy"), map);
            }
            if (galaxy.central.id == numeric
                && galaxy.central.type != galactic::CentralMassType::Consumed
                && galaxy.central.mass > 0.0) {
                QVariantMap map = baseDetails(world, galaxy.central.id, "central",
                                              galaxy.central.position.x,
                                              galaxy.central.position.y);
                map.insert(QStringLiteral("hasVelocity"), true);
                map.insert(QStringLiteral("vx"), galaxy.velocity.x);
                map.insert(QStringLiteral("vy"), galaxy.velocity.y);
                map.insert(QStringLiteral("speed"),
                           std::hypot(galaxy.velocity.x, galaxy.velocity.y));
                map.insert(QStringLiteral("hasMass"), true);
                map.insert(QStringLiteral("mass"), galaxy.central.mass);
                map.insert(QStringLiteral("centralType"),
                           QString::fromLatin1(galactic::centralMassTypeName(galaxy.central.type)));
                map.insert(QStringLiteral("galaxyId"), QString::number(galaxy.id));
                map.insert(QStringLiteral("galaxyName"), QString::fromStdString(galaxy.name));
                map.insert(QStringLiteral("galaxyRadius"), galaxy.radius);
                map.insert(QStringLiteral("starCount"),
                           QVariant::fromValue<qulonglong>(galaxy.stars.size()));
                map.insert(QStringLiteral("morphology"),
                           QString::fromLatin1(galactic::galaxyMorphologyName(galaxy.morphology)));
                map.insert(QStringLiteral("color"),
                           QString::fromLatin1(galactic::galaxyColorName(galaxy.color)));
                map.insert(QStringLiteral("anchor"), galaxy.anchor);
                return finish(QStringLiteral("central"), map);
            }
            for (const galactic::Star &star : galaxy.stars) {
                if (star.id != numeric)
                    continue;
                QVariantMap map = baseDetails(world, star.id, "star",
                                              star.position.x, star.position.y);
                map.insert(QStringLiteral("hasVelocity"), true);
                map.insert(QStringLiteral("vx"), star.velocity.x);
                map.insert(QStringLiteral("vy"), star.velocity.y);
                map.insert(QStringLiteral("speed"),
                           std::hypot(star.velocity.x, star.velocity.y));
                map.insert(QStringLiteral("hasMass"), true);
                map.insert(QStringLiteral("mass"), star.mass);
                const auto stellar = galactic::stellarProperties(star);
                map.insert(QStringLiteral("stellarClass"),
                           QString::fromLatin1(galactic::stellarClassName(stellar.stellarClass)));
                map.insert(QStringLiteral("lifeStage"),
                           QString::fromLatin1(galactic::stellarStageName(stellar.stage)));
                map.insert(QStringLiteral("radius"), stellar.radius);
                map.insert(QStringLiteral("luminosity"), stellar.luminosity);
                map.insert(QStringLiteral("surfaceTemperature"), stellar.temperature);
                map.insert(QStringLiteral("age"), star.age);
                map.insert(QStringLiteral("lifeExpectancy"), star.lifeExpectancy);
                map.insert(QStringLiteral("massive"), star.lifeExpectancy > 0.0);
                map.insert(QStringLiteral("flung"), star.flung);
                map.insert(QStringLiteral("bornInStarburst"), star.bornInStarburst);
                map.insert(QStringLiteral("galaxyId"), QString::number(galaxy.id));
                map.insert(QStringLiteral("galaxyName"), QString::fromStdString(galaxy.name));
                return finish(QStringLiteral("star"), map);
            }
            for (const galactic::SupernovaRemnant &remnant : galaxy.remnants) {
                if (remnant.id != numeric || !remnant.alive())
                    continue;
                QVariantMap map = baseDetails(world, remnant.id, "supernova-remnant",
                                              remnant.position.x, remnant.position.y);
                map.insert(QStringLiteral("hasVelocity"), true);
                map.insert(QStringLiteral("vx"), remnant.velocity.x);
                map.insert(QStringLiteral("vy"), remnant.velocity.y);
                map.insert(QStringLiteral("speed"),
                           std::hypot(remnant.velocity.x, remnant.velocity.y));
                map.insert(QStringLiteral("radius"), remnant.radius);
                map.insert(QStringLiteral("age"), remnant.age);
                map.insert(QStringLiteral("lifetime"), remnant.lifetime);
                map.insert(QStringLiteral("brightness"), remnant.brightness());
                map.insert(QStringLiteral("galaxyId"), QString::number(galaxy.id));
                map.insert(QStringLiteral("galaxyName"), QString::fromStdString(galaxy.name));
                return finish(QStringLiteral("supernova-remnant"), map);
            }
        }

        for (const galactic::BlackHole &hole : world.blackHoles()) {
            if (hole.id != numeric)
                continue;
            QVariantMap map = baseDetails(world, hole.id, "blackhole",
                                          hole.position.x, hole.position.y);
            map.insert(QStringLiteral("hasVelocity"), true);
            map.insert(QStringLiteral("vx"), hole.velocity.x);
            map.insert(QStringLiteral("vy"), hole.velocity.y);
            map.insert(QStringLiteral("speed"),
                       std::hypot(hole.velocity.x, hole.velocity.y));
            map.insert(QStringLiteral("hasMass"), true);
            map.insert(QStringLiteral("mass"), hole.mass);
            map.insert(QStringLiteral("age"), hole.age);
            map.insert(QStringLiteral("secondsSinceMeal"), hole.secondsSinceMeal);
            map.insert(QStringLiteral("consumedStars"),
                       QVariant::fromValue<qulonglong>(hole.consumedStars));
            map.insert(QStringLiteral("consumedGalaxies"),
                       QVariant::fromValue<qulonglong>(hole.consumedGalaxies));
            map.insert(QStringLiteral("consumedCores"),
                       QVariant::fromValue<qulonglong>(hole.consumedCores));
            map.insert(QStringLiteral("consumedDust"), hole.consumedDust);
            map.insert(QStringLiteral("hostGalaxyId"), QString::number(hole.hostGalaxyId));
            map.insert(QStringLiteral("originGalaxyId"), QString::number(hole.originGalaxyId));
            map.insert(QStringLiteral("shrinking"),
                       hole.secondsSinceMeal >= world.config().blackHoleIdleSeconds
                           && hole.mass > world.config().blackHoleMinMass);
            map.insert(QStringLiteral("dissipating"),
                       hole.secondsSinceMeal >= world.config().blackHoleDissipateIdleSeconds);
            return finish(QStringLiteral("blackhole"), map);
        }

        for (const galactic::Debris &piece : world.debris()) {
            if (piece.id != numeric)
                continue;
            QVariantMap map = baseDetails(world, piece.id, "debris",
                                          piece.position.x, piece.position.y);
            map.insert(QStringLiteral("hasVelocity"), true);
            map.insert(QStringLiteral("vx"), piece.velocity.x);
            map.insert(QStringLiteral("vy"), piece.velocity.y);
            map.insert(QStringLiteral("speed"),
                       std::hypot(piece.velocity.x, piece.velocity.y));
            map.insert(QStringLiteral("hasMass"), true);
            map.insert(QStringLiteral("mass"), piece.mass);
            map.insert(QStringLiteral("massLabel"), QStringLiteral("Debris mass"));
            map.insert(QStringLiteral("radius"), piece.radius);
            map.insert(QStringLiteral("age"), piece.age);
            map.insert(QStringLiteral("lifetime"), piece.lifetime);
            map.insert(QStringLiteral("sourceId"), QString::number(piece.sourceId));
            return finish(QStringLiteral("debris"), map);
        }

        for (const galactic::Nebula &nebula : world.nebulae()) {
            if (nebula.id != numeric)
                continue;
            QVariantMap map = baseDetails(world, nebula.id, "nebula",
                                          nebula.position.x, nebula.position.y);
            map.insert(QStringLiteral("hasMass"), true);
            map.insert(QStringLiteral("mass"), nebula.dust);
            map.insert(QStringLiteral("massLabel"), QStringLiteral("Cosmic dust"));
            map.insert(QStringLiteral("dust"), nebula.dust);
            map.insert(QStringLiteral("initialDust"), nebula.initialDust);
            map.insert(QStringLiteral("dustFraction"), nebula.brightness());
            map.insert(QStringLiteral("brightness"), nebula.brightness());
            map.insert(QStringLiteral("radius"), nebula.radius);
            map.insert(QStringLiteral("galaxySeeded"), nebula.galaxySeeded);
            map.insert(QStringLiteral("starburstActive"),
                       nebula.starburstEndsAt > world.elapsedSeconds());
            return finish(QStringLiteral("nebula"), map);
        }
        return false;
    }

    const galactic::World *world_ = nullptr;
    quint64 runId_ = 0;
    QString selectedId_;
    QString selectedKind_;
    QVariantMap details_;
    quint64 selectedRun_ = 0;
    quint64 selectedCycle_ = 0;
    bool gone_ = false;
    bool following_ = false;
};

inline bool ViewerObjectInspector::sync(const galactic::World &world, quint64 runId)
{
    world_ = &world;
    runId_ = runId;
    if (!hasSelection())
        return false;
    if (runId != selectedRun_)
        return clear();
    if (gone_)
        return false;
    if (world.cycle().cycleIndex() != selectedCycle_) {
        gone_ = true;
        following_ = false;
        return true;
    }
    QString kind;
    QVariantMap next;
    if (!inspectObject(world, selectedId_, &kind, &next)) {
        gone_ = true;
        following_ = false;
        return true;
    }
    const bool changed = next != details_ || kind != selectedKind_;
    selectedKind_ = kind;
    details_ = next;
    return changed;
}

inline bool ViewerObjectInspector::selectObject(const QString &id)
{
    if (!world_)
        return false;
    QString kind;
    QVariantMap next;
    if (!inspectObject(*world_, id, &kind, &next))
        return false;
    const quint64 cycle = world_->cycle().cycleIndex();
    const bool same = hasSelection() && selectedId_ == id && selectedRun_ == runId_
        && selectedCycle_ == cycle && !gone_;
    selectedId_ = id;
    selectedKind_ = kind;
    details_ = next;
    selectedRun_ = runId_;
    selectedCycle_ = cycle;
    gone_ = false;
    if (!same)
        following_ = false;
    return true;
}

inline bool ViewerObjectInspector::selectAt(double x, double y, double tolerance)
{
    if (!world_ || !std::isfinite(x) || !std::isfinite(y))
        return false;
    const galactic::RenderFrame frame = galactic::buildViewModel(*world_);
    double bestDistance = std::numeric_limits<double>::infinity();
    double bestRadius = std::numeric_limits<double>::infinity();
    QString bestId;
    const auto consider = [&](const galactic::RenderObject &object) {
        if (!std::isfinite(object.x) || !std::isfinite(object.y))
            return;
        const double dx = x - object.x;
        const double dy = y - object.y;
        const double distance = dx * dx + dy * dy;
        const double stretched = object.radius * std::max(1.0, object.stretch);
        const double reach = std::max(std::max(0.0, tolerance), stretched);
        if (distance > reach * reach)
            return;
        if (distance < bestDistance
            || (distance == bestDistance && object.radius < bestRadius)) {
            bestDistance = distance;
            bestRadius = object.radius;
            bestId = QString::number(object.id);
        }
    };
    for (const galactic::RenderObject &object : frame.objects)
        consider(object);
    for (const galactic::RenderObject &object : frame.clouds)
        consider(object);
    if (bestId.isEmpty())
        return false;
    return selectObject(bestId);
}

inline bool ViewerObjectInspector::setFollowing(bool following)
{
    if (!following) {
        if (!following_)
            return false;
        following_ = false;
        return true;
    }
    if (!hasSelection() || gone_ || !world_ || following_)
        return false;
    following_ = true;
    return true;
}

inline bool ViewerObjectInspector::clear()
{
    if (!hasSelection() && !following_)
        return false;
    selectedId_.clear();
    selectedKind_.clear();
    details_.clear();
    selectedRun_ = 0;
    selectedCycle_ = 0;
    gone_ = false;
    following_ = false;
    return true;
}
