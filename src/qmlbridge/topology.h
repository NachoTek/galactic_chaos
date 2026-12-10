#pragma once

#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

class QScreen;

// One output snapshot in the signed logical desktop coordinate space
// (docs/spec.md, "Coordinate contract"). Positions may be negative; dpr only
// affects rasterisation, never simulation coordinates.
struct OutputSnapshot
{
    QString id;
    QRectF rect;      // logical desktop rect, half-open edges
    qreal dpr = 1.0;  // device pixel ratio (raster only)
    bool enabled = true;
};

// Explicit, injectable ingestion interface for output topology.
//
// The intended production authority is KWin's KWin::Output (Ticket 2 verdict),
// but that API is not reachable from wallpaper QML and no supported injection
// hook exists in this package. Ingestion is therefore abstracted: any provider
// (KScreen, a Plasma/KWin bridge, a settings UI, tests) implements this
// interface. The only shipping implementation is JsonTopologySource, which is
// PROVISIONAL and fed from QML/JSON; see its comment.
class TopologySource : public QObject
{
    Q_OBJECT

public:
    explicit TopologySource(QObject *parent = nullptr) : QObject(parent) {}
    ~TopologySource() override = default;

    // Called synchronously by TopologyModel::reload(); must return a complete,
    // self-consistent view set (the model applies it atomically).
    virtual QList<OutputSnapshot> outputs() const = 0;

Q_SIGNALS:
    // Emitted after any change; the model re-reads outputs() atomically.
    void outputsChanged();
};

// PROVISIONAL topology provider: JSON/QML-settable output snapshots.
//
// This is NOT authoritative compositor topology. KScreen C++ headers are
// present on this host, but KScreen exposes configuration snapshots
// (KScreen::GetConfigOperation), which the Ticket 2 verdict explicitly rejected
// as runtime authority, and it cannot be exercised headlessly here. This
// provider lets a real bridge or a settings/tests surface feed topology until a
// supported KWin::Output injection path exists.
//
// Accepted JSON: an array of objects with
//   { "id": "DP-1", "x": 0, "y": 0, "width": 1920, "height": 1080, "dpr": 1.0 }
// ("x"/"y" may be negative; "dpr" defaults to 1.0; "w"/"h" are accepted as
// aliases for "width"/"height"). Invalid entries (missing id, non-positive
// size, non-positive dpr) are dropped rather than silently clamped.
class JsonTopologySource : public TopologySource
{
    Q_OBJECT
    Q_PROPERTY(QString json READ json WRITE setJson NOTIFY jsonChanged)

public:
    explicit JsonTopologySource(QObject *parent = nullptr);

    QList<OutputSnapshot> outputs() const override { return m_outputs; }

    QString json() const { return m_json; }
    Q_INVOKABLE void setJson(const QString &json);
    // Programmatic ingestion (same schema as the JSON array). Atomic: emits a
    // single outputsChanged().
    Q_INVOKABLE void setOutputs(const QVariantList &outputs);

Q_SIGNALS:
    void jsonChanged();

private:
    QVector<OutputSnapshot> m_outputs;
    QString m_json;
};

// Authoritative topology provider for the plasmashell process (#14/#19).
//
// The wallpaper runs inside `plasmashell`, whose Qt GUI application sees every
// compositor output through QGuiApplication::screens() (name, logical
// geometry, device pixel ratio). That is the practical in-process authority
// for per-output view rectangles: one provider instance per wallpaper root,
// but each reads the same process-wide screen list, so every containment
// derives the same World view set.
//
// Updates are atomic: screen addition/removal, geometry changes and DPR
// changes all schedule one refresh, and outputsChanged() is emitted only when
// the computed view set actually differs. Consumers (TopologyModel) apply the
// whole set in one step, so an object never sees a half-updated topology.
// Object World coordinates are never touched here.
class ScreenTopologySource : public TopologySource
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY outputsChanged)
    Q_PROPERTY(QStringList screenNames READ screenNames NOTIFY outputsChanged)

