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

#include <QAbstractListModel>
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

#include "eventlog.h"

namespace galactic {
class Arrangement;
class World;
struct WorldConfig;
enum class VisualScene;
}

class ViewerObjectInspector;
class ViewerOutputModel;

class ViewerWorld : public QObject
{
    Q_OBJECT

    // The Virtual outputs as currently displayed, in authoring order. Maps
    // shaped {id, x, y, width, height, dpr} (signed logical desktop pixels).
    // During a drag this is the provisional geometry; save and regeneration
    // always use the committed geometry.
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY outputsChanged)
    // Presentation order is stable for surviving IDs. New IDs append.
    Q_PROPERTY(QAbstractListModel *outputModel READ outputModel CONSTANT)
    // The render-ready Frame shared by all Views in this World. It contains
    // Canvas objects, their tick, and native Star bytes when enabled.
    Q_PROPERTY(QVariant frame READ frame NOTIFY frameChanged)
    // Playback and capture consumers also observe the simulation clock.
    Q_PROPERTY(QVariantList objects READ objects NOTIFY objectsChanged)
    // Single-window object inspector snapshot: hasSelection, id, kind,
    // details (position, velocity, mass and kind-specific state), gone and
    // following. Selection identity includes the run and Cycle.
    Q_PROPERTY(QVariantMap objectInspector READ objectInspector NOTIFY inspectorChanged)
    Q_PROPERTY(int objectCount READ objectCount NOTIFY objectsChanged)
    // Snapshot of the published Frame's simulation counters: Cycle phase,
    // Star count, Galaxy count and remaining Cosmic dust. Refreshed in the
    // same render pass as objects so a seek that republishes a Frame updates
    // the values too.
    Q_PROPERTY(QVariantMap counters READ counters NOTIFY countersChanged)
    // True while a World exists.
    Q_PROPERTY(bool ready READ ready NOTIFY statusChanged)
    Q_PROPERTY(QPointF singleWindowHome READ singleWindowHome CONSTANT)
    // Pace multiplier, clamped to the wallpaper config range (0.25x..60x).
    // Applied to future progression only — the service's forward-only
    // SetSpeed semantics.
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    Q_PROPERTY(quint64 seed READ seed WRITE setSeed NOTIFY seedChanged)
    // Exact decimal text for seed entry, preserving the full unsigned range.
    Q_PROPERTY(QString seedText READ seedText NOTIFY seedChanged)
    // Single-window mode opens paused at tick zero. Arrangement mode runs on
    // launch. Playback is independent of the View and of Arrangement edits.
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(quint64 tick READ tick NOTIFY objectsChanged)
    // Exact seeking (#58): asynchronous so progress is visible and a long seek
    // can be cancelled back to the displayed Frame.
    Q_PROPERTY(bool seeking READ seeking NOTIFY seekChanged)
    Q_PROPERTY(double seekProgress READ seekProgress NOTIFY seekProgressChanged)
    Q_PROPERTY(quint64 seekTick READ seekTick NOTIFY seekProgressChanged)
    Q_PROPERTY(quint64 seekTargetTick READ seekTargetTick NOTIFY seekChanged)
    // One Bookmark per run at the currently displayed tick (#58).
    Q_PROPERTY(bool bookmarkSet READ bookmarkSet NOTIFY bookmarkChanged)
    Q_PROPERTY(quint64 bookmarkTick READ bookmarkTick NOTIFY bookmarkChanged)
    // Automatic per-run event log (#59). The file is JSON Lines; eventLog is
    // the ordered in-memory event records consumed by the #60 timeline.
    Q_PROPERTY(quint64 eventLogRun READ eventLogRun NOTIFY eventLogChanged)
    Q_PROPERTY(QString eventLogPath READ eventLogPath NOTIFY eventLogChanged)
    Q_PROPERTY(QVariantList eventLog READ eventLog NOTIFY eventLogChanged)
    Q_PROPERTY(QVariantList eventLogGaps READ eventLogGaps NOTIFY eventLogChanged)
    Q_PROPERTY(int eventLogGapCount READ eventLogGapCount NOTIFY eventLogChanged)
    Q_PROPERTY(QString eventLogError READ eventLogError NOTIFY eventLogChanged)
    // Viewer-owned Worlds suppress routine individual Star events by default;
    // --record-routine-star-events opts in for the session.
    Q_PROPERTY(bool recordRoutineStarEvents READ recordRoutineStarEvents
               NOTIFY recordRoutineStarEventsChanged)
    // Effective run settings and clock for capture metadata (#63).
    Q_PROPERTY(QString sceneName READ sceneName NOTIFY statusChanged)
    Q_PROPERTY(int density READ density NOTIFY statusChanged)
    Q_PROPERTY(double elapsedSeconds READ elapsedSeconds NOTIFY objectsChanged)
    // Where layouts are saved (~/.local/state/galactic-chaos-viewer/layouts).
    Q_PROPERTY(QString layoutDir READ layoutDir CONSTANT)
    Q_PROPERTY(QStringList layouts READ layouts NOTIFY layoutsChanged)

