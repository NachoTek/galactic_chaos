import QtQuick
import QtTest
import "../package/contents/ui/imports/galacticchaos"
import "../package/contents/ui/components"

// Direct proof that the *installed* package's package-relative directory import
// loads the bundled native plugin and exposes its registered C++ types.
//
// The harness stages this file next to a `package` symlink that points at the
// installed KPackage, so `../package/contents/ui/imports/galacticchaos` is the
// installed module directory — never the build tree. QML_IMPORT_PATH and
// QML2_IMPORT_PATH are unset for the run. Every type below is implemented in
// C++ in src/qmlbridge; if the plugin did not load they would be unknown and
// this component would fail to compile, which a copied .so alone cannot fake.
TestCase {
    name: "InstalledBundledModule"
    visible: true
    when: windowShown
    width: 160
    height: 120

    WorldServiceClient { id: client }
    JsonTopologySource { id: jsonSource }
    ScreenTopologySource { id: screenSource }
    TopologyModel { id: topology; source: jsonSource }

    WorldView {
        id: view
        anchors.fill: parent
        ready: true
        hasView: true
        viewX: -160
        qualityPin: 0
        nativeStarComponent: Component { DenseStarField {} }
        frameSource: QtObject {
            property bool nativeStars: true
            property int tick: 120
            readonly property var starPoints: {
                const bytes = new ArrayBuffer(48)
                const points = new DataView(bytes)
                const nativeLittleEndian = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1
                // StarPoint has two native doubles, premultiplied RGBA and padding.
                for (const [offset, x] of [[0, -150], [24, -164]]) {
                    points.setFloat64(offset, x, nativeLittleEndian)
                    points.setFloat64(offset + 8, 60, nativeLittleEndian)
                    points.setUint32(offset + 16, 0xff00ffff)
                }
                return bytes
            }
            signal objectsChanged()
            property var sceneObjects: [
                { kind: "star", id: "1", x: -155, y: 60, brightness: 1,
                  diffuseRadius: 24, diffuseR: 0, diffuseG: 1, diffuseB: 0 }
            ]
        }
    }

    SignalSpy { id: painted; target: view; signalName: "scenePainted" }

    function test_sharedRenderer() {
        verify(findChild(view, "denseStarField"))
        verify(findChild(view, "composedRenderer"))
        view.refresh()
        tryVerify(() => painted.count > 0)
        compare(painted.signalArguments[painted.count - 1][0], 120)
    }

    function test_signedOriginPixels() {
        if (Qt.platform.pluginName === "offscreen" || view.GraphicsInfo.api === GraphicsInfo.Software)
            skip("Native point pixels require a windowed Qt Quick graphics backend")
        const stars = findChild(view, "denseStarField")
        verify(stars)
        view.refresh()
        tryVerify(() => painted.count > 0)
        stars.visible = false
        const diffuse = grabImage(view)
        verify(diffuse.green(0, 60) - diffuse.green(30, 60) >= 20,
               "Halo centred at local x=5 extends to the clipped View edge")
        stars.visible = true
        const composed = grabImage(view)
        let visiblePoint = false
        for (let y = 59; y <= 61; ++y) {
            for (let x = 9; x <= 11; ++x)
                visiblePoint = visiblePoint || composed.red(x, y) > diffuse.red(x, y)
            for (let x = 0; x <= 2; ++x)
                compare(composed.pixel(x, y), diffuse.pixel(x, y))
        }
        verify(visiblePoint, "World x=-150 projects to local x=10")
    }

    Image {
        id: texture
        visible: false
    }

    function test_texture_data() {
        return ["galaxies/spiral", "galaxies/barred", "galaxies/elliptical",
                "galaxies/irregular", "galaxies/lenticular", "nebulae/emission",
                "nebulae/reflection", "nebulae/bipolar", "deep-field/stars",
                "deep-field/distant-galaxies"].map(function (name) {
            return { tag: name, path: "../package/contents/ui/components/" + name + ".png" }
        })
    }

    function test_texture(data) {
        texture.source = Qt.resolvedUrl(data.path)
        tryCompare(texture, "status", Image.Ready)
    }

    function test_cxxTypesRegistered() {
        verify(client !== null, "WorldServiceClient instantiated")
        verify(jsonSource !== null, "JsonTopologySource instantiated")
        verify(screenSource !== null, "ScreenTopologySource instantiated")
        verify(topology !== null, "TopologyModel instantiated")

        // Enums and invokables are C++-side API, not QML conveniences.
        compare(typeof WorldServiceClient.Disconnected, "number")
        compare(client.status, WorldServiceClient.Disconnected)
        compare(typeof client.refreshSpeed, "function")
        verify(topology.views !== undefined, "TopologyModel exposes views")

        console.log("INSTALLED IMPORT ok: WorldServiceClient/TopologyModel from " +
                    "the package-bundled plugin (status=" + client.status + ")")
    }
}
