import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "fixtures.js" as Fx

// WorldView — the one view module both hosts load: the wallpaper root
// (package/contents/ui/main.qml) and the Viewer's Virtual output
// (runtime/viewer/VirtualOutput.qml). Its contract is the repaint
// discipline, which used to be copied into each host:
//
//  - one object repaint per published frame, and none for a tick that
//    changes no object;
//  - the background only when the view's inputs change (size, readiness,
//    view), the objects alone when only the view's offset moves;
//  - nothing before the scene is ready or without a view — never a fallback
//    to the World origin;
//  - deferred repaints are skipped and released with one full repaint;
//  - the projection of World coordinates through the view's offset into the
//    shipped ComposedRenderer, and the placeholder until the scene is ready.
//
// The frame source is a double at the system boundary, behaving as the
// shipped clients do: WorldServiceClient emits tickChanged BEFORE merging a
// delta and objectsChanged once after; ViewerWorld emits objectsChanged once
// per publish.
Item {
    id: host
    width: 700
    height: 480
    readonly property bool sceneReady: true

    QtObject {
        id: frames
        property var objects: []
        property int tick: 0

        // One published frame: the tick advances first, then the objects.
        function publish(list) {
            ++tick
            objects = list
        }
    }

    WorldView {
        id: view
        width: 320
        height: 240
        frameSource: frames
    }

    // Created with its scene already ready, bound from its host as the
    // Viewer's delegates are, and told it has a rectangle in the World.
    WorldView {
        id: eager
        y: 300
        width: 320
        height: 240
        frameSource: frames
        ready: host.sceneReady
        hasView: true
    }

    // Created ready like `eager`, but never told it has a rectangle.
    WorldView {
        id: bare
        x: 360
        y: 300
        width: 320
        height: 240
        frameSource: frames
        ready: host.sceneReady
    }

    TestCase {
        name: "WorldView"
        when: windowShown

        // Every test starts from the same view: not ready, with a view, at
        // the World origin, 320 x 240. The counters are compared as deltas,
        // so their absolute values do not matter.
        function init() {
            view.ready = false
            view.hasView = true
            view.width = 320
            view.height = 240
            view.viewX = 0
            view.viewY = 0
        }

        function test_01_repaints_once_per_published_frame() {
            view.ready = true
            var before = view.repaintCount
            frames.publish(Fx.stars())
            compare(view.repaintCount, before + 1)
        }

        function test_02_a_tick_that_changes_no_object_does_not_repaint() {
            // An empty delta advances the tick only; nothing drawn depends on it.
            view.ready = true
            var before = view.repaintCount
            frames.tick += 1
            compare(view.repaintCount, before)
        }

        function test_03_nothing_is_repainted_before_the_scene_is_ready() {
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            frames.publish(Fx.stars())
            frames.tick += 1
            compare(view.repaintCount, repaints)
            compare(view.backgroundRepaintCount, backgrounds)
        }

        function test_04_nothing_is_repainted_without_a_view() {
            // A host with no matching output must render nothing at all — never
            // a fallback to the World origin.
            view.ready = true
            view.hasView = false
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            frames.publish(Fx.stars())
            view.viewX = 50
            view.width = 640
            compare(view.repaintCount, repaints)
            compare(view.backgroundRepaintCount, backgrounds)
        }

        function test_05_becoming_ready_repaints_the_background_and_the_objects_once() {
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.ready = true
            compare(view.repaintCount, repaints + 1)
            compare(view.backgroundRepaintCount, backgrounds + 1)
        }

        function test_06_a_size_change_repaints_the_background_with_the_objects() {
            view.ready = true
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.width = 640
            compare(view.backgroundRepaintCount, backgrounds + 1)
            compare(view.repaintCount, repaints + 1)
        }

        function test_07_an_offset_change_repaints_the_objects_not_the_background() {
            // The view moved inside the same World: the same objects, projected
            // differently. The background does not depend on the offset.
            view.ready = true
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.viewX = 100
            compare(view.repaintCount, repaints + 1)
            compare(view.backgroundRepaintCount, backgrounds)
        }

        function test_08_gaining_a_view_repaints_the_background_with_the_objects() {
            // The wallpaper root's output arrives after the scene is Ready.
            view.ready = true
            view.hasView = false
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.hasView = true
            compare(view.repaintCount, repaints + 1)
            compare(view.backgroundRepaintCount, backgrounds + 1)
        }

        function test_09_a_deferred_repaint_is_skipped_then_released_once() {
            // The Viewer drags an output: every repaint meanwhile is judder, and
            // the release catches the content up to the final state.
            view.ready = true
            view.deferRepaint = true
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            frames.publish(Fx.stars())
            view.viewX = 40
            compare(view.repaintCount, repaints, "nothing while deferred")
            view.deferRepaint = false
            compare(view.repaintCount, repaints + 1, "one object repaint on release")
            compare(view.backgroundRepaintCount, backgrounds + 1,
                    "one background repaint on release")
        }

        function test_10_the_scene_is_shown_only_when_ready_with_a_view() {
            var scene = findChild(view, "composedRenderer")
            verify(scene !== null, "WorldView hosts the shipped ComposedRenderer")
            verify(!scene.visible, "not before the scene is ready")
            view.hasView = false
            view.ready = true
            verify(!scene.visible, "never a fallback to the World origin")
            view.hasView = true
            verify(scene.visible)
        }

        function test_11_projects_world_coordinates_through_the_view_offset() {
            // A star at World x = 350 (6 px extent) is outside a 320 px view at
            // the World origin, and inside the same view once it sits at x = 40.
            var scene = findChild(view, "composedRenderer")
            view.ready = true
            frames.publish([ Fx.star(1, 350, 100, 1.0, 1.0, 1, 1, 1) ])
            compare(scene.starCount, 0)
            view.viewX = 40
            compare(scene.starCount, 1)
        }

        function test_12_the_placeholder_paints_until_the_scene_is_ready() {
            tryVerify(function () { return view.placeholderPaintCount >= 1 }, 3000,
                     "the placeholder painted while the scene was not ready")
            view.ready = true
            // Let any paint requested before the scene became ready land.
            wait(100)
            var painted = view.placeholderPaintCount
            // Four placeholder intervals: the timer is 33 ms.
            wait(150)
            compare(view.placeholderPaintCount, painted,
                    "the placeholder stopped painting once the scene is ready")
        }

        function test_13_the_quality_pin_reaches_the_renderer() {
            // The wallpaper pins a level for measurement through its root.
            view.qualityPin = 2
            compare(view.activeQuality, 2)
            view.qualityPin = 1
            compare(view.activeQuality, 1)
        }

        function test_14_a_view_created_with_the_scene_ready_repaints_at_once() {
            // The Viewer adds an output while its World is already generated:
            // nothing about the view changes afterwards, so the first repaint
            // must not wait for the next published frame.
            verify(eager.backgroundRepaintCount >= 1, "background painted")
            verify(eager.repaintCount >= 1, "objects painted")
        }

        function test_15_a_view_not_given_a_rectangle_draws_nothing() {
            // "Never the World origin" holds unless the host says the view
            // has a rectangle: a host that forgets draws nothing, not a
            // fallback to the origin.
            var scene = findChild(bare, "composedRenderer")
            verify(scene !== null, "the view hosts the shipped ComposedRenderer")
            verify(!scene.visible)
            compare(bare.backgroundRepaintCount, 0)
            compare(bare.repaintCount, 0)
        }
    }
}
