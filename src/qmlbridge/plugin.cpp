#include <QQmlEngine>
#include <QQmlExtensionPlugin>

#include "topology.h"
#include "worldserviceclient.h"

// Project-owned QML extension module for the Galactic Chaos wallpaper.
//
// The host provides Qt6DBus in C++ but no QtDBus QML module, so the wallpaper
// cannot talk to the WorldService directly from QML. This plugin exposes the
// C++ bridge types under org.nachotek.galacticchaos 1.0. It registers only
// project types; Plasma's WallpaperItem remains provided by Plasma.
class GalacticChaosPlugin : public QQmlExtensionPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)

public:
    void registerTypes(const char *uri) override
    {
        Q_ASSERT(QLatin1String(uri) == QLatin1String("org.nachotek.galacticchaos"));
        qmlRegisterType<WorldServiceClient>(uri, 1, 0, "WorldServiceClient");

        qmlRegisterUncreatableType<TopologySource>(
            uri, 1, 0, "TopologySource",
            QStringLiteral("TopologySource is an injectable ingestion interface"));
        qmlRegisterType<JsonTopologySource>(uri, 1, 0, "JsonTopologySource");
        qmlRegisterType<ScreenTopologySource>(uri, 1, 0, "ScreenTopologySource");
        qmlRegisterType<TopologyModel>(uri, 1, 0, "TopologyModel");
    }
};

#include "plugin.moc"
