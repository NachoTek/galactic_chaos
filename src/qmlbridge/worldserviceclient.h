#pragma once

#include <QDBusUnixFileDescriptor>
#include <QTimer>

#include <QDBusServiceWatcher>
#include <QHash>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>

class QDBusError;
class QDBusMessage;
class TopologySource;

// QML client for the frozen WorldService v1 protocol
// (docs/spec.md, "Ticket 3 — Brokered WorldService Slice 1").
//
// The host has Qt6DBus in C++ but no QtDBus QML module, which is why this
// bridge exists. This object is the QML-usable surface: it owns the D-Bus
// connection, decodes nested a{sv}/av payloads, applies Delta signals, can
// catch up from a cursor with QueryDelta, and re-fetches a full Snapshot when
// the bus-name owner changes (QDBusServiceWatcher).
//
// Slice 2 scope only: one client per wallpaper root, no shared C++ World
// object, no simulation. Objects are rendered separately in each root.
//
// Lifecycle (#24): a Delta change dict may be a tombstone (`removed: true`),
// in which case the object is dropped and objectsChanged() is emitted. Cloud
// kinds (`nebula`, `supernova-remnant`) and `blackhole`/`debris` are ordinary
// objects.
class WorldServiceClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(qulonglong tick READ tick NOTIFY tickChanged)
    Q_PROPERTY(qulonglong elapsedUsec READ elapsedUsec NOTIFY elapsedUsecChanged)
    Q_PROPERTY(uint revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QVariant frame READ frame NOTIFY frameChanged)
    Q_PROPERTY(QVariantList objects READ objects NOTIFY objectsChanged)
    Q_PROPERTY(bool renderOnly MEMBER m_renderOnly)
    Q_PROPERTY(bool nativeStars READ nativeStars NOTIFY objectsChanged)
    Q_PROPERTY(QByteArray starPoints READ starPoints NOTIFY objectsChanged)
    Q_PROPERTY(QVariantList sceneObjects READ sceneObjects NOTIFY objectsChanged)
    Q_PROPERTY(qulonglong cursor READ cursor NOTIFY cursorChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString serviceName READ serviceName CONSTANT)
    // Debug pace multiplier as reported by the service (#11). Additive method
    // on the frozen v1 interface; a client that never calls setSpeed() leaves
    // the service at whatever it was started with (1x by default).
    Q_PROPERTY(double speed READ speed NOTIFY speedChanged)
    // Authoritative topology publisher (v1.1, additive). On Ready the client
    // sends this source's complete output set to the service with
    // SetTopology() exactly once per service epoch; after an owner replacement
    // it re-sends it and re-applies the last pace set with setSpeed(). When no
    // source is bound, an internal ScreenTopologySource (QGuiApplication
    // screens of this process) is used, so the wallpaper needs no extra wiring.
    Q_PROPERTY(QObject *topologySource READ topologySource WRITE setTopologySource NOTIFY topologySourceChanged)
    Q_PROPERTY(bool topologyPublished READ topologyPublished NOTIFY topologyPublishedChanged)

public:
    enum Status {
        Disconnected = 0,
        Connecting,
        Ready,
    };
    Q_ENUM(Status)

    explicit WorldServiceClient(QObject *parent = nullptr);
    ~WorldServiceClient() override;

    Status status() const { return m_status; }
    qulonglong tick() const { return m_tick; }
    qulonglong elapsedUsec() const { return m_elapsedUsec; }
    uint revision() const { return m_revision; }
    QVariantList objects() const { return m_objects; }
    bool nativeStars() const { return m_nativeStars; }
    QByteArray starPoints() const { return m_starPoints; }
    QVariant frame() const;
    QVariantList sceneObjects() const { return m_nativeStars ? m_sceneObjects : m_objects; }
    QVariantMap objectById(const QString &id) const;
    qulonglong cursor() const { return m_cursor; }
    QString lastError() const { return m_lastError; }
    QString serviceName() const;
    double speed() const { return m_speed; }
    QObject *topologySource() const { return m_topologySource.data(); }
    void setTopologySource(QObject *source);
    bool topologyPublished() const { return m_topologyPublished; }

    // Connects to the session bus, subscribes to Delta and watches the bus
    // name. Fetches a Snapshot if the service is already running.
    Q_INVOKABLE void start();
    // Drops the subscription and forgets all state.
    Q_INVOKABLE void stop();
    // Fetches a fresh Snapshot (full state, resets the cursor to its tick).
    Q_INVOKABLE void refresh();
    // Fetches QueryDelta(cursor) and applies the returned deltas. If the
    // service epoch no longer matches the cursor a full Snapshot is fetched.
    Q_INVOKABLE void catchUp();
    // Sets the debug pace multiplier on the service (0.01x-1000x; the service
    // rejects anything outside its bounds). Does not require start().
    Q_INVOKABLE void setSpeed(double speed);
    // Reads the service's current multiplier back into the speed property.
    Q_INVOKABLE void refreshSpeed();

