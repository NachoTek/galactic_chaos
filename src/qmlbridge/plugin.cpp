#include <QQmlEngine>
#include <QQmlExtensionPlugin>

#include "render/densestarfield.h"
#include "render/nebulatexture.h"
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
        // Register under the URI Qt resolves for this import. The standalone
        // module declares a name, while the bundled directory lets Qt derive one.
        const char *module = (uri && *uri) ? uri : "org.nachotek.galacticchaos";
        qmlRegisterType<DenseStarField>(module, 1, 0, "DenseStarField");
        qmlRegisterType<WorldServiceClient>(module, 1, 0, "WorldServiceClient");

        qmlRegisterUncreatableType<TopologySource>(
            module, 1, 0, "TopologySource",
            QStringLiteral("TopologySource is an injectable ingestion interface"));
        qmlRegisterType<JsonTopologySource>(module, 1, 0, "JsonTopologySource");
        qmlRegisterType<ScreenTopologySource>(module, 1, 0, "ScreenTopologySource");
        qmlRegisterType<TopologyModel>(module, 1, 0, "TopologyModel");
    }

    void initializeEngine(QQmlEngine *engine, const char *uri) override
    {
        Q_UNUSED(uri)
        engine->addImageProvider(QStringLiteral("galacticchaos-nebula"),
                                 new gc::NebulaTextureProvider);
    }
};

#include "plugin.moc"
