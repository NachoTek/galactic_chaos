import QtQuick
import QtTest

TestCase {
    name: "ViewerArrangement"
    when: windowShown

    property var win
    property var canvas
    property var content

    SignalSpy { id: nativeSubmissions; signalName: "frameSubmitted" }
    SignalSpy { id: framePaints; signalName: "framePainted" }
    SignalSpy { id: worldGenerations; signalName: "statusChanged" }

    function init() {
        verify(viewerWorld.setOutputs([square("V1", 0)]))
        var component = Qt.createComponent("../../runtime/viewer/viewer.qml")
        compare(component.status, Component.Ready, component.errorString())
        win = createTemporaryObject(component, null)
        verify(win !== null)
        canvas = findChild(win.contentItem, "arrangementCanvas")
        verify(canvas !== null)
        content = findChild(canvas, "arrangementContent")
        verify(content !== null)
        verify(win.world.ready)
        tryVerify(function() { return isFitted(1000, 1000) })
    }

    function square(id, x) {
        return { id: id, x: x, y: 0, width: 1000, height: 1000, dpr: 1 }
    }

    function isFitted(width, height) {
        return win.autoFit &&
            Math.abs(Math.min((canvas.width - 80) / width,
                              (canvas.height - 80) / height) - win.zoom) < 0.00001
    }

    function tiles() {
        const children = content.children
        const result = []
        for (let i = 0; i < children.length; ++i) {
            const child = children[i]
            if (child.objectName === "outputTile")
                result.push(child)
        }
        return result
    }

    function verifySameTiles(expected) {
        var actual = tiles()
        compare(actual.length, expected.length)
        for (var i = 0; i < actual.length; ++i)
            verify(actual[i] === expected[i], "tile identity at position " + i)
    }

    function renderer(tile) {
        var item = findChild(tile, "composedRenderer")
        verify(item !== null)
        return item
    }

    function compareCamera(zoom, panX, panY) {
        compare(win.zoom, zoom)
        compare(win.panX, panX)
        compare(win.panY, panY)
        verify(!win.autoFit)
    }

    function test_fit_after_first_output_returns() {
        win.applyZoom(0.5, 100, 100)
        verify(!win.autoFit)
        verify(viewerWorld.removeOutput("V1"))
        compare(win.outputs.length, 0)
        var added = viewerWorld.addOutput()
        compare(added.id, "V1")
        compare(added.x, 120)
        compare(win.outputs.length, 1)
        verify(isFitted(1920, 1080))
        fuzzyCompare(win.panX, (canvas.width - 1920 * win.zoom) / 2 - 120 * win.zoom, 0.00001)
        fuzzyCompare(win.panY, (canvas.height - 1080 * win.zoom) / 2, 0.00001)
    }

    function test_explicit_fit_reenables_fit_on_window_resize() {
        win.applyZoom(0.5, 100, 100)
        var [zoom, panX, panY] = [win.zoom, win.panX, win.panY]
        win.height = 700
        tryCompare(canvas, "height", 700)
        compareCamera(zoom, panX, panY)

        win.fitAll()
        verify(isFitted(1000, 1000))
        win.height = 750
        tryVerify(function() { return canvas.height === 750 && isFitted(1000, 1000) })
    }

    function test_gestures_keep_tiles_renderers_and_camera() {
        verify(viewerWorld.setOutputs([square("V1", 0), square("V2", 1200)]))
        var [first, second] = tiles()
        var firstRenderer = renderer(first)
        var secondRenderer = renderer(second)
        win.applyZoom(0.9, 100, 100)
        var [zoom, panX, panY] = [win.zoom, win.panX, win.panY]
        var grab = first.mapToItem(canvas, 300, 350)

        mousePress(canvas, grab.x, grab.y, Qt.LeftButton)
        mouseMove(canvas, grab.x + Math.round(zoom * 600), grab.y)
        verify(first.dragging)
        verify(Math.abs(first.x - 600) <= 2)
        compare(second.x, 1200)
        compareCamera(zoom, panX, panY)
        keyClick(Qt.Key_Escape)
        mouseRelease(canvas, grab.x + Math.round(zoom * 600), grab.y, Qt.LeftButton)
        compare(first.x, 0)
        verify(!first.dragging)
        compareCamera(zoom, panX, panY)

        mousePress(canvas, grab.x, grab.y, Qt.LeftButton)
        mouseMove(canvas, grab.x + Math.round(zoom * 190), grab.y)
        compare(first.x, 200)
        compareCamera(zoom, panX, panY)
        mouseRelease(canvas, grab.x + Math.round(zoom * 190), grab.y, Qt.LeftButton)
        compare(first.x, 200)
        compare(second.x, 1200)
        verify(!first.dragging)
        compareCamera(zoom, panX, panY)
        verifySameTiles([first, second])
        verify(renderer(first) === firstRenderer)
        verify(renderer(second) === secondRenderer)
    }

    function test_live_drag_tracks_each_pointer_sample_at_half_scale() {
        var tile = tiles()[0]
        win.applyZoom(0.5 / win.zoom, 100, 100)
        var grab = tile.mapToItem(canvas, 300, 350)

        mousePress(canvas, grab.x, grab.y, Qt.LeftButton)
        mouseMove(canvas, grab.x + 20, grab.y + 10)
        verify(tile.dragging)
        compare([tile.x, tile.y], [40, 20])
        mouseMove(canvas, grab.x + 30, grab.y + 25)
        compare([tile.x, tile.y], [60, 50])
        mouseMove(canvas, grab.x + 50, grab.y + 15)
        compare([tile.x, tile.y], [100, 30])
        mouseRelease(canvas, grab.x + 50, grab.y + 15, Qt.LeftButton)

        verify(!tile.dragging)
        compare([win.outputs[0].x, win.outputs[0].y], [100, 30])
    }

    function test_drag_holds_rendered_output_until_geometry_settles_data() {
        return [{ tag: "cancel", cancel: true, settledX: 0 },
                { tag: "drop", cancel: false, settledX: 200 }]
    }

    function saveItemImage(item, name) {
        const path = viewerCapture.directory + "/" + name + ".png"
        let saved = false
        verify(item.grabToImage(result => { saved = result.saveToFile(path) }))
        tryVerify(() => saved, 3000, "saved " + name)
        return path
    }

    function test_drag_holds_rendered_output_until_geometry_settles(data) {
        if (viewerWorld.frame.starPoints === undefined)
            skip("The dense Arrangement graphics test runs under Xvfb/OpenGL")

        viewerWorld.pause()
        worldGenerations.target = viewerWorld
        worldGenerations.clear()
        verify(viewerWorld.setOutputs([square("V1", 0), square("V2", 1200)]))
        verify(viewerWorld.setSeedFromText("8"))
        tryCompare(worldGenerations, "count", 1)
        for (let i = 0; i < 90; ++i)
            verify(viewerWorld.stepOnce())

        const tile = tiles()[0]
        const output = findChild(tile, "worldView")
        tile.qualityPin = 0
        framePaints.target = output
        framePaints.clear()
        const heldTick = viewerWorld.frame.tick
        tryVerify(() => framePaints.signalArguments.some(args => args[0].frame.tick === heldTick))
        const nativeField = findChild(output, "denseStarField")
        verify(nativeField !== null && viewerWorld.frame.starPoints.byteLength > 0)
        verify(viewerWorld.frame.canvasObjects.length > 0)
        nativeSubmissions.target = nativeField
        verify(nativeSubmissions.valid)
        verify(nativeField.hasStarPointsFrom(viewerWorld))
        nativeSubmissions.clear()
        nativeField.clearSubmittedHistory()
        const field = findChild(output, "deepField")
        verify(field !== null)
        const background = field.parent
        tryVerify(() => background.painted)
        worldGenerations.clear()
        win.applyZoom(0.5 / win.zoom, 100, 100)
        const grab = tile.mapToItem(canvas, 300, 350)
        mousePress(canvas, grab.x, grab.y, Qt.LeftButton)
        verify(tile.dragging)
        const heldImage = saveItemImage(output, data.tag + "-held")
        const heldStars = saveItemImage(nativeField, data.tag + "-held-stars")
        const objectRequests = output.repaintCount
        const backgroundRequests = output.backgroundRepaintCount
        const backgroundPaints = background.paintCount
        framePaints.clear()

        viewerWorld.resume()
        const previews = [120, 300, 600]
        for (const x of previews) {
            mouseMove(canvas, grab.x + x / 2, grab.y)
            compare(tile.x, x)
            const previousTick = viewerWorld.frame.tick
            tryVerify(() => viewerWorld.frame.tick > previousTick, 3000, "published a changed complete Frame")
        }
        tile.qualityPin = 2
        compare(output.activeQuality, 2)
        wait(320)
        const previewImage = saveItemImage(output, data.tag + "-preview")
        const previewStars = saveItemImage(nativeField, data.tag + "-preview-stars")
        compare(worldGenerations.count, 0)
        compare(framePaints.count, 0)
        compare(nativeSubmissions.count, 0)
        compare(output.repaintCount, objectRequests)
        compare(output.backgroundRepaintCount, backgroundRequests)
        compare(background.paintCount, backgroundPaints)
        compare(viewerTest.differingPixels(heldStars, previewStars, 0, 0, 1000, 1000), 0,
                "native Stars hold their pixels while moving")
        compare(viewerTest.differingPixels(heldImage, previewImage, 0, 0, 1000, 1000), 0,
                "the composed tile holds its pixels while moving")

        viewerWorld.pause()
        const latestTick = viewerWorld.frame.tick
        nativeField.rememberStarPointsFrom(viewerWorld)
        verify(!nativeField.hasStarPointsFrom(viewerWorld),
               "the held and latest native payloads differ")
        verify(latestTick > heldTick)
        if (data.cancel) {
            mouseClick(canvas, grab.x + 300, grab.y, Qt.RightButton)
            verify(!tile.dragging)
            compare(tile.x, 0)
        }
        mouseRelease(canvas, grab.x + 300, grab.y, Qt.LeftButton)
        verify(!tile.dragging)
        compare(tile.x, data.settledX)
        // Drop only schedules the 250 ms regeneration debounce. Assert the
        // catch-up commit and first paint before slow image grabs can let the
        // debounce fire and publish a new Frame on a slow software renderer.
        compare(worldGenerations.count, 0)
        compare(viewerWorld.frame.tick, latestTick)
        tryVerify(() => nativeSubmissions.count >= 1, 3000,
                  "submitted native frame after release")
        compare(nativeSubmissions.count, 1)
        const [x, y, zoom, width, height] = nativeSubmissions.signalArguments[0]
        compare([x, y, zoom, width, height], [data.settledX, 0, 1, 1000, 1000])
        verify(nativeField.submittedStarPointsMatchRemembered(0),
               "submitted the newest native payload")
        compare(output.repaintCount, objectRequests + 1)
        compare(output.backgroundRepaintCount, backgroundRequests + 1)
        tryVerify(() => framePaints.count >= 1, 3000, "painted catch-up frame")
        const [paint, quality] = framePaints.signalArguments[0]
        compare(paint.frame.tick, latestTick)
        compare(paint.projection, { x: data.settledX, y: 0, width: 1000, height: 1000, zoom: 1 })
        compare(quality, 2)
        tryCompare(background, "paintCount", backgroundPaints + 1)
        const releasedStars = saveItemImage(nativeField, data.tag + "-released-stars")
        verify(viewerTest.differingPixels(heldStars, releasedStars, 0, 0, 1000, 1000) > 0,
               "native Stars catch up after release")
        console.log(data.tag, "previews", previews, "held tick", heldTick, "painted tick",
                    paint.frame.tick, "settled x", paint.projection.x, "quality", quality,
                    "native submissions", nativeSubmissions.count, "newest payload matched")

        if (data.cancel) {
            viewerWorld.resume()
            tryVerify(() => viewerWorld.tick > latestTick)
            wait(320)
            compare(worldGenerations.count, 0)
        } else {
            tryCompare(worldGenerations, "count", 1)
            compare(viewerWorld.tick, 0)
        }
    }

    function test_middle_drag_over_tile_tracks_each_pointer_sample() {
        var tile = tiles()[0]
        win.applyZoom(0.5 / win.zoom, 100, 100)
        var [panX, panY] = [win.panX, win.panY]
        var grab = tile.mapToItem(canvas, 300, 350)

        mousePress(canvas, grab.x, grab.y, Qt.MiddleButton)
        mouseMove(canvas, grab.x + 20, grab.y + 10)
        fuzzyCompare(win.panX, panX + 20, 0.00001)
        fuzzyCompare(win.panY, panY + 10, 0.00001)
        mouseMove(canvas, grab.x + 30, grab.y + 25)
        fuzzyCompare(win.panX, panX + 30, 0.00001)
        fuzzyCompare(win.panY, panY + 25, 0.00001)
        mouseRelease(canvas, grab.x + 30, grab.y + 25, Qt.MiddleButton)

        verify(!tile.dragging)
        compare([tile.x, tile.y], [0, 0])
    }

    function test_reorder_preserves_survivors_and_new_ids_append() {
        verify(viewerWorld.setOutputs([square("V1", 0), square("V2", 1200)]))
        var [first, second] = tiles()
        var firstRenderer = renderer(first)
        var secondRenderer = renderer(second)
        win.applyZoom(0.9, 100, 100)
        var [zoom, panX, panY] = [win.zoom, win.panX, win.panY]

        verify(viewerWorld.setOutputs([square("V2", 1200), square("V1", 0)]))
        compare(win.outputs.map(row => row.id), ["V2", "V1"])
        verifySameTiles([first, second])
        verify(renderer(first) === firstRenderer)
        verify(renderer(second) === secondRenderer)
        compareCamera(zoom, panX, panY)

        verify(viewerWorld.setOutputs([square("V3", -1200), square("V2", 1200)]))
        compare(win.outputs.map(row => row.id), ["V3", "V2"])
        compare(tiles().map(tile => tile.outputId), ["V2", "V3"])
        verify(tiles()[0] === second)
        verify(renderer(second) === secondRenderer)
        compareCamera(zoom, panX, panY)

        // A blank authored ID is repaired to V1. Its old tile was removed.
        verify(viewerWorld.setOutputs([square("", 0), square("V4", 2400),
                                       square("V2", 1200), square("V3", -1200)]))
        compare(win.outputs.map(row => row.id), ["V1", "V4", "V2", "V3"])
        var survivingTiles = tiles()
        compare(survivingTiles.map(tile => tile.outputId), ["V2", "V3", "V1", "V4"])
        verify(survivingTiles[0] === second)
        verify(survivingTiles[2] !== first)
        verify(renderer(survivingTiles[2]) !== firstRenderer)
        verify(isFitted(4600, 1000))
    }

    function test_resize_orientation_and_dpr_keep_camera_and_renderer() {
        var tile = tiles()[0]
        var originalRenderer = renderer(tile)
        win.applyZoom(0.7, 100, 100)
        var [zoom, panX, panY] = [win.zoom, win.panX, win.panY]

        var resized = viewerWorld.resizeOutput("V1", 800, 600, 1)
        compare(resized.width, 800)
        compare(tile.width, 800)
        compare(tile.height, 600)
        compareCamera(zoom, panX, panY)

        var portrait = viewerWorld.toggleOrientation("V1")
        compare(portrait.width, 600)
        compare(tile.width, 600)
        compare(tile.height, 800)
        compareCamera(zoom, panX, panY)

        var dpr = viewerWorld.resizeOutput("V1", 600, 800, 2)
        compare(dpr.dpr, 2)
        compare(tile.outputDpr, 2)
        verify(tiles()[0] === tile)
        verify(renderer(tile) === originalRenderer)
        compareCamera(zoom, panX, panY)
    }

    function test_same_count_preset_and_layout_load_fit() {
        verify(viewerWorld.setOutputs([square("V1", 0), square("V2", 1200)]))
        var originalTiles = tiles()
        var originalRenderers = originalTiles.map(tile => renderer(tile))
        var path = viewerWorld.saveLayout("arrangement-test")
        verify(path !== "")
        win.applyZoom(0.5, 100, 100)

        win.applyPreset("2up")
        verify(isFitted(3840, 1080))
        verifySameTiles(originalTiles)
        for (let i = 0; i < originalTiles.length; ++i)
            verify(renderer(originalTiles[i]) === originalRenderers[i], "renderer after preset")
        compare(originalTiles[0].width, 1920)
        compare(originalTiles[1].x, 1920)
        win.applyZoom(0.5, 100, 100)

        compare(viewerWorld.loadLayout(path), "")
        verify(isFitted(2200, 1000))
        verifySameTiles(originalTiles)
        for (let i = 0; i < originalTiles.length; ++i)
            verify(renderer(originalTiles[i]) === originalRenderers[i], "renderer after layout load")
        compare(originalTiles[0].width, 1000)
        compare(originalTiles[1].x, 1200)
        win.applyZoom(0.5, 100, 100)
        var [zoom, panX, panY] = [win.zoom, win.panX, win.panY]

        verify(viewerWorld.loadLayout(path + ".missing") !== "")
        compareCamera(zoom, panX, panY)
        verifySameTiles(originalTiles)
    }
}
