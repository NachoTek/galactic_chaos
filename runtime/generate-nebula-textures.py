"""Rebuild deterministic textures for nebulae and unresolved galaxy light."""
import math
import random
import struct
import zlib
from pathlib import Path

SIZE = 320
DESTINATION = Path(__file__).resolve().parents[1] / "package/contents/ui/components/nebulae"


def smooth(a, b, value):
    t = min(1.0, max(0.0, (value - a) / (b - a)))
    return t * t * (3 - 2 * t)


def noise_sampler(seed):
    rng = random.Random(seed)
    grid = [[rng.random() for _ in range(128)] for _ in range(128)]

    def sample(x, y):
        ix, iy = math.floor(x), math.floor(y)
        fx = smooth(0, 1, x - ix)
        fy = smooth(0, 1, y - iy)
        left, right = ix % 128, (ix + 1) % 128
        bottom, top = iy % 128, (iy + 1) % 128
        a = grid[bottom][left] * (1 - fx) + grid[bottom][right] * fx
        b = grid[top][left] * (1 - fx) + grid[top][right] * fx
        return a * (1 - fy) + b * fy

    return sample


def cloud_texture(name, seed, colors):
    sample = noise_sampler(seed)
    rows = bytearray()
    for row in range(SIZE):
        rows.append(0)
        for column in range(SIZE):
            x = 2 * (column + 0.5) / SIZE - 1
            y = 2 * (row + 0.5) / SIZE - 1
            broad = sample(x * 3.4 + 10, y * 3.4 + 21)
            detail = sample(x * 9 + 30, y * 9 - 15)
            filaments = sample(x * 24 + 18, y * 24 + 53)
            grain = sample(x * 72, y * 72 + 17)
            cloud = 0.46 * broad + 0.27 * detail + 0.19 * filaments + 0.08 * grain
            px = x + (broad - 0.5) * 0.29
            py = y + (detail - 0.5) * 0.20
            edge = 1 - smooth(0.65, 0.99, math.hypot(x, y))
            if name == "emission":
                # Uneven ionization front, with an eroded cavity and dusty pillars.
                front = py - 0.35 * px + 0.18 * math.sin(4.3 * px - 0.65)
                shape = math.exp(-((front - 0.16) / 0.38) ** 2 - (px / 0.8) ** 4)
                cavity = smooth(-0.11, 0.16, front + 0.17 * (broad - 0.5))
                density = shape * cavity * smooth(0.19, 0.76, cloud)
                tint = smooth(0.07, 0.40, front - 0.19 * (detail - 0.5))
            elif name == "reflection":
                # Offset sheets of blue reflection with a dark, winding dust lane.
                ridge = py + 0.48 * px - 0.19 * math.sin(5 * px)
                shape = math.exp(-((px + 0.10) / 0.74) ** 2 - ((ridge + 0.04) / 0.36) ** 2)
                lane = 1 - 0.85 * math.exp(-((ridge + 0.10 * (broad - 0.5)) / 0.065) ** 2)
                density = shape * lane * smooth(0.16, 0.72, cloud)
                tint = smooth(-0.24, 0.19, ridge + 0.24 * (broad - 0.5))
            else:
                # A compact bipolar nebula, with two expanding shells and a dark waist.
                axis = px * 0.80 + py * 0.60
                cross = -px * 0.60 + py * 0.80
                lobe = math.hypot((abs(axis) - 0.39) / 0.36, cross / 0.27)
                shell = math.exp(-((lobe - 0.70) / 0.24) ** 2)
                density = shell * smooth(0.04, 0.22, abs(axis)) * smooth(0.16, 0.73, cloud)
                tint = smooth(0.42, 0.92, lobe + 0.24 * (broad - 0.5))
            alpha = min(1, density * edge * 1.8)
            color = [int(a * (1 - tint) + b * tint) for a, b in zip(*colors)]
            rows.extend((*color, int(alpha * 255)))

    write_texture(DESTINATION, name, rows)


def write_texture(destination, name, rows):
    def chunk(kind, payload):
        return (struct.pack(">I", len(payload)) + kind + payload
                + struct.pack(">I", zlib.crc32(kind + payload)))

    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(rows, 9))
    data += chunk(b"IEND", b"")
    (destination / f"{name}.png").write_bytes(data)