public:
    enum class Mode { Arrangement, SingleWindow };

    // Configure the seed and optional layout before the first setVisualScene.
    explicit ViewerWorld(Mode mode, QObject *parent = nullptr);
    // Optional effective WorldConfig for deterministic test/repro runs;
    // the default matches the shipped simulation settings.
    explicit ViewerWorld(Mode mode, const galactic::WorldConfig &config,
                         QObject *parent = nullptr);
    explicit ViewerWorld(QObject *parent = nullptr);
    // Out of line: holds unique_ptrs to forward-declared types.
    ~ViewerWorld() override;
    void setVisualScene(galactic::VisualScene scene, int density);

    bool nativeStars() const;
    int objectCount() const { return objectCount_; }
    QByteArray starPoints() const;
    QVariant frame() const;
    QVariantList outputs() const;
    QAbstractListModel *outputModel() const;
    QVariantList objects() const;
    QVariantMap objectInspector() const;
    QVariantMap counters() const { return counters_; }
    bool ready() const;
    QPointF singleWindowHome() const;
    double speed() const;
    quint64 seed() const;
    QString seedText() const;
    quint64 tick() const;
    bool paused() const;
    bool seeking() const;
    double seekProgress() const;
    quint64 seekTick() const;
    quint64 seekTargetTick() const;
    bool bookmarkSet() const;
    quint64 bookmarkTick() const;
    quint64 eventLogRun() const;
    QString eventLogPath() const;
    // Offset is a row count within this run, independent of stream gaps.
    Q_INVOKABLE QVariantList eventLogSince(int offset) const;
    QVariantList eventLog() const;
    QVariantList eventLogGaps() const;
    int eventLogGapCount() const;
    QString eventLogError() const;
    bool recordRoutineStarEvents() const;
    Q_INVOKABLE void setRecordRoutineStarEvents(bool enabled);
    QString sceneName() const;
    int physicsVersion() const;
    int density() const;
    double elapsedSeconds() const;
    QString layoutDir() const;
    QStringList layouts() const;

    void setSpeed(double speed);
    Q_INVOKABLE void setSeed(quint64 seed);
    // Parse a full unsigned 64-bit decimal seed; reject invalid text without
    // changing the current run.
    Q_INVOKABLE bool setSeedFromText(const QString &text);

    // Single-window playback controls. stepOnce advances exactly one physics
    // tick and leaves the run paused; reseeding starts a fresh paused run at
    // tick zero with the current scene and density.
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void setPaused(bool paused);
    Q_INVOKABLE bool stepOnce();

    // Advance to an exact future tick, then hold the published Frame until
    // another milestone is requested.
    Q_INVOKABLE bool runToTick(quint64 tick);

    // Exact seeking (#58, Single-window mode). A forward target advances the
    // current World; a backward target regenerates from the same seed and
    // settings. Both pause on the exact target and render only the target
    // Frame. cancelSeek() restores the previously displayed Frame.
    Q_INVOKABLE bool seekToTick(quint64 tick);
    Q_INVOKABLE bool seekToElapsed(double seconds);
    // Parse an exact unsigned tick ("1200") or elapsed seconds ("2.5s").
    Q_INVOKABLE bool seekFromText(const QString &text);
    Q_INVOKABLE void cancelSeek();

    // One Bookmark at the displayed tick: save replaces the previous one;
    // recall uses the seek path and leaves View framing untouched. A new run
    // clears it; recalling an empty slot leaves the Frame alone.
    Q_INVOKABLE bool saveBookmark();
    Q_INVOKABLE bool recallBookmark();
    Q_INVOKABLE void clearBookmark();

    // Single-window object inspection: select by World point or object id,
    // toggle/release camera follow, or clear the selection.
    Q_INVOKABLE bool selectObjectAt(double worldX, double worldY, double tolerance);
    Q_INVOKABLE bool selectObject(const QString &id);
    Q_INVOKABLE bool toggleObjectFollow();
    Q_INVOKABLE bool setObjectFollow(bool following);
    Q_INVOKABLE void clearInspectedObject();

    // Arrangement editing. All geometry goes through the Arrangement so the
    // snapping and overlap rules cannot be bypassed by the UI. Edits from
    // synchronous outputModel notifications are rejected until the rows settle.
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
    void layoutLoaded();
    void frameChanged();
    void objectsChanged();
    void countersChanged();
    void statusChanged();
    void speedChanged();
    void seedChanged();
    void pausedChanged();
    void seekChanged();
    void seekProgressChanged();
    void seekFinished(bool completed);
    void bookmarkChanged();
    void eventLogChanged();
    void recordRoutineStarEventsChanged();
    void inspectorChanged();
    void layoutsChanged();

