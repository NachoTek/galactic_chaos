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
        // Both import styles reach here: the classic URI import
        // (import org.nachotek.galacticchaos 1.0) and the package-relative
        // directory import used by the shipped package
        // (import "imports/galacticchaos"). For a directory import Qt passes
        // the qmldir's `module` value, so types register under the same URI in
        // both cases. No assertion: a directory import must not abort a debug
        // build.
        const char *module = (uri && *uri) ? uri : "org.nachotek.galacticchaos";
        qmlRegisterType<WorldServiceClient>(module, 1, 0, "WorldServiceClient");

        qmlRegisterUncreatableType<TopologySource>(
            module, 1, 0, "TopologySource",
            QStringLiteral("TopologySource is an injectable ingestion interface"));
        qmlRegisterType<JsonTopologySource>(module, 1, 0, "JsonTopologySource");
        qmlRegisterType<ScreenTopologySource>(module, 1, 0, "ScreenTopologySource");
        qmlRegisterType<TopologyModel>(module, 1, 0, "TopologyModel");
    }
};

#include "plugin.moc"
