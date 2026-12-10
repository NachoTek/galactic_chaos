import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "fixtures.js" as Fx

// Ticket #15 composition smoke test: stack every layer exactly as the
// integrator will and prove each Canvas paint path actually executes (the
// `painted`/`paintCount` seam) and that the kind families do not overlap.
//
// Note: pixel inspection is deliberately not used. The offscreen Qt platform
// does not back item grabs with real raster content (grabImage returns a white
// image), so a pixel assertion here would pass regardless of output. Real
// visual verification belongs to the nested wayland lane
// (docs/render-performance.md).
TestCase {
    name: "RenderComposition"
    when: windowShown

    Item {
        id: scene
        width: 320
        height: 240

        BackgroundLayer { id: bg; anchors.fill: parent; qualityLevel: 0 }
        NebulaLayer {
            id: nebula; anchors.fill: parent; qualityLevel: 0
            objects: [ Fx.nebula(10, 160, 120, 60, 0.8),
                       Fx.remnant(11, 60, 180, 40, 0.5) ]
        }
        CentralMassLayer {
            id: masses; anchors.fill: parent; qualityLevel: 0
            objects: [ Fx.central(20, 120, 100, 3.0),
                       Fx.blackHole(21, 240, 80, 4.0) ]
        }
        StarLayer {
            id: stars; anchors.fill: parent; qualityLevel: 0
            objects: Fx.stars()
        }
    }

    function test_01_counts_split_by_family() {
        compare(nebula.drawnCount, 2)
        compare(masses.drawnCount, 2)
        compare(stars.drawnCount, 4)
    }

    function test_02_every_layer_paints() {
        bg.refresh(); nebula.refresh(); masses.refresh(); stars.refresh()
        tryVerify(function () {
            return bg.paintCount >= 1 && nebula.paintCount >= 1
                && masses.paintCount >= 1 && stars.paintCount >= 1
        }, 3000, "all four Canvas paint paths executed")
    }

    function test_03_quality_applies_to_all_layers() {
        var level = 1
        bg.qualityLevel = level
        nebula.qualityLevel = level
        masses.qualityLevel = level
        stars.qualityLevel = level
        compare(stars.glowPasses, 1)
        verify(nebula.usesGradients)
        verify(!masses.outerSkirt)
        verify(bg.usesVignette)
        // Restore.
        level = 0
        bg.qualityLevel = level
        nebula.qualityLevel = level
        masses.qualityLevel = level
        stars.qualityLevel = level
    }
}
