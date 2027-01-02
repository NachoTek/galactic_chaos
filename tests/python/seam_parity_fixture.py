"""Build synthetic two-output seam-motion evidence with the real deep-field tiles.

The fixture renders the shipped 2048-pixel deep-field tiles at the absolute wall
times recorded for each capture, draws a compact luminous dense core across the
output seam, and writes the same capture plan, traces and receipts as an
installed Plasma run.  It is used by the seam pixel-verification tests without
starting Plasma, building anything or using a GPU.
"""
from __future__ import annotations

import json
import shutil
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
TILE_DIRECTORY = (
    ROOT / "package" / "contents" / "ui" / "components" / "deep-field"
)
TILE_SIZE = 2048
BACKGROUND = np.array([6.0, 10.0, 18.0], dtype=np.float32)
LAYERS = (
    ("stars", "stars.png", 1.26, -0.48),
    ("distant-galaxies", "distant-galaxies.png", 0.42, 0.16),
)
BASE_TIME_MS = 1_798_845_930_000
TIMINGS = {
    "seam-before": {
        "Virtual-0": (BASE_TIME_MS + 894, BASE_TIME_MS + 1077),
        "Virtual-1": (BASE_TIME_MS + 1541, BASE_TIME_MS + 1673),
    },
    "seam-decorative": {
        "Virtual-0": (BASE_TIME_MS + 5886, BASE_TIME_MS + 6025),
        "Virtual-1": (BASE_TIME_MS + 6131, BASE_TIME_MS + 6261),
    },
    "seam-after": {
        "Virtual-0": (BASE_TIME_MS + 10062, BASE_TIME_MS + 10320),
        "Virtual-1": (BASE_TIME_MS + 10928, BASE_TIME_MS + 11054),
    },
}
VIEWS = [
    {"id": "Virtual-0", "x": 0, "y": 0, "width": 1920, "height": 1080, "dpr": 1},
    {"id": "Virtual-1", "x": 1920, "y": 0, "width": 1920, "height": 1080, "dpr": 1},
]
TILES = None


def _tiles() -> dict:
    global TILES
    if TILES is not None:
        return TILES
    loaded = {}
    for key, filename, _, _ in LAYERS:
        path = TILE_DIRECTORY / filename
        if not path.is_file():
            raise FileNotFoundError(f"missing deep-field tile {path}")
        rgba = np.asarray(Image.open(path).convert("RGBA"))
        alpha = (rgba[:, :, 3:4].astype(np.float32) / 255.0)
        premultiplied = rgba[:, :, :3].astype(np.float32) * alpha
        nonzero = np.argwhere(rgba[:, :, 3] > 0)
        loaded[key] = {
            "premultiplied": premultiplied,
            "alpha": alpha,
            "u": nonzero[:, 1].astype(np.int64),
            "v": nonzero[:, 0].astype(np.int64),
        }
    TILES = loaded
    return loaded


def _phase(speed: float, time_ms: float) -> float:
    return ((float(time_ms) / 1000.0) * speed) % TILE_SIZE


def _bilinear(pixels: np.ndarray, u: np.ndarray, v: np.ndarray) -> np.ndarray:
    size = pixels.shape[0]
    u0 = np.floor(u).astype(np.int64)
    v0 = np.floor(v).astype(np.int64)
    fu = (u - u0).astype(np.float32)
    fv = (v - v0).astype(np.float32)
    if pixels.ndim == 3:
        fu = fu[..., None]
        fv = fv[..., None]
    u0 %= size
    u1 = (u0 + 1) % size
    v0 %= size
    v1 = (v0 + 1) % size
    return (
        pixels[v0, u0] * (1.0 - fu) * (1.0 - fv)
        + pixels[v0, u1] * fu * (1.0 - fv)
        + pixels[v1, u0] * (1.0 - fu) * fv
        + pixels[v1, u1] * fu * fv
    )


def _sample(filename: str, phase_x: float, phase_y: float,
            world_x: np.ndarray, world_y: np.ndarray):
    tile = _tiles()[filename]
    u = np.mod(world_x - phase_x, TILE_SIZE)
    v = np.mod(world_y - phase_y, TILE_SIZE)
    return (
        _bilinear(tile["premultiplied"], u, v),
        _bilinear(tile["alpha"], u, v),
    )