Q_SIGNALS:
    void statusChanged();
    void tickChanged();
    void elapsedUsecChanged();
    void revisionChanged();
    void frameChanged();
    void objectsChanged();
    void cursorChanged();
    void lastErrorChanged();
    void speedChanged();
    void topologySourceChanged();
    void topologyPublishedChanged();

private Q_SLOTS:
    void onServiceOwnerChanged(const QString &service, const QString &oldOwner, const QString &newOwner);
    void onDelta(qulonglong tick, qulonglong elapsedUsec, QVariantList changes);
    void onRenderFrame(qulonglong tick, qulonglong elapsedUsec, const QByteArray &points, QVariantList scene);
    void onRenderFrameFd(qulonglong tick, qulonglong elapsedUsec, const QDBusUnixFileDescriptor &points,
                         const QByteArray &sceneJson);
    void onDenseFrame(qulonglong tick, qulonglong elapsedUsec, const QByteArray &encodedObjects);
    void onSnapshotReply(const QDBusMessage &message);
    void onSnapshotError(const QDBusError &error, const QDBusMessage &message);
    void onDeltaReply(const QDBusMessage &message);
    void onDeltaError(const QDBusError &error, const QDBusMessage &message);
    void onSetSpeedReply(const QDBusMessage &message);
    void onSetSpeedError(const QDBusError &error, const QDBusMessage &message);
    void onSpeedReply(const QDBusMessage &message);
    void onSpeedError(const QDBusError &error, const QDBusMessage &message);
    void onTopologyReply(const QDBusMessage &message);
    void onTopologyError(const QDBusError &error, const QDBusMessage &message);
    void onRestoreSpeedReply(const QDBusMessage &message);
    void onRestoreSpeedError(const QDBusError &error, const QDBusMessage &message);
    void onTopologyOutputsChanged();

private:
    void setStatus(Status status);
    void setError(const QString &error);
    void setSpeedValue(double speed);
    void applySnapshot(const QVariantMap &snapshot);
    void applyDelta(qulonglong tick, qulonglong elapsedUsec, const QVariantList &changes);
    void setCursor(qulonglong cursor);
    void clearObjects();
    void setDeltaSubscription(bool subscribe);
    void requestSnapshot(const QString &method);
    void indexObjects();
    void updateRenderFrame();
    void publishFrame(const QVariant &canvas = {});
    void finishLiveFrame(qulonglong tick, qulonglong elapsedUsec, const QVariant &canvas = {});
    void flushRenderFrame();
    // New service epoch (first start or owner replacement): publish topology,
    // restore the last explicitly-set pace, then fetch a Snapshot.
    void beginEpoch();
    QVariantList gatherTopology();
    void ensureInternalTopology();
    void attachTopologySource();
    void detachTopologySource();
    void sendRefreshTopology();
    void flushPendingTopologyRefresh();
    void afterTopology(bool accepted);
    void restoreSpeedThenRefresh();
    void setTopologyPublished(bool published);

    Status m_status = Disconnected;
    qulonglong m_tick = 0;
    qulonglong m_elapsedUsec = 0;
    uint m_revision = 0;
    QVariantList m_objects;
    QHash<QString, qsizetype> m_objectIndices;
    bool m_nativeStars = false;
    bool m_renderOnly = false;
    QByteArray m_starPoints;
    QVariantList m_sceneObjects;
    QVariantMap m_frame;
    struct PendingRenderFrame {
        qulonglong tick = 0;
        qulonglong elapsedUsec = 0;
        QByteArray points;
        QDBusUnixFileDescriptor file;
        QVariantList scene;
        QByteArray sceneJson;
    };
    PendingRenderFrame m_pendingRenderFrame;
    QTimer m_renderTimer;
    bool m_deltaSubscribed = false;
    qulonglong m_cursor = 0;
    QString m_lastError;
    QDBusServiceWatcher *m_watcher = nullptr;
    bool m_started = false;
    double m_speed = 1.0;
    double m_pendingSpeed = 1.0;
    // Pace last applied/requested by this client; re-applied to a new owner
    // (service restart) so settings-driven speed does not silently reset to 1x.
    double m_desiredSpeed = 1.0;
    bool m_speedExplicit = false;
    QPointer<QObject> m_topologySource;
    QObject *m_internalTopology = nullptr;
    QMetaObject::Connection m_topologyConnection;
    bool m_topologyPublished = false;
    // Topology refresh state is per service epoch: an old owner's reply, or a
    // source change while no owner is live, must never carry into a new epoch
    // and must never activate a stopped service.
    quint64 m_epoch = 0;
    bool m_topologyDirty = false;
    bool m_refreshUnsupported = false;
};
