#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>
#include <QVariantMap>
#include <QVariantList>
#include <cassert>
#include <iostream>

// Wire format (QtDBus): "objects" arrives as variant holding av (array of
// variants), each element a variant holding a{sv}. Scalar variants decode
// automatically, but nested array/map content stays QDBusArgument and must be
// streamed explicitly: unwrap each element, then use QDBusArgument's
// associative-container extractor (qdbusargument.h) for the map.
// This decode pattern is what the future QML bridge module will reuse.
static QVariantList decodeObjects(const QVariant &v) {
 QVariantList out;
 QDBusArgument outer = v.value<QDBusArgument>();
 outer.beginArray();
 while (!outer.atEnd()) {
  QDBusVariant wrap; outer >> wrap;
  QDBusArgument inner = wrap.variant().value<QDBusArgument>();
  QVariantMap m; inner >> m;
  out.append(m);
 }
 outer.endArray();
 return out;
}

static QVariantMap call(const char *method, QVariant arg = {}) {
 QDBusInterface api("org.nachotek.GalacticChaos.WorldService", "/org/nachotek/GalacticChaos/World", "org.nachotek.GalacticChaos.World1", QDBusConnection::sessionBus());
 QDBusReply<QVariantMap> reply = arg.isValid() ? api.call(method,arg) : api.call(method);
 if (!reply.isValid()) { std::cerr << reply.error().message().toStdString() << '\n'; std::abort(); }
 return reply.value();
}
int main(int argc,char **argv) {
 QCoreApplication app(argc,argv);
 const QString mode = argc > 1 ? argv[1] : "read";
 auto snap=call("Snapshot"); auto objs=decodeObjects(snap["objects"]); assert(!objs.empty()); auto star=objs.first().toMap();
 if(mode=="fixture") {
  struct O { const char *id; int x,y,w,h; bool visible; } outs[]={{"DP-3",0,1032,1920,1080,false},{"DP-2",1920,1080,1920,1080,false},{"DP-1",1920,0,1920,1080,false},{"HDMI-A-1",3840,626,1080,1920,false}};
  for(auto o:outs){bool v=star["x"].toDouble()>=o.x&&star["x"].toDouble()<o.x+o.w&&star["y"].toDouble()>=o.y&&star["y"].toDouble()<o.y+o.h; assert(v==o.visible);}
 }
 if(mode=="delta") { auto d=call("QueryDelta",snap["tick"]); assert(d["fromTick"].toULongLong()==snap["tick"].toULongLong()); assert(d["toTick"].toULongLong()>=d["fromTick"].toULongLong()); }
 std::cout<<snap["tick"].toULongLong()<<" "<<star["x"].toDouble()<<" "<<star["y"].toDouble()<<"\n";
}