def _render_view(view: dict, phases: dict, body: tuple[float, float],
                 foreground_boxes=()) -> Image.Image:
    width, height = int(view["width"]), int(view["height"])
    view_x, view_y = float(view["x"]), float(view["y"])
    frame = np.empty((height, width, 3), dtype=np.float32)
    frame[:] = BACKGROUND
    candidate = np.zeros((height, width), dtype=bool)
    tiles = _tiles()
    for key, _, _, _ in LAYERS:
        tile = tiles[key]
        phase_x, phase_y = phases[key]
        screen_x = np.mod(tile["u"] + phase_x - view_x, TILE_SIZE)
        screen_y = np.mod(tile["v"] + phase_y - view_y, TILE_SIZE)
        for offset_x in (0, 1):
            for offset_y in (0, 1):
                x = np.floor(screen_x).astype(np.int64) + offset_x
                y = np.floor(screen_y).astype(np.int64) + offset_y
                keep = (x >= 0) & (x < width) & (y >= 0) & (y < height)
                candidate[y[keep], x[keep]] = True
    ys, xs = np.where(candidate)
    world_x = xs.astype(np.float64) + view_x
    world_y = ys.astype(np.float64) + view_y
    samples = {
        key: _sample(key, phases[key][0], phases[key][1], world_x, world_y)
        for key, _, _, _ in LAYERS
    }
    galaxies_pre, galaxies_alpha = samples["distant-galaxies"]
    stars_pre, stars_alpha = samples["stars"]
    out = BACKGROUND * (1.0 - galaxies_alpha) + galaxies_pre
    out = out * (1.0 - stars_alpha) + stars_pre
    frame[ys, xs] = out
    for x0, y0, x1, y1, color in foreground_boxes:
        lx0 = max(0, int(round(x0 - view_x)))
        lx1 = min(width, int(round(x1 - view_x)))
        ly0 = max(0, int(round(y0 - view_y)))
        ly1 = min(height, int(round(y1 - view_y)))
        if lx1 > lx0 and ly1 > ly0:
            frame[ly0:ly1, lx0:lx1] = np.array(color, dtype=np.float32)
    body_x = body[0] - view_x
    body_y = body[1] - view_y
    radius = 5.5
    ix = int(round(body_x))
    iy = int(round(body_y))
    for y in range(iy - 7, iy + 8):
        if not (0 <= y < height):
            continue
        for x in range(ix - 7, ix + 8):
            if not (0 <= x < width):
                continue
            if (x - body_x) ** 2 + (y - body_y) ** 2 <= radius * radius:
                frame[y, x, :] = (240.0, 240.0, 240.0)
    return Image.fromarray(np.clip(np.rint(frame), 0, 255).astype(np.uint8))


def _write_logs(run: Path) -> None:
    (run / "service.log").write_text(
        "worldservice: topology=deferred to first client (SetTopology) "
        "outputs=[] seed=107 publish_hz=5.00 render_hz=36.00 log_ticks=4 "
        "speed=1.00x scene=survey density=1200\n"
        "worldservice: topology configured by first client (2 outputs)\n"
        + "".join(
            f"galacticchaos.pacing.publish: 1 {tick} {tick * 8333} "
            "41472 5 0\n"
            f"galacticchaos.visual.cycle: {tick} 0 {tick / 120:.6f}\n"
            for tick in (450, 570)
        ),
        encoding="utf-8",
    )
    shell = (
        "qt.rhi.general: OpenGL VENDOR: NVIDIA Corporation "
        "RENDERER: NVIDIA GeForce RTX 3070/PCIe/SSE2 "
        "VERSION: OpenGL ES 3.2 NVIDIA 620.85.02\n"
        "qml: TOPOLOGY startup speed=1 applied by screen='Virtual-0'\n"
    )
    for view in VIEWS:
        shell += (
            f"qml: TOPOLOGY root screen='{view['id']}' view={view['id']} "
            f"rect={view['x']},{view['y']} {view['width']}x{view['height']} "
            f"dpr={view['dpr']} matched\n"
            f"galacticchaos.pacing.paint: {BASE_TIME_MS - 100} "
            f"{view['id']} 450 0\n"
            f"galacticchaos.pacing.paint: {BASE_TIME_MS + 8000} "
            f"{view['id']} 570 0\n"
        )
    (run / "plasmashell.log").write_text(shell, encoding="utf-8")
    (run / "topology.json").write_text(
        json.dumps(VIEWS) + "\n", encoding="utf-8"
    )


