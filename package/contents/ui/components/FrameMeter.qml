import QtQuick

// FrameMeter — frame-pacing measurement and the quality-fallback knob.
//
// Ticket #16. Watches the render loop with a FrameAnimation, keeps a rolling
// window of frame times, publishes fps / mean / p95, and walks `qualityLevel`
// down when p95 exceeds `degradeP95Ms` for `degradeWindows` consecutive windows
// and back up when p95 stays under `recoverP95Ms` for `recoverWindows`
// consecutive windows. Asymmetric hysteresis is the point: degrade fast, recover
// slowly, so quality does not flap around the threshold.
//
// Measurement seam: `sampleFrame(dtMs)` accepts an explicit frame time. The
// FrameAnimation path calls it with a wall-clock delta; tests call it directly
// with synthetic deltas so hysteresis is deterministic without a real window.
// Precision note: `Date.now()` has millisecond resolution, which is coarse for
// 16 ms frames. docs/render-performance.md records this limitation and the
// C++ `beforeRendering` upgrade path; this component must not be trusted as a
// sub-millisecond profiler.
//
// The integrator connects `qualityLevel` to each layer's own `qualityLevel`.
Item {
    id: meter

    // --- input -------------------------------------------------------------
    property bool running: false
    property bool autoQuality: true
    property int minQuality: 0
    property int maxQuality: 2
    // Frames per statistics window. 30 frames at 60 fps ≈ 500 ms.
    property int windowSamples: 30
    property real degradeP95Ms: 19.0   // ≈ 52 fps
    property real recoverP95Ms: 13.0   // ≈ 77 fps
    property int degradeWindows: 2
    property int recoverWindows: 6

    // --- published ---------------------------------------------------------
    // Current quality level, 0 = full .. maxQuality = cheapest. Writable so a
    // user setting or the integrator can pin it; FrameMeter only changes it
    // while autoQuality is true.
    property int qualityLevel: 0
    readonly property real meanFrameMs: _mean
    property real _mean: 0
    readonly property real p95FrameMs: _p95
    property real _p95: 0
    readonly property real fps: _p95 > 0 ? 1000.0 / _p95 : 0.0
    readonly property real lastFrameMs: _last
    property real _last: 0
    readonly property int sampleCount: _filled
    readonly property int windowsEvaluated: _windows
    property int _windows: 0
    property int _degradeStreak: 0
    property int _recoverStreak: 0

    readonly property string qualityLabel: qualityLevel <= 0 ? "full"
                                        : qualityLevel === 1 ? "balanced"
                                        : qualityLevel === 2 ? "reduced" : "minimal"

    signal qualityChanged(int level)

    // --- internals ---------------------------------------------------------
    property var _samples: []
    property int _index: 0
    property int _filled: 0
    property int _sinceEval: 0
    property real _sum: 0
    property real _lastNow: 0

    Component.onCompleted: reset()
    onWindowSamplesChanged: reset()

    function reset() {
        var n = Math.max(1, windowSamples)
        _samples = new Array(n)
        for (var i = 0; i < n; ++i)
            _samples[i] = 0
        _index = 0
        _filled = 0
        _sinceEval = 0
        _sum = 0
        _mean = 0
        _p95 = 0
        _last = 0
        _degradeStreak = 0
        _recoverStreak = 0
        _windows = 0
        _lastNow = 0
    }

    // Feed one frame duration. Clamped so a stall (window hidden, debugger
    // pause) cannot poison the window or trigger a false degrade.
    function sampleFrame(dtMs) {
        var dt = Number(dtMs)
        if (!isFinite(dt) || dt <= 0)
            return
        dt = Math.min(dt, 1000)
        _last = dt

        var slot = _index
        if (_filled < _samples.length) {
            _samples[slot] = dt
            _sum += dt
            ++_filled
        } else {
            _sum -= _samples[slot] // value being evicted at this slot
            _samples[slot] = dt
            _sum += dt
        }
        _index = (slot + 1) % _samples.length

        ++_sinceEval
        if (_sinceEval >= _samples.length) {
            _sinceEval = 0
            evaluateWindow()
        }
    }

    function evaluateWindow() {
        var n = _filled
        if (n <= 0)
            return
        var copy = _samples.slice(0, n)
        copy.sort(function (a, b) { return a - b })
        // Nearest-rank p95.
        var rank = Math.max(1, Math.ceil(0.95 * n))
        _p95 = copy[rank - 1]
        _mean = _sum / n
        ++_windows

        if (!autoQuality)
            return

        if (_p95 > degradeP95Ms) {
            _recoverStreak = 0
            ++_degradeStreak
            if (_degradeStreak >= degradeWindows) {
                _degradeStreak = 0
                if (qualityLevel < maxQuality)
                    setQuality(qualityLevel + 1)
            }
        } else if (_p95 < recoverP95Ms) {
            _degradeStreak = 0
            ++_recoverStreak
            if (_recoverStreak >= recoverWindows) {
                _recoverStreak = 0
                if (qualityLevel > minQuality)
                    setQuality(qualityLevel - 1)
            }
        } else {
            // Inside the dead band: let both counters decay rather than reset,
            // so brief excursions do not instantly cancel a trend.
            if (_degradeStreak > 0) --_degradeStreak
            if (_recoverStreak > 0) --_recoverStreak
        }
    }

    function setQuality(level) {
        var clamped = Math.max(minQuality, Math.min(maxQuality, level))
        if (clamped === qualityLevel)
            return
        qualityLevel = clamped
        qualityChanged(clamped)
    }

    FrameAnimation {
        running: meter.running
        onTriggered: {
            var now = Date.now()
            if (meter._lastNow > 0)
                meter.sampleFrame(now - meter._lastNow)
            meter._lastNow = now
        }
    }
}
