import QtQuick
import QtTest
import "../package/contents/ui/imports/galacticchaos"

// Drives the real settings page (the installed package's
// contents/ui/configGeneral.qml) inside the nested session and asserts that it
// pushes the multiplier to the running WorldService over D-Bus. This is the
// settings half of the #22 runtime check: the harness measures the resulting
// pace change separately.
//
// The harness stages this file in an evidence directory next to a `package`
// symlink that points at the installed KPackage, so the package-relative
// directory import above resolves to the *installed* bundled module with no
// QML_IMPORT_PATH (see runtime/nested-plasma-check.sh). Running it directly
// from runtime/ would look for the module in the source tree, which only has
// the build-time copy.
TestCase {
    id: test
    name: "Settings"

    property var page: null
    property var observer: null

    function init() {
        if (!page) {
            var component = Qt.createComponent(Qt.resolvedUrl("../package/contents/ui/configGeneral.qml"))
            verify(component.status === Component.Ready,
                   "configGeneral.qml failed to load: " + component.errorString())
            page = component.createObject(test)
            verify(page !== null, "configGeneral.qml failed to instantiate")
            observer = Qt.createQmlObject("import \"../package/contents/ui/imports/galacticchaos\"; WorldServiceClient {}",
                                          test)
        }
    }

    function serviceSpeed() {
        observer.refreshSpeed()
        return observer.speed
    }

    function test_sliderMapping() {
        init()
        compare(page.minimumSpeed, 0.25)
        compare(page.maximumSpeed, 60)
        fuzzyCompare(page.speedFromPosition(0), 0.25, 0.001)
        fuzzyCompare(page.speedFromPosition(100), 60, 0.001)
        // 1x sits a little under the middle of the logarithmic range.
        verify(page.positionFromSpeed(1) > 25 && page.positionFromSpeed(1) < 40)
        // Clamping is enforced on both ends.
        compare(page.clampSpeed(1000), 60)
        compare(page.clampSpeed(0.001), 0.25)
    }

    function test_speedReachesService() {
        init()
        page.cfg_speed = 4
        tryVerify(function() { return Math.abs(serviceSpeed() - 4) < 0.01 }, 5000,
                  "service never reported 4x")
        page.cfg_speed = 0.5
        tryVerify(function() { return Math.abs(serviceSpeed() - 0.5) < 0.01 }, 5000,
                  "service never reported 0.5x")
    }

    // QtTest runs test functions in alphabetical order, so the value the
    // harness measures afterwards is set here, in the guaranteed-last hook.
    function cleanupTestCase() {
        init()
        page.cfg_speed = 20
        tryVerify(function() { return Math.abs(serviceSpeed() - 20) < 0.01 }, 5000,
                  "service never reported 20x")
        console.log("SETTINGS left the service at " + serviceSpeed()
                    + "x for the harness pace measurement")
    }
}
