import QtQuick
import QtTest
import "../package/contents/ui/imports/galacticchaos"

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

    WorldServiceClient { id: client }
    JsonTopologySource { id: jsonSource }
    ScreenTopologySource { id: screenSource }
    TopologyModel { id: topology; source: jsonSource }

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
