#pragma once

#include <QDBusServiceWatcher>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

class QDBusError;
class QDBusMessage;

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
// kinds (`nebula`, `supernova-remnant`) and `blackhole` are ordinary objects.
class WorldServiceClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(qulonglong tick READ tick NOTIFY tickChanged)
    Q_PROPERTY(qulonglong elapsedUsec READ elapsedUsec NOTIFY elapsedUsecChanged)
    Q_PROPERTY(uint revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QVariantList objects READ objects NOTIFY objectsChanged)
    Q_PROPERTY(qulonglong cursor READ cursor NOTIFY cursorChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString serviceName READ serviceName CONSTANT)
    // Debug pace multiplier as reported by the service (#11). Additive method
    // on the frozen v1 interface; a client that never calls setSpeed() leaves
    // the service at whatever it was started with (1x by default).
    Q_PROPERTY(double speed READ speed NOTIFY speedChanged)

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
    QVariantMap objectById(const QString &id) const;
    qulonglong cursor() const { return m_cursor; }
    QString lastError() const { return m_lastError; }
    QString serviceName() const;
    double speed() const { return m_speed; }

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
    void objectsChanged();
    void cursorChanged();
    void lastErrorChanged();
    void speedChanged();

private Q_SLOTS:
    void onServiceOwnerChanged(const QString &service, const QString &oldOwner, const QString &newOwner);
    void onDelta(qulonglong tick, qulonglong elapsedUsec, QVariantList changes);
    void onSnapshotReply(const QDBusMessage &message);
    void onSnapshotError(const QDBusError &error, const QDBusMessage &message);
    void onDeltaReply(const QDBusMessage &message);
    void onDeltaError(const QDBusError &error, const QDBusMessage &message);
    void onSetSpeedReply(const QDBusMessage &message);
    void onSetSpeedError(const QDBusError &error, const QDBusMessage &message);
    void onSpeedReply(const QDBusMessage &message);
    void onSpeedError(const QDBusError &error, const QDBusMessage &message);

private:
    void setStatus(Status status);
    void setError(const QString &error);
    void setSpeedValue(double speed);
    void applySnapshot(const QVariantMap &snapshot);
    void applyDelta(qulonglong tick, qulonglong elapsedUsec, const QVariantList &changes);
    void setCursor(qulonglong cursor);
    void clearObjects();

    Status m_status = Disconnected;
    qulonglong m_tick = 0;
    qulonglong m_elapsedUsec = 0;
    uint m_revision = 0;
    QVariantList m_objects;
    qulonglong m_cursor = 0;
    QString m_lastError;
    QDBusServiceWatcher *m_watcher = nullptr;
    bool m_started = false;
    double m_speed = 1.0;
    double m_pendingSpeed = 1.0;
};