private:
    void refreshLayouts();
    template<typename Edit> auto editArrangement(Edit edit);
    void scheduleRegen();
    void regenerate();
    void publish();
    void renderFrame(bool newRun = false);
    void drainWorldEvents();
    void advanceSeek();
    void finishSeek(bool completed);
    void clearBookmarkInternal();

    std::unique_ptr<galactic::Arrangement> arrangement_;
    ViewerOutputModel *outputModel_ = nullptr;
    bool applyingOutputModel_ = false;
    bool started_ = false;
    bool paused_ = false;
    QVariantMap frame_;
    QVariantMap counters_;
    int objectCount_ = 0;
    std::unique_ptr<ViewerObjectInspector> inspector_;
    quint64 runSerial_ = 0;
    std::unique_ptr<galactic::WorldConfig> config_;
    std::unique_ptr<galactic::World> world_;
    ViewerEventLog eventLog_;
    ViewerEventLog::DrainState seekDrain_;
    std::uint64_t worldDrainCursor_ = 0;
    double speed_ = 1.0;
    quint64 seed_ = 24301; // the repo's canonical demo seed
    bool recordRoutineStarEvents_ = false;
    galactic::VisualScene visualScene_{};
    int densityMultiplier_ = 0;
    double targetSeconds_ = 0.0;
    quint64 stopTick_ = std::numeric_limits<quint64>::max();
    bool seeking_ = false;
    double seekProgress_ = 0.0;
    quint64 seekTick_ = 0;
    quint64 seekTargetTick_ = 0;
    quint64 seekBaseTick_ = 0;
    std::unique_ptr<galactic::World> seekWorld_;
    QTimer seekTimer_;
    bool bookmarkSet_ = false;
    quint64 bookmarkTick_ = 0;
    QString layoutDir_;
    QStringList layouts_;
    QTimer publishTimer_;
    QTimer regenTimer_;
};
