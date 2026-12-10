import QtQuick
import QtTest

// Reports every output the compositor exposes to this process: name, logical
// size, device pixel ratio and logical origin. Run inside the nested session
// with
//   qmltestrunner -platform wayland runtime/output-probe.qml
// The names are what org.kde.PlasmaShell.grabContainmentImage expects, the DPR
// is what Qt Quick rasterizes the wallpaper Canvas at, and the origins form the
// provisional per-view topology the harness feeds to the WorldService.
TestCase {
    name: "OutputProbe"

    function test_report() {
        var screens = Qt.application.screens
        console.log("PROBE count=" + screens.length)
        for (var i = 0; i < screens.length; i++) {
            var s = screens[i]
            console.log("PROBE screen=" + s.name
                        + " logical=" + s.width + "x" + s.height
                        + " dpr=" + s.devicePixelRatio
                        + " origin=" + s.virtualX + "," + s.virtualY)
        }
        verify(screens.length > 0)
        verify(screens[0].width > 0)
        verify(screens[0].devicePixelRatio > 0)
    }
}
