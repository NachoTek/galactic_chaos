"""Shared evidence inventory for the staged full outcome audit."""

import re
import struct
import zlib


NESTED_FILES = (
    "summary.txt", "views.txt", "topology.json", "real-seam.log", "real-seam-pixels.log",
    "pace/meta.json", "pace/windows.tsv", "pace/monitor.jsonl",
)
PACE_LOGS = ("pace/service.log", "pace/settings-probe.log")
VIEW_NAME = re.compile(r"[A-Za-z0-9_.-]+")

VISUAL_TESTS = frozenset("""
installed-visual-smoke render-backgroundlayer render-composition render-composedrenderer
render-nebula-texture render-nebula-procedural render-worldview render-worldview-pixels
worldservice-dense-frame-parity worldservice-seam
""".split())
NATIVE_TESTS = VISUAL_TESTS | frozenset("""
appstreamtest world-coordinate render-starlayer render-nebulalayer render-centralmasslayer
render-framemeter render-mainload render-viewerload viewer-single-window
viewer-startup-chooser viewer-single-window-playback viewer-single-window-capture
viewer-single-window-seek viewer-single-window-seek-ui viewer-single-window-events
viewer-single-window-counters viewer-single-window-counters-overlay
viewer-single-window-timeline-ui viewer-deformation-replay
viewer-object-inspector viewer-single-window-inspector
viewer-arrangement-behavior viewer-arrangement-integration
viewer-arrangement-ui viewer-arrangement-drag-render worldservice-clients-cpp
qmlbridge-topology qmlbridge-screentopology worldservice-qml-bridge worldservice-benchmark
worldservice-benchmark-3600 worldservice-speed worldservice-resume worldservice-lifecycle
worldservice-debris-transport worldservice-deformation-transport
worldservice-viewer-parity worldservice-topology-defer worldservice-activation
worldservice-lifecycle-live worldservice-owner-rejection runtime-harness-selftest
core-walking-skeleton core-world-sizing core-galaxy-swarm core-galaxy-anchors
core-dust-cycle core-nebula-appearance core-dust-endgame core-dust-pacing
core-stellar-mergers core-supernovae core-black-holes core-event-horizon
core-horizon-matter core-tidal-stripping core-tidal-survey core-tidal-deformation
core-black-hole-growth core-galaxy-collisions core-central-mass-collapse
core-black-hole-coalescence core-speed-control core-cycle-phases core-cycle-restart
""".split())


def complete_capture(data):
    """Check the full Qt capture stream, including the compressed scanlines."""
    if not data.startswith(b"\x89PNG\r\n\x1a\n"):
        return False
    compressed = bytearray()
    offset = 8
    stride = 0
    while offset + 12 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, offset)
        end = offset + 8 + size
        if end + 4 > len(data):
            return False
        payload = data[offset + 8:end]
        if zlib.crc32(data[offset + 4:end]) != struct.unpack_from(">I", data, end)[0]:
            return False
        if offset == 8:
            if kind != b"IHDR" or size != 13:
                return False
            width, height, depth, color, compression, filters, interlace = struct.unpack(">IIBBBBB", payload)
            if (width, height, depth, compression, filters, interlace) != (1920, 1080, 8, 0, 0, 0):
                return False
            if color not in (2, 6):
                return False
            stride = 1 + width * (3 if color == 2 else 4)
        elif kind == b"IDAT":
            compressed.extend(payload)
        elif kind == b"IEND":
            if size != 0 or end + 4 != len(data) or not compressed:
                return False
            try:
                decoder = zlib.decompressobj()
                pixels = decoder.decompress(compressed, stride * 1080 + 1)
            except zlib.error:
                return False
            return (decoder.eof and not decoder.unused_data and len(pixels) == stride * 1080
                    and all(value <= 4 for value in pixels[::stride]))
        offset = end + 4
    return False