public:
    explicit ScreenTopologySource(QObject *parent = nullptr);
    ~ScreenTopologySource() override;

    // Snapshot of every output currently visible to this process, sorted by
    // stable id so the view order is deterministic.
    QList<OutputSnapshot> outputs() const override;

    int count() const { return m_outputs.size(); }
    QStringList screenNames() const;

    // True exactly once per process. Wallpaper roots call this before
    // applying the persisted speed so only one containment writes session
    // speed (#22): the service owns speed, containments must not race.
    Q_INVOKABLE bool claimStartupSpeedWriter();

    // One-line description of the current view set for runtime logging.
    Q_INVOKABLE QString describe() const;

private Q_SLOTS:
    void refresh();

private:
    void connectScreen(QScreen *screen);
    void disconnectScreens();

    QList<OutputSnapshot> m_outputs;
    QVector<QPointer<QScreen>> m_screens;
};

// Output-topology / view model.
//
// Turns output snapshots into: union world bounds (gaps preserved), the
// World<->local view transform, and local half-open clip rectangles. Topology
// updates are applied atomically (one viewsChanged()/boundsChanged() pair) and
// never touch object coordinates: objects live in World space in
// WorldServiceClient and are projected per view.
class TopologyModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject *source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(QVariantList views READ views NOTIFY viewsChanged)
    Q_PROPERTY(QRectF worldBounds READ worldBounds NOTIFY boundsChanged)
    Q_PROPERTY(qreal worldX READ worldX NOTIFY boundsChanged)
    Q_PROPERTY(qreal worldY READ worldY NOTIFY boundsChanged)
    Q_PROPERTY(qreal worldWidth READ worldWidth NOTIFY boundsChanged)
    Q_PROPERTY(qreal worldHeight READ worldHeight NOTIFY boundsChanged)
    Q_PROPERTY(int count READ count NOTIFY viewsChanged)

public:
    explicit TopologyModel(QObject *parent = nullptr);

    QObject *source() const;
    void setSource(QObject *source);

    QVariantList views() const;
    QRectF worldBounds() const;
    qreal worldX() const { return m_bounds.x(); }
    qreal worldY() const { return m_bounds.y(); }
    qreal worldWidth() const { return m_bounds.width(); }
    qreal worldHeight() const { return m_bounds.height(); }
    int count() const { return m_outputs.size(); }

    // Direct injection path for QML/tests; ignores any configured source.
    Q_INVOKABLE void setOutputs(const QVariantList &outputs);

    // World point from a local view point (view id, or empty for no match).
    Q_INVOKABLE QPointF toWorld(const QString &viewId, qreal x, qreal y) const;
    // Local view point from a World point.
    Q_INVOKABLE QPointF toView(const QString &viewId, qreal x, qreal y) const;
    // Half-open local clip for a view: (0,0,w,h), or an empty rect if unknown.
    Q_INVOKABLE QRectF clipFor(const QString &viewId) const;
    // World rect occupied by a view (alias of its snapshot rect).
    Q_INVOKABLE QRectF worldRectFor(const QString &viewId) const;
    // View whose rect contains a World point (half-open), or an empty map.
    Q_INVOKABLE QVariantMap viewAt(qreal worldX, qreal worldY) const;
    // The view matching a Qt Quick Screen.name (case-insensitive), or an empty
    // map. Wallpaper roots use this to pick their own output rect.
    Q_INVOKABLE QVariantMap viewForScreen(const QString &screenName) const;
    // Per-view half-open intersections of a World rect, expressed in local
    // view coordinates: [{id, x, y, w, h, dpr}].
    Q_INVOKABLE QVariantList localClipsFor(qreal x, qreal y, qreal w, qreal h) const;

    const QVector<OutputSnapshot> &outputs() const { return m_outputs; }

Q_SIGNALS:
    void sourceChanged();
    void viewsChanged();
    void boundsChanged();

private Q_SLOTS:
    void reload();

private:
    void applyOutputs(const QVector<OutputSnapshot> &outputs);
    const OutputSnapshot *find(const QString &viewId) const;

    QPointer<QObject> m_sourceObject;
    TopologySource *m_source = nullptr;
    QVector<OutputSnapshot> m_outputs;
    QRectF m_bounds;
};
