import QtQuick
import QtTest
import "../../package/contents/ui/components"

// Procedural Nebula and Supernova-remnant rendering through the shared
// NebulaLayer: the full-width seed selects a cached image-provider texture,
// quality 1 keeps the same opacity/scale texture path, and remnants use their
// own seeded diffuse-remnant texture family.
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
        compare(layer.cloudTextures.length, 2)
        verify(layer.cloudTextures[0].indexOf("18446744073709551615") >= 0)
        verify(layer.cloudTextures.some(function(url) {
            return url.indexOf("/remnant/") >= 0
        }))
        layer.refresh()
        tryVerify(function() {
            for (var i = 0; i < layer.cloudTextures.length; ++i) {
                if (!layer.textureCanvas.isImageLoaded(layer.cloudTextures[i]))
                    return false
            }
            return true
        }, 3000, "procedural cloud textures load from the image provider")
        layer.refresh()
        tryVerify(function() {
            return layer.texturedDrawCount === 2 && layer.gradientCount === 0
        }, 3000, "two procedural cloud textures and no placeholder disc")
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

    function test_04_supernova_remnant_uses_its_own_procedural_texture() {
        layer.qualityLevel = 0
        layer.objects = [remnant()]
        compare(layer.cloudTextures.length, 1)
        verify(layer.cloudTextures[0].indexOf("/remnant/") >= 0)
        layer.refresh()
        tryVerify(function() {
            return layer.gradientCount === 0 && layer.texturedDrawCount === 1
        }, 3000, "Supernova remnant uses its seeded diffuse-remnant texture")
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

    function settledRemnant(brightness, id) {
        return {
            id: id || "18", kind: "supernova-remnant", x: 90, y: 80, radius: 18.33,
            brightness: brightness, r: 1.0, g: 0.55, b: 0.4, textured: true,
            ejectaSeed: "41485"
        }
    }

    function waitForRemnantTexture(cloud) {
        layer.objects = [cloud]
        var url = layer.remnantTextureUrl(cloud)
        verify(url.indexOf("/remnant/") >= 0)
        tryVerify(function() { return layer.textureCanvas.isImageLoaded(url) },
                  3000, "remnant texture loaded")
    }

    function maxColourAlpha(colours) {
        var result = 0
        for (var i = 0; i < colours.length; ++i) {
            var value = colours[i]
            if (value === undefined || value === null)
                continue
            var alpha = 1
            if (typeof value === "object" && value.a !== undefined) {
                alpha = Number(value.a)
            } else {
                var text = String(value)
                var match = text.match(/rgba\([^,]+,[^,]+,[^,]+,\s*([0-9.]+)\)/)
                if (match) {
                    alpha = parseFloat(match[1])
                } else if (/^#[0-9a-fA-F]{8}$/.test(text)) {
                    alpha = parseInt(text.slice(1, 3), 16) / 255
                }
            }
            if (isFinite(alpha) && alpha > result)
                result = alpha
        }
        return result
    }

    function test_09_settled_remnant_body_visible_across_quality() {
        // Brightness values from the 30 s remnant at ages 5, 12, 18, 24 and 29.
        const brightnesses = [0.7716, 0.648, 0.352, 0.104, 0.003259]
        const minimumAlpha = [0.25, 0.22, 0.14, 0.08, 0.002]
        waitForRemnantTexture(settledRemnant(0.7716))
        for (var level = 0; level <= 2; ++level) {
            layer.qualityLevel = level
            for (var i = 0; i < brightnesses.length; ++i) {
                layer.objects = [settledRemnant(brightnesses[i])]
                const c = recordingContext()
                layer.paintContent(c, 400, 300)
                compare(c.gradients, 0)
                compare(c.draws, 1)
                compare(c.fills, 0, "no isolated bright discs")
                compare(c.arcRadii.length, 0, "no filled circular chunks")
                verify(c.lastImageWidth === layer.proceduralTextureSize
                       && c.lastImageHeight === layer.proceduralTextureSize)
                const peak = maxColourAlpha(c.colours)
                verify(peak > minimumAlpha[i],
                       "age index " + i + " Q" + level + " peak alpha " + peak)
            }
            // Exact zero brightness paints nothing (smooth terminal fade).
            layer.objects = [settledRemnant(0.0)]
            const terminal = recordingContext()
            layer.paintContent(terminal, 400, 300)
            compare(terminal.gradients, 0)
            compare(terminal.draws, 0)
            compare(terminal.fills, 0)
            compare(terminal.strokes, 0)
        }
    }

    function test_09b_local_ignition_wisps_are_smoky_not_discs() {
        const lit = settledRemnant(0.85, "21")
        lit.litSectors = [0.0, 0.82, 0.0, 0.35, 0.0, 0.0, 0.0, 0.64, 0.0, 0.0, 0.0, 0.0]
        waitForRemnantTexture(lit)
        for (var level = 0; level <= 2; ++level) {
            layer.qualityLevel = level
            layer.objects = [lit]
            const c = recordingContext()
            layer.paintContent(c, 400, 300)
            compare(c.draws, 1)
            verify(c.strokes > 0, "local lit sectors paint smoky wisps at Q" + level)
            compare(c.fills, 0)
            compare(c.arcRadii.length, 0)
        }
    }

    function test_10_settled_remnant_cloud_matches_across_seam() {
        const seam = settledRemnant(0.104, "19")
        seam.x = 400
        seam.y = 150
        leftView.qualityLevel = 0
        rightView.qualityLevel = 0
        leftView.objects = [seam]
        rightView.objects = [seam]
        compare(leftView.drawnCount, 1)
        compare(rightView.drawnCount, 1)
        const url = leftView.remnantTextureUrl(seam)
        tryVerify(function() {
            return leftView.textureCanvas.isImageLoaded(url)
                && rightView.textureCanvas.isImageLoaded(url)
        }, 3000, "both seam Views load the same remnant texture")
        const cl = recordingContext()
        const cr = recordingContext()
        leftView.paintContent(cl, 400, 300)
        rightView.paintContent(cr, 400, 300)
        compare(cl.draws, cr.draws)
        compare(cl.gradients, cr.gradients)
        compare(cl.fills, cr.fills)
        compare(cl.strokes, cr.strokes)
        compare(cl.arcRadii, cr.arcRadii)
        compare(cl.strokeWidths, cr.strokeWidths)
        compare(maxColourAlpha(cl.colours), maxColourAlpha(cr.colours))
        fuzzyCompare(cl.lastScaleX, cr.lastScaleX, 1e-9)
        fuzzyCompare(cl.lastScaleY, cr.lastScaleY, 1e-9)
    }

    function recordingContext() {
        var c = {
            draws: 0, gradients: 0, strokes: 0, fills: 0,
            tx: 0, ty: 0, scaleX: 1, scaleY: 1,
            globalCompositeOperation: "", globalAlpha: 1,
            fillStyle: "", strokeStyle: "", lineWidth: 1,
            colours: [], strokeWidths: [], arcRadii: [],
            lastAlpha: 0, lastWidth: 0, lastHeight: 0,
            lastImageWidth: 0, lastImageHeight: 0,
            lastScaleX: 1, lastScaleY: 1,
            lastCentre: { x: 0, y: 0 },
            _stack: [],
            save: function() {
                c._stack.push({ tx: c.tx, ty: c.ty,
                                scaleX: c.scaleX, scaleY: c.scaleY,
                                globalAlpha: c.globalAlpha })
            },
            restore: function() {
                var saved = c._stack.pop()
                if (saved) {
                    c.tx = saved.tx; c.ty = saved.ty
                    c.scaleX = saved.scaleX; c.scaleY = saved.scaleY
                    c.globalAlpha = saved.globalAlpha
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
            beginPath: function() {},
            moveTo: function() {},
            quadraticCurveTo: function() {},
            arc: function(x, y, radius) {
                c.arcRadii.push(radius)
            },
            fill: function() {
                c.fills++
                c.colours.push(c.fillStyle)
            },
            stroke: function() {
                c.strokes++
                c.colours.push(c.strokeStyle)
                c.strokeWidths.push(c.lineWidth)
            },
            fillRect: function() {},
            createRadialGradient: function() {
                c.gradients++
                return {
                    addColorStop: function(offset, colour) {
                        c.colours.push(colour)
                    }
                }
            },
            drawImage: function(url, dx, dy, dw, dh) {
                c.draws++
                c.lastAlpha = c.globalAlpha
                c.colours.push("rgba(255,255,255," + c.globalAlpha + ")")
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
