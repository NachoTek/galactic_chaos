"""Build the two transparent deep-field tiles used by the wallpaper."""
import math
import random
from pathlib import Path

from PIL import Image

SIZE = 2048
COMPONENTS = Path(__file__).resolve().parents[1] / "package/contents/ui/components"
GALAXIES = COMPONENTS / "galaxies"
OUTPUT = COMPONENTS / "deep-field"


def place(tile, art, x, y):
    """Wrap each sprite at the tile edge so the repeating field is seamless."""
    left, top = x - art.width // 2, y - art.height // 2
    for dx in (-SIZE, 0, SIZE):
        for dy in (-SIZE, 0, SIZE):
            px, py = left + dx, top + dy
            if px < SIZE and py < SIZE and px + art.width > 0 and py + art.height > 0:
                tile.alpha_composite(art, (px, py))


def star(color, core, brightness, spikes):
    radius = math.ceil(spikes * 3.0 if spikes else core * 4.5)
    art = Image.new("RGBA", (2 * radius + 1, 2 * radius + 1))
    pixels = []
    for y in range(-radius, radius + 1):
        for x in range(-radius, radius + 1):
            r = math.hypot(x, y)
            central = math.exp(-0.5 * (r / core) ** 2)
            halo = 0.24 * math.exp(-0.5 * (r / (core * 2.9)) ** 2)
            rays = 0.0
            if spikes:
                u = abs(x + y) / math.sqrt(2.0)
                v = abs(x - y) / math.sqrt(2.0)
                rays = 0.48 * (
                    math.exp(-u / spikes - (v / 0.59) ** 2)
                    + math.exp(-v / spikes - (u / 0.59) ** 2)
                )
            alpha = min(1.0, brightness * (central + halo + rays))
            rgb = tuple(round(c + (255 - c) * 0.62 * central) for c in color)
            pixels.append((*rgb, round(255 * alpha)))
    art.putdata(pixels)
    return art


def starfield():
    rng = random.Random(53291)
    tile = Image.new("RGBA", (SIZE, SIZE))
    colors = [(155, 191, 250), (222, 224, 239), (255, 190, 130)]
    for i in range(530):
        x, y = rng.randrange(SIZE), rng.randrange(SIZE)
        tint = rng.choice(colors)
        if i < 10:
            art = star(tint, rng.uniform(1.1, 2.0), rng.uniform(0.61, 0.91), rng.uniform(5, 13))
        else:
            art = star(tint, rng.uniform(0.48, 1.04), rng.uniform(0.10, 0.52), 0)
        place(tile, art, x, y)
    return tile


def distant_galaxies():
    rng = random.Random(12295)
    tile = Image.new("RGBA", (SIZE, SIZE))
    profiles = [
        Image.open(GALAXIES / f"{name}.png").convert("RGBA")
        for name in ("spiral", "barred", "elliptical", "irregular", "lenticular")
    ]
    for i in range(49):
        x, y = rng.randrange(SIZE), rng.randrange(SIZE)
        profile = profiles[i % len(profiles)]
        diameter = rng.uniform(92, 145) if i < 3 else 13 + 53 * rng.random() ** 2.3
        axis_ratio = rng.uniform(0.33, 0.94)
        art = profile.resize((round(diameter), round(diameter * axis_ratio)), Image.Resampling.LANCZOS)
        art = art.rotate(rng.uniform(0, 180), Image.Resampling.BICUBIC, expand=True)
        brightness = rng.uniform(0.46, 0.68) if i < 3 else rng.uniform(0.26, 0.58)
        art.putalpha(art.getchannel("A").point(lambda alpha: round(alpha * brightness)))
        place(tile, art, x, y)
    return tile


if __name__ == "__main__":
    OUTPUT.mkdir(exist_ok=True)
    distant_galaxies().save(OUTPUT / "distant-galaxies.png", optimize=True)
    starfield().save(OUTPUT / "stars.png", optimize=True)
