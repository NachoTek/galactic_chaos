import QtQuick
import QtTest
import org.nachotek.galacticchaos 1.0

// Drives the real settings page (package/contents/ui/configGeneral.qml) inside
// the nested session and asserts that it pushes the multiplier to the
// running WorldService over D-Bus. This is the settings half of the #22
// runtime check: the harness measures the resulting pace change separately.
//
// Run as:
//   qmltestrunner -platform wayland runtime/settings-probe.qml
// with QML_IMPORT_PATH pointing at the installed/built QML module.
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
            observer = Qt.createQmlObject("import org.nachotek.galacticchaos 1.0; WorldServiceClient {}",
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