def write_seam_evidence(
    evidence: Path,
    refs: Path,
    *,
    body_before: tuple[float, float] = (1920.013306232868,
                                        858.2537894369779),
    body_state_after: tuple[float, float] | None = None,
    body_image_after: tuple[float, float] | None = None,
    deco_frozen: bool = False,
    deco_time_shift_ms: float = 0.0,
    deco_layer_signs: dict[str, tuple[float, float]] | None = None,
    freeze_deco_layers: tuple[str, ...] = (),
    phase_shift_right: tuple[float, float] = (0.0, 0.0),
    foreground_boxes=(),
) -> Path:
    if body_state_after is None:
        body_state_after = (
            body_before[0] + 0.33131,
            body_before[1] - 1.14634,
        )
    if body_image_after is None:
        body_image_after = body_state_after
    run = evidence / "runs" / "seam-motion"
    if run.exists():
        shutil.rmtree(run)
    run.mkdir(parents=True)
    plan = {
        "mode": "seam-motion", "seed": 107, "density": 1200,
        "scene": "survey", "views": VIEWS, "ticks": [],
        "extra_state_ticks": [], "phases": [], "world_config": None,
        "decorative_delay": 4.0, "big_bang_tick": 120,
        "late_join_activate_tick": 520, "late_join_tick": 600,
        "restart_offsets": [24, 120, 360], "seam_tick": 450,
        "motion_tick": 570, "quality": 0,
    }
    (run / "plan.json").write_text(
        json.dumps(plan, indent=2) + "\n", encoding="utf-8"
    )
    _write_logs(run)
    calls = ["phase\tview\tstart_ms\tend_ms\timage\n"]
    receipts = []
    for phase, tick in (("seam-before", 450), ("seam-decorative", 450),
                        ("seam-after", 570)):
        for view_index, view in enumerate(VIEWS):
            start, end = TIMINGS[phase][view["id"]]
            mid = (start + end) / 2.0
            if phase == "seam-decorative":
                mid += deco_time_shift_ms
            phases = {}
            for key, _, speed_x, speed_y in LAYERS:
                px = _phase(speed_x, mid)
                py = _phase(speed_y, mid)
                if phase == "seam-decorative":
                    before_start, before_end = TIMINGS["seam-before"][view["id"]]
                    before_mid = (before_start + before_end) / 2.0
                    dt = (mid - before_mid) / 1000.0
                    if deco_frozen or key in freeze_deco_layers:
                        px = _phase(speed_x, before_mid)
                        py = _phase(speed_y, before_mid)
                    elif deco_layer_signs and key in deco_layer_signs:
                        sign_x, sign_y = deco_layer_signs[key]
                        px = (_phase(speed_x, before_mid)
                              + sign_x * speed_x * dt) % TILE_SIZE
                        py = (_phase(speed_y, before_mid)
                              + sign_y * speed_y * dt) % TILE_SIZE
                if view_index == 1:
                    px = (px + phase_shift_right[0]) % TILE_SIZE
                    py = (py + phase_shift_right[1]) % TILE_SIZE
                phases[key] = (px, py)
            body = (body_before if phase != "seam-after"
                    else body_image_after)
            image = _render_view(view, phases, body, foreground_boxes)
            name = f"{phase}-{view['id']}.png"
            image.save(run / name)
            calls.append(
                f"{phase}\t{view['id']}\t{start}\t{end}\t{name}\n"
            )
        state_body = (body_before if phase != "seam-after"
                      else body_state_after)
        receipts.append({
            "phase": phase,
            "tick": tick,
            "elapsedUsec": int(tick / 120 * 1_000_000),
            "starCount": 1,
            "starIds": [1],
            "centrals": [{
                "id": 16, "kind": "central",
                "x": state_body[0], "y": state_body[1], "radius": 4.5,
            }],
            "nebulae": [],
            "wallTimeMs": TIMINGS[phase]["Virtual-0"][0],
        })
    (run / "calls.tsv").write_text("".join(calls), encoding="utf-8")
    (run / "receipts.jsonl").write_text(
        "".join(json.dumps(item) + "\n" for item in receipts),
        encoding="utf-8",
    )
    (refs / "frames.sha256").write_text("", encoding="utf-8")
    manifest = {
        "schema": 1,
        "physics_version": 8,
        "references": str(refs),
        "cases": ["seam-motion"],
        "runs": {"seam-motion": {"seed": 107}},
        "host": {
            "checkout_sha": "a" * 40,
            "staged_service_sha256": "b" * 64,
        },
    }
    (evidence / "manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n", encoding="utf-8"
    )
    return run