def galaxy_texture(destination, name, seed):
    sample = noise_sampler(seed)
    rows = bytearray()
    for row in range(SIZE):
        rows.append(0)
        for column in range(SIZE):
            x = 2 * (column + 0.5) / SIZE - 1
            y = 2 * (row + 0.5) / SIZE - 1
            r = math.hypot(x, y)
            angle = math.atan2(y, x)
            clouds = sample(x * 8 + 19, y * 8 + 21)
            filaments = sample(x * 28, y * 28 + 53)
            grain = sample(x * 76 + 82, y * 76 + 36)
            structure = 0.53 * clouds + 0.29 * filaments + 0.18 * grain
            edge = 1 - smooth(0.62, 0.98, r)
            bulge = 0.63 * math.exp(-r * r / 0.028)
            blue = 0.0
            pink = 0.0
            if name in ("spiral", "barred"):
                barred = name == "barred"
                wind = max(0.0, r - 0.25) if barred else r
                # Positive winding makes the arms trail the clockwise disk spin.
                phase = angle + 3.9 * math.log1p(1.9 * wind) + 0.52 * (clouds - 0.5)
                arm = smooth(-0.22, 0.96, math.cos(2 * phase))
                dust = smooth(0.36, 0.96, math.cos(2 * phase - 0.77))
                disk = math.exp(-2.0 * r)
                structure *= 1 - 0.62 * dust
                light = bulge + disk * (0.25 + arm * (0.25 + 1.6 * structure))
                if barred:
                    light += 0.34 * math.exp(-(x / 0.36) ** 4 - (y / 0.071) ** 2)
                blue = smooth(0.14, 0.56, r) * (0.20 + 0.80 * arm) * (0.40 + 0.6 * clouds)
                pink = 0.78 * arm * smooth(0.58, 0.78, clouds) * smooth(0.50, 0.82, filaments)
            elif name == "elliptical":
                radius = math.hypot(x, y * 1.14)
                light = 0.95 * math.exp(-4.45 * radius) + 0.12 * math.exp(-2.0 * radius)
            elif name == "lenticular":
                # A bright central lens above a thin, broken dust lane.
                lens = math.exp(-3.7 * math.hypot(x, y * 1.65))
                lane = math.exp(-((y + 0.025 * clouds - 0.06) / 0.06) ** 2)
                light = (bulge + 0.75 * lens) * (1 - 0.75 * lane * (0.5 + structure))
            else:
                # Offset, overlapping knots give small irregulars uneven outlines.
                knots = (
                    0.85 * math.exp(-((x + 0.20) / 0.33) ** 2 - ((y - 0.14) / 0.34) ** 2)
                    + 0.72 * math.exp(-((x - 0.29) / 0.28) ** 2 - ((y + 0.21) / 0.24) ** 2)
                    + 0.40 * math.exp(-((x + 0.03) / 0.45) ** 2 - ((y + 0.12) / 0.58) ** 2)
                )
                light = knots * (0.24 + 1.1 * structure)
                blue = 0.72 * clouds
                pink = 0.70 * smooth(0.61, 0.80, clouds) * smooth(0.4, 0.75, filaments)

            warm = (255, 220, 171)
            cool = (126, 175, 246)
            rose = (245, 141, 169)
            rgb = [
                int((a * (1 - blue) + b * blue) * (1 - pink) + c * pink)
                for a, b, c in zip(warm, cool, rose)
            ]
            rows.extend((*rgb, int(255 * min(1, light * edge))))
    write_texture(destination, name, rows)


if __name__ == "__main__":
    DESTINATION.mkdir(parents=True, exist_ok=True)
    cloud_texture("emission", 401, ((60, 232, 199), (242, 75, 81)))
    cloud_texture("reflection", 385, ((235, 156, 78), (100, 153, 255)))
    cloud_texture("bipolar", 701, ((94, 191, 255), (217, 72, 169)))

    galaxies = DESTINATION.with_name("galaxies")
    galaxies.mkdir(parents=True, exist_ok=True)
    for name, seed in (("spiral", 514), ("barred", 648), ("elliptical", 823),
                       ("lenticular", 903), ("irregular", 319)):
        galaxy_texture(galaxies, name, seed)
