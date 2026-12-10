#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDBusAbstractAdaptor>
#include <QDBusMetaType>
#include <QElapsedTimer>
#include <QTimer>
#include <QVariantMap>
#include <QVariantList>
#include <QDateTime>
#include <QDBusVariant>

class World final : public QObject {
 Q_OBJECT
 Q_CLASSINFO("D-Bus Interface", "org.nachotek.GalacticChaos.World1")
 Q_PROPERTY(qulonglong tick READ tick)
 Q_PROPERTY(qulonglong elapsedUsec READ elapsedUsec)
public:
 explicit World(QObject *parent=nullptr):QObject(parent){ clock.start(); QTimer *t=new QTimer(this); connect(t,&QTimer::timeout,this,[this]{++m_tick; emit Delta(m_tick,elapsedUsec(),QVariantList{});}); t->start(16); }
 qulonglong tick() const{return m_tick;}
 qulonglong elapsedUsec() const{return clock.nsecsElapsed()/1000;}
public slots:
 QVariantMap Snapshot(){return {{"tick",m_tick},{"elapsedUsec",elapsedUsec()},{"revision",1},{"objects",QVariantList{QVariantMap{{"id","star-1"},{"x",11.0+double(m_tick)},{"y",20.0},{"radius",4.0}}}}};}
 QVariantMap QueryDelta(qulonglong since){QVariantList ds; if(since<m_tick) ds.append(QVariantMap{{"tick",m_tick},{"elapsedUsec",elapsedUsec()},{"objects",QVariantList{}}}); return {{"fromTick",since},{"toTick",m_tick},{"deltas",ds}};}
signals: void Delta(qulonglong tick,qulonglong elapsedUsec,QVariantList changes);
private: QElapsedTimer clock; qulonglong m_tick=0;
};
int main(int argc,char**argv){QCoreApplication app(argc,argv); auto bus=QDBusConnection::sessionBus(); const QString name="org.nachotek.GalacticChaos.WorldService"; if(!bus.isConnected()) return 2; auto iface=bus.interface(); if(iface->isServiceRegistered(name).value()) return 3; if(!bus.registerObject("/org/nachotek/GalacticChaos/World",new World(&app),QDBusConnection::ExportAllSlots|QDBusConnection::ExportAllSignals|QDBusConnection::ExportAllProperties)) return 4; if(!bus.registerService(name)) return 5; return app.exec();}
#include "main.moc"
