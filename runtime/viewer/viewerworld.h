// runtime/viewer/viewerworld.h — the in-process engine behind
// galactic-chaos-viewer (see runtime/viewer/README.md).
//
// ViewerWorld owns:
//
// 1. In Arrangement mode, the authoritative Arrangement (runtime/viewer/arrangement.h): up
//    to six Virtual outputs (id, position, size, DPR) with committed and
//    provisional state. QML captures gestures, but every placement goes
//    through the Arrangement rules: edges snap flush live, overlaps are
//    allowed mid-drag, drop resolves to the nearest valid placement, cancel
//    restores the committed geometry, and gaps are preserved as real World
//    space.
// 2. The in-process galactic::World, regenerated from the committed
//    Arrangement's display-rect union only after a committed change settles
//    (250 ms debounce). World::generate applies computeWorldSizing itself, so
//    this is exactly what a freshly started WorldService would build for that
//    topology (fresh-session semantics). The running service's
//    first-writer-wins hotplug quirk is deliberately NOT modelled: that is
//    the nested-Plasma harness's job.
//    Single-window mode generates once from a fixed reference area.
// 3. The shipped ~30 Hz publish cadence: each publish advances the World and
//    rebuilds the object list from the core view model — the same shape the
//    service publishes and the wallpaper client consumes.
//
// No bus and no service: the viewer never touches the desktop's live
// wallpaper (that decision is the whole point of the tool).
#pragma once

#include <QObject>
#include <QPointF>
#include <QRgb>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <limits>
#include <memory>

namespace galactic {
class Arrangement;
class World;
enum class VisualScene;
}

class ViewerWorld : public QObject
{
    Q_OBJECT

    // The Virtual outputs as currently displayed, in authoring order. Maps
    // shaped {id, x, y, width, height, dpr} (signed logical desktop pixels).
    // During a drag this is the provisional geometry; save and regeneration
    // always use the committed geometry.
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY outputsChanged)
    // The published render objects (RenderObject dictionaries), identical for
    // every view — the layers clip to their own rectangle, exactly as with the
    // service's published list.
    Q_PROPERTY(QVariantList objects READ objects NOTIFY objectsChanged)
    Q_PROPERTY(QByteArray starPoints READ starPoints NOTIFY objectsChanged)
    Q_PROPERTY(bool nativeStars READ nativeStars NOTIFY statusChanged)
    Q_PROPERTY(int objectCount READ objectCount NOTIFY objectsChanged)
    // True while a World exists.
    Q_PROPERTY(bool ready READ ready NOTIFY statusChanged)
    Q_PROPERTY(QPointF singleWindowHome READ singleWindowHome CONSTANT)
    // Pace multiplier, clamped to the wallpaper config range (0.25x..60x).
    // Applied to future progression only — the service's forward-only
    // SetSpeed semantics.
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(quint64 seed READ seed WRITE setSeed NOTIFY seedChanged)
    Q_PROPERTY(quint64 tick READ tick NOTIFY objectsChanged)
    // Where layouts are saved (~/.local/state/galactic-chaos-viewer/layouts).
    Q_PROPERTY(QString layoutDir READ layoutDir CONSTANT)
    Q_PROPERTY(QStringList layouts READ layouts NOTIFY layoutsChanged)

public:
    enum class Mode { Arrangement, SingleWindow };

    // Configure the seed and optional layout before the first setVisualScene.
    explicit ViewerWorld(Mode mode, QObject *parent = nullptr);
    explicit ViewerWorld(QObject *parent = nullptr);
    // Out of line: holds unique_ptrs to forward-declared types.
    ~ViewerWorld() override;
    void setVisualScene(galactic::VisualScene scene, int density);

    bool nativeStars() const;
    int objectCount() const { return objectCount_; }
    QByteArray starPoints() const { return starPoints_; }
    QVariantList outputs() const;
    QVariantList objects() const;
    bool ready() const;
    QPointF singleWindowHome() const;
    double speed() const;
    quint64 seed() const;
    quint64 tick() const;
    QString layoutDir() const;
    QStringList layouts() const;

    void setSpeed(double speed);
    void setSeed(quint64 seed);

    // Advance to an exact future tick, then hold the published Frame until
    // another milestone is requested.
    Q_INVOKABLE bool runToTick(quint64 tick);

    // Arrangement editing. All geometry goes through the Arrangement so the
    // snapping and overlap rules cannot be bypassed by the UI.
    Q_INVOKABLE QVariantMap addOutput();
    Q_INVOKABLE bool removeOutput(const QString &id);
    // Interactive move: snap to flush edges; overlaps are allowed MID-DRAG
    // (tiles may pass through each other, so the tile never fights the
    // cursor). Returns the provisional placement map; commits nothing.
    Q_INVOKABLE QVariantMap dragOutput(const QString &id, double x, double y);
    // Drop: resolve any overlap to the nearest valid placement, commit, and
    // return the final placement map.
    Q_INVOKABLE QVariantMap dropOutput(const QString &id);
    // Cancel an active drag and restore the committed placement.
    Q_INVOKABLE QVariantMap cancelDrag(const QString &id);
    // Resize + DPR change (dpr snaps to 1 or 2). The resized footprint is
    // placed at the nearest valid position relative to the other outputs.
    Q_INVOKABLE QVariantMap resizeOutput(const QString &id, double width, double height,
                                         double dpr);
    // Orientation: swap width and height (never rotate rendered content).
    Q_INVOKABLE QVariantMap toggleOrientation(const QString &id);
    // Replace the whole Arrangement (presets, layout loading). Ids are made
    // unique in authoring order and the list is capped at the maximum output
    // count; returns false (leaving state unchanged) when nothing is usable.
    Q_INVOKABLE bool setOutputs(const QVariantList &outputs);

    // Layout persistence. saveLayout writes committed geometry only and
    // returns the written path, or an empty string on failure; loadLayout
    // returns an error string ("" on success) and leaves outputs, seed and
    // speed untouched on failure.
    Q_INVOKABLE QString saveLayout(const QString &name);
    Q_INVOKABLE QString loadLayout(const QString &path);

signals:
    void outputsChanged();
    void objectsChanged();
    void statusChanged();
    void speedChanged();
    void seedChanged();
    void layoutsChanged();

private:
    void refreshLayouts();
    template<typename Edit> auto editArrangement(Edit edit);
    void scheduleRegen();
    void regenerate();
    void publish();

    std::unique_ptr<galactic::Arrangement> arrangement_;
    bool started_ = false;
    QVariantList objects_;
    QByteArray starPoints_;
    int objectCount_ = 0;
    std::unique_ptr<galactic::World> world_;
    double speed_ = 1.0;
    quint64 seed_ = 24301; // the repo's canonical demo seed
    galactic::VisualScene visualScene_{};
    int densityMultiplier_ = 0;
    double targetSeconds_ = 0.0;
    quint64 stopTick_ = std::numeric_limits<quint64>::max();
    QString layoutDir_;
    QStringList layouts_;
    QTimer publishTimer_;
    QTimer regenTimer_;
};
