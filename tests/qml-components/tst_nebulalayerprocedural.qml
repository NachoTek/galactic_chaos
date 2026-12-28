import QtQuick
import QtTest
import "../../package/contents/ui/components"

// Procedural Nebula rendering through the shared NebulaLayer: the full-width
// seed selects a cached image-provider texture, quality 1 keeps the same
// opacity/scale texture path, and Supernova remnants keep their own renderer.
TestCase {
    name: "NebulaLayerProcedural"
    when: windowShown

    NebulaLayer {
        id: layer
        width: 400
        height: 300
    }
    NebulaLayer {
        id: leftView
        width: 400
        height: 300
    }
    NebulaLayer {
        id: rightView
        width: 400
        height: 300
        viewX: 400
    }

    function seededNebula() {
        return {
            id: "7", kind: "nebula", x: 200, y: 150, radius: 60,
            brightness: 0.8, r: 0.55, g: 0.45, b: 0.85, textured: true,
            nebulaType: 2, nebulaSeed: "18446744073709551615",
            nebulaRotation: 0.3
        }
    }

    function remnant() {
        return {
            id: "8", kind: "supernova-remnant", x: 90, y: 80, radius: 30,
            brightness: 0.5, r: 1.0, g: 0.55, b: 0.4, textured: true
        }
    }

    function test_01_seeded_nebula_loads_and_reuses_procedural_texture() {
        layer.qualityLevel = 0
        layer.objects = [seededNebula(), remnant()]
        compare(layer.drawnCount, 2)
        compare(layer.cloudTextures.length, 1)
        verify(layer.cloudTextures[0].indexOf("18446744073709551615") >= 0)
        layer.refresh()
        tryVerify(function() {
            return layer.textureCanvas.isImageLoaded(layer.cloudTextures[0])
        }, 3000, "procedural texture loaded from the image provider")
        layer.refresh()
        tryVerify(function() {
            return layer.texturedDrawCount === 1 && layer.gradientCount >= 1
        }, 3000, "one procedural texture plus one non-nebula cloud")
    }

    function test_02_quality_one_keeps_texture_scale_and_opacity() {
        layer.qualityLevel = 1
        layer.objects = [seededNebula()]
        layer.refresh()
        tryVerify(function() {
            return layer.texturedDrawCount === 1 && layer.gradientCount === 0
        }, 3000, "quality 1 draws the seeded Nebula texture")
        verify(layer.usesGradients)
    }

    function test_03_zero_opacity_skips_unopened_nebula() {
        layer.qualityLevel = 0
        var waiting = seededNebula()
        waiting.brightness = 0.0
        layer.objects = [waiting]
        layer.refresh()
        // paintContent skips brightness <= 0, so no texture or glow is drawn.
        var c = recordingContext()
        layer.paintContent(c, 400, 300)
        compare(c.draws, 0)
        compare(c.gradients, 0)
    }

    function test_04_supernova_remnant_keeps_its_own_renderer() {
        layer.qualityLevel = 0
        layer.objects = [remnant()]
        compare(layer.cloudTextures.length, 0)
        layer.refresh()
        tryVerify(function() {
            return layer.gradientCount > 0 && layer.texturedDrawCount === 0
        }, 3000, "Supernova remnant uses filaments, not a Nebula texture")
    }

    function test_05_seam_views_keep_same_opacity_and_scale() {
        var seam = seededNebula()
        seam.x = 400
        seam.y = 150
        seam.radius = 60
        seam.brightness = 0.65
        leftView.qualityLevel = 0
        rightView.qualityLevel = 0
        leftView.objects = [seam]
        rightView.objects = [seam]
        compare(leftView.drawnCount, 1)
        compare(rightView.drawnCount, 1)
        leftView.refresh()
        rightView.refresh()
        tryVerify(function() {
            return leftView.textureCanvas.isImageLoaded(leftView.cloudTextures[0])
                && rightView.textureCanvas.isImageLoaded(rightView.cloudTextures[0])
        }, 3000, "both seam Views load the same cached texture")
        leftView.refresh()
        rightView.refresh()
        var cl = recordingContext()
        var cr = recordingContext()
        leftView.paintContent(cl, 400, 300)
        rightView.paintContent(cr, 400, 300)
        compare(cl.draws, 1)
        compare(cr.draws, 1)
        compare(cl.lastAlpha, cr.lastAlpha)
        compare(cl.lastWidth, cr.lastWidth)
        compare(cl.lastHeight, cr.lastHeight)
        fuzzyCompare(cl.lastCentre.x, 400, 1e-6)
        fuzzyCompare(cr.lastCentre.x, 0, 1e-6)
    }

    function test_06_releases_previous_cycle_texture_and_can_replay_it() {
        layer.objects = [seededNebula()]
        var url = layer.cloudTextures[0]
        tryVerify(function() { return layer.textureCanvas.isImageLoaded(url) })

        layer.objects = []
        verify(!layer.textureCanvas.isImageLoaded(url))

        layer.objects = [seededNebula()]
        tryVerify(function() { return layer.textureCanvas.isImageLoaded(url) })
    }

    function test_07_seeded_nebula_waits_for_texture_without_glow_pop() {
        var fresh = seededNebula()
        fresh.id = "9"
        fresh.nebulaSeed = "12345678901234567890"
        layer.qualityLevel = 0
        layer.objects = [fresh]
        var url = layer.cloudTextures[0]
        verify(!layer.textureCanvas.isImageLoaded(url))

        // Before the async texture arrives, draw nothing: no placeholder glow
        // that would pop into the procedural texture on load.
        var c = recordingContext()
        layer.paintContent(c, 400, 300)
        compare(c.draws, 0)
        compare(c.gradients, 0)
        compare(layer.texturedDrawCount, 0)

        tryVerify(function() {
            return layer.textureCanvas.isImageLoaded(url)
        }, 3000, "procedural texture loads asynchronously")
        var loaded = recordingContext()
        layer.paintContent(loaded, 400, 300)
        compare(loaded.draws, 1)
        compare(loaded.gradients, 0)
        fuzzyCompare(loaded.lastAlpha, 0.8 * 0.92, 1e-6)

        // Tiny opening opacity must not be floored to a visible step.
        fresh.brightness = 0.0005
        layer.objects = [fresh]
        var tiny = recordingContext()
        layer.paintContent(tiny, 400, 300)
        compare(tiny.draws, 1)
        verify(tiny.lastAlpha > 0.0)
        verify(tiny.lastAlpha < 0.001)
    }

    function test_08_procedural_texture_draws_native_size_under_scale_transform() {
        layer.qualityLevel = 0
        var cloud = seededNebula()
        layer.objects = [cloud]
        var url = layer.cloudTextures[0]
        tryVerify(function() { return layer.textureCanvas.isImageLoaded(url) })
        layer.refresh()
        var c = recordingContext()
        layer.paintContent(c, 400, 300)
        compare(c.draws, 1)
        // Qt's Context2D drawImage pre-scales a destination rectangle with
        // nearest-neighbour before QPainter filtering sees it. The procedural
        // texture is therefore drawn at native size under a Canvas transform.
        compare(c.lastImageWidth, layer.proceduralTextureSize)
        compare(c.lastImageHeight, layer.proceduralTextureSize)
        var expectedDiameter = cloud.radius * layer.spread * 2
        fuzzyCompare(c.lastScaleX, expectedDiameter / layer.proceduralTextureSize, 1e-9)
        fuzzyCompare(c.lastScaleY, expectedDiameter / layer.proceduralTextureSize, 1e-9)
        fuzzyCompare(c.lastWidth, expectedDiameter, 1e-6)
        fuzzyCompare(c.lastHeight, expectedDiameter, 1e-6)
        fuzzyCompare(c.lastCentre.x, 200, 1e-6)
        fuzzyCompare(c.lastCentre.y, 150, 1e-6)
        verify(layer.textureCanvas.smooth)
    }

    function recordingContext() {
        var c = {
            draws: 0, gradients: 0, tx: 0, ty: 0, scaleX: 1, scaleY: 1,
            globalCompositeOperation: "", globalAlpha: 1,
            fillStyle: "",
            lastAlpha: 0, lastWidth: 0, lastHeight: 0,
            lastImageWidth: 0, lastImageHeight: 0,
            lastScaleX: 1, lastScaleY: 1,
            lastCentre: { x: 0, y: 0 },
            _stack: [],
            save: function() {
                c._stack.push({ tx: c.tx, ty: c.ty,
                                scaleX: c.scaleX, scaleY: c.scaleY })
            },
            restore: function() {
                var saved = c._stack.pop()
                if (saved) {
                    c.tx = saved.tx; c.ty = saved.ty
                    c.scaleX = saved.scaleX; c.scaleY = saved.scaleY
                }
            },
            translate: function(x, y) {
                c.tx += x * c.scaleX
                c.ty += y * c.scaleY
            },
            rotate: function() {},
            scale: function(sx, sy) {
                c.scaleX *= sx
                c.scaleY *= sy
            },
            beginPath: function() {}, arc: function() {}, fill: function() {},
            fillRect: function() {},
            createRadialGradient: function() {
                c.gradients++
                return { addColorStop: function() {} }
            },
            drawImage: function(url, dx, dy, dw, dh) {
                c.draws++
                c.lastAlpha = c.globalAlpha
                c.lastImageWidth = dw
                c.lastImageHeight = dh
                c.lastScaleX = c.scaleX
                c.lastScaleY = c.scaleY
                c.lastWidth = dw * c.scaleX
                c.lastHeight = dh * c.scaleY
                c.lastCentre = {
                    x: c.tx + (dx + dw / 2) * c.scaleX,
                    y: c.ty + (dy + dh / 2) * c.scaleY
                }
            }
        }
        return c
    }
}
