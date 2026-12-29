#!/usr/bin/env python3
"""Generates the files of the Haven's bioluminescent theme, which are built into the mod: assets/haven_bioluminescent.

Everything is made from numbers. Nothing here reads or contains the game's artwork.
"""

from pathlib import Path

import numpy as np

from make_winter import noise, picture, smooth, write_dds, write_mesh
from shapes import Model, blend, border, carried, cells, grid, swell, write_atlas

OUT = Path(__file__).resolve().parents[2] / "assets/haven_bioluminescent"

# The Haven's light is a warm yellow, which these make up for.
INDIGO, TEAL, PLUM = np.array([0.020, 0.030, 0.120]), np.array([0.008, 0.075, 0.095]), np.array([0.036, 0.018, 0.105])
GLOW, VIOLET, PINK = np.array([0.06, 0.85, 0.80]), np.array([0.50, 0.20, 1.0]), np.array([1.0, 0.22, 0.72])


def dots(size, count, seed, share):
    """Round lights, at most one in each cell of a `count` by `count` grid, from 0 to 1. Tiles."""
    rng = np.random.default_rng(seed)
    x, y = grid(size)
    x, y = ((at + 1) / 2 * count for at in (x, y))
    row = y.astype(int)
    # Each row starts elsewhere, or the grid would show.
    x = (x + rng.random(count)[row]) % count
    column = x.astype(int)
    here, middle = rng.random((count, count)) < share, rng.uniform(0.25, 0.75, (count, count, 2))
    reach = rng.uniform(0.06, 0.24, (count, count))[row, column]
    far = np.hypot(x - column - middle[row, column, 0], y - row - middle[row, column, 1])
    return here[row, column] * (1 - smooth(0.6 * reach, reach, far))


def tile(size, seed, bright, threads, pools, rings):
    """Dark growth in indigo, teal and plum. Glowing threads run through it, some of it glows in cells like coral, and
    small caps stand in rings. `threads` and `pools` are how much of each there is, from 0 to 1. Tiles."""
    y, x = np.meshgrid(np.arange(size) / size, np.arange(size) / size, indexing="ij")
    dx, dy = 0.035 * swell(size, seed, 5), 0.035 * swell(size, seed + 1, 5)
    hue = swell(size, seed + 2, 2.5)  # from violet to cyan
    fluff = 0.45 + 0.7 * noise(size, seed + 3, 0.9) + 0.6 * noise(size, seed + 4, 1.7)
    rgb = blend(blend(np.broadcast_to(INDIGO, (size, size, 3)), TEAL, smooth(0.0, 1.3, hue)), PLUM, smooth(0.0, 1.3, -hue))
    rgb = rgb * (bright * fluff)[..., None]
    colour = blend(np.broadcast_to(GLOW, (size, size, 3)), VIOLET, smooth(0.6, 1.5, -hue))

    light = np.zeros((size, size))
    where = smooth(1.5 - 2.2 * threads, 2.3 - 2.2 * threads, swell(size, seed + 5, 4))
    for count, width, power in ((4, 0.0028, 1.0), (9, 0.0014, 0.35)):
        away = border(size, count, seed + 6 + count, x + dx, y + dy)
        light = np.maximum(light, power * where * (np.exp(-((away / width) ** 2)) + 0.20 * np.exp(-away / (6 * width))))
    where = smooth(2.0 - 1.6 * pools, 2.5 - 1.6 * pools, swell(size, seed + 30, 5))
    away = border(size, 26, seed + 31, x + dx / 2, y + dy / 2)
    light = np.maximum(light, where * (0.06 + 0.34 * smooth(0.002, 0.012, away) * noise(size, seed + 32, 1.3)))
    rng = np.random.default_rng(seed + 40)
    for _ in range(rings):
        cx, cy, wide = rng.random(), rng.random(), rng.uniform(0.05, 0.085)
        px, py = (x - cx + 0.5) % 1 - 0.5, (y - cy + 0.5) % 1 - 0.5
        light = np.maximum(light, 0.22 * np.exp(-((np.hypot(px, py) / wide) ** 4)))
        caps = int(rng.integers(9, 15))
        for i in range(caps):
            angle, away = 2 * np.pi * (i + rng.uniform(-0.25, 0.25)) / caps, wide * rng.uniform(0.92, 1.08)
            far = np.hypot(px - np.cos(angle) * away, py - np.sin(angle) * away) / rng.uniform(0.005, 0.010)
            light = np.maximum(light, 1 - smooth(0.6, 1.0, far) + 0.35 * np.exp(-((far / 2) ** 2)))
    light = np.maximum(light, 0.6 * dots(size, 40, seed + 50, 0.14) * smooth(0.62, 0.75, noise(size, seed + 51, 1.9)))
    return np.clip(blend(rgb, colour, 0.74 * np.clip(light, 0, 1)), 0, 1)


def ground(size=1024):
    """The terrain's four tiles, bottom left first: growth, a little more of it glowing, pale growth, and the dark shore.
    src/mod/haven/snow.cc also takes the first for what grows on buildings."""
    tiles = [tile(size, 1100, 1.0, 0.38, 0.22, 1), tile(size, 2100, 1.0, 0.50, 0.35, 1),
             tile(size, 3100, 1.4, 0.24, 0.12, 2), tile(size, 4100, 0.7, 0.25, 0.25, 0)]
    return np.concatenate([cells([tiles[2:], tiles[:2]]), np.ones((2 * size, 2 * size, 1))], axis=2)


def sea(size=1024):
    """A dark sea in which small creatures light up along the currents. Tiles."""
    dx, dy = 0.06 * swell(size, 1201, 3), 0.06 * swell(size, 1202, 3)
    streams = carried(swell(size, 1203, 5), dx, dy)
    ridges = np.exp(-((streams / 0.16) ** 2)) + 0.6 * np.exp(-((carried(swell(size, 1204, 10), dx, dy) / 0.10) ** 2))
    where = 0.15 + 0.85 * smooth(-0.9, 1.4, carried(swell(size, 1205, 4), dx, dy))
    specks = smooth(0.965, 0.995, noise(size, 1206, 0.9))
    light = np.clip(where * (0.75 * ridges * (0.55 + 0.45 * noise(size, 1207, 1.0)) + 0.8 * specks) + 0.16 * where, 0, 1)
    waves = 0.5 + 0.5 * np.sin(np.pi * (3 * streams + swell(size, 1208, 12)))
    water = np.array([0.009, 0.040, 0.090]) * (0.7 + 0.8 * waves)[..., None]
    steps = [0.0, 0.25, 0.60, 1.0]
    colours = np.array([[0, 0, 0], [0.0, 0.10, 0.17], [0.02, 0.45, 0.55], [0.45, 1.0, 0.95]])
    shine = np.stack([np.interp(light, steps, colours[:, part]) for part in range(3)], axis=2)
    # Violet in places.
    other = 0.85 * smooth(0.2, 1.3, carried(swell(size, 1209, 3), dx, dy))
    return np.clip(water + 1.15 * blend(shine, shine.max(axis=2)[..., None] * [0.62, 0.32, 1.0], other), 0, 1)


def mist(size=256):
    """Four banks of mist in different colours, in the layout of the fog's own."""
    x, y = grid(size)
    clouds = []
    for seed in range(4):
        body = 1 - smooth(0.15, 0.88, np.hypot(x, y) + 0.45 * (noise(size, 1210 + seed, 1.9) - 0.5))
        folds = noise(size, 1220 + seed, 1.9)
        dark, bright = (([0.06, 0.20, 0.30], [0.14, 0.52, 0.64]), ([0.08, 0.10, 0.30], [0.26, 0.30, 0.68]),
                        ([0.05, 0.13, 0.32], [0.13, 0.36, 0.68]), ([0.05, 0.16, 0.27], [0.14, 0.50, 0.62]))[seed]
        rgb = blend(np.broadcast_to(dark, (size, size, 3)), bright, folds**2)
        alpha = 0.92 * body * (0.60 + 0.40 * noise(size, 1230 + seed, 1.6)) * (1 - smooth(0.8, 0.98, np.hypot(x, y)))
        clouds.append(picture(alpha, rgb))
    return cells([clouds[:2], clouds[2:]])


# --- Models ---

PICTURES = ("cap", "stem", "light", "leaf")


def write_textures(out, size=256):
    x, y = grid(size)
    up = (1 - y) / 2  # from 0 at a picture's bottom to 1 at its top
    rng = np.random.default_rng(1300)
    # Spots on the caps, smaller toward the middle, where the picture is drawn together.
    spots = np.zeros((size, size))
    for _ in range(46):
        cx, cy = rng.uniform(-1, 1), rng.uniform(-0.95, 0.85)
        far = np.hypot(((x - cx + 1) % 2 - 1) * 2.4, (y - cy) * 1.1)
        spots = np.maximum(spots, 1 - smooth(0.03, rng.uniform(0.07, 0.15), far))
    rim = 1 - smooth(0.0, 0.10, up)
    # The caps let light through, more of it toward the rim.
    through = 0.25 + 0.55 * (1 - up) ** 1.5
    skin = blend(np.broadcast_to(INDIGO * 1.5, (size, size, 3)), VIOLET, through * (0.6 + 0.6 * noise(size, 1301, 1.4)))
    cap = blend(blend(skin, PINK, 0.9 * rim), [0.45, 1.0, 0.95], spots)
    stem = np.array([0.16, 0.20, 0.34]) * (0.6 + 0.4 * np.cos(14 * np.pi * x) + 0.3 * up)[..., None]
    gills = 0.70 + 0.30 * np.cos(22 * np.pi * x)
    light = blend(np.broadcast_to(GLOW, (size, size, 3)), PINK * 0.8 + 0.2, smooth(0.35, 0.9, up)) * gills[..., None]
    vein = np.maximum(np.exp(-((x / 0.09) ** 2)), 0.6 * np.exp(-(((np.abs(x) * 0.7 + up * 6) % 1 - 0.5) / 0.09) ** 2))
    tip = blend(np.broadcast_to(GLOW, (size, size, 3)), VIOLET * 1.2, smooth(0.4, 1.0, up))
    leaf = blend(TEAL * (0.7 + 0.6 * noise(size, 1302, 1.3))[..., None], tip, vein * (0.25 + 0.75 * up))
    write_atlas(out, "glow_plants", [(cap, np.maximum(np.maximum(spots, 0.8 * rim), 0.35 * through)), (stem, 0.12 * up), (light, 0.9 * gills),
                                     (leaf, 0.8 * vein * (0.25 + 0.75 * up))])


def mushrooms(seed):
    """A tall mushroom among smaller ones, with light below their caps and threads that hang from them."""
    rng, model = np.random.default_rng(seed), Model(PICTURES)
    places = [(0.0, 0.0, 1.0)]
    for i in range(5):
        angle, away = i * 2 * np.pi / 5 + rng.uniform(-0.35, 0.35), rng.uniform(0.45, 0.78)
        places.append((np.cos(angle) * away, np.sin(angle) * away, rng.uniform(0.32, 0.68)))
    for x, z, size in places:
        height, wide = size * rng.uniform(2.1, 2.6), 0.10 + 0.50 * size * rng.uniform(0.85, 1.1)
        lean = np.array([x, 0, z]) * 0.22 + [rng.uniform(-0.1, 0.1) * size, 0, rng.uniform(-0.1, 0.1) * size]
        foot, top = np.array([x, -0.03, z]), np.array([x, height, z]) + lean
        model.tube([foot, (foot + top) / 2 - lean * 0.25, top], [0.13 * size + 0.02, 0.075 * size + 0.01, 0.09 * size + 0.01], "stem", 7)
        # The cap, from its rim over the top, and its gills.
        model.tube([top + [0, wide * part, 0] for part in (-0.10, 0.12, 0.34, 0.50, 0.56)],
                   [wide * part for part in (1.0, 0.94, 0.66, 0.28, 0.0)], "cap", 11, closed=False)
        model.tube([top + [0, wide * 0.10, 0], top - [0, wide * 0.10, 0]][::-1], [wide * 0.98, 0.0], "light", 11, closed=False)
        # Seen from below: the same again, facing down.
        gills = model.corners[-11:]
        model.corners[-11:] = [corners[[0, 2, 1]] for corners in gills]
        model.uv[-11:] = [[uv[0], uv[2], uv[1]] for uv in model.uv[-11:]]
        for i in range(5 if size > 0.5 else 0):
            angle, long = i * 2 * np.pi / 5 + rng.uniform(-0.3, 0.3), height * rng.uniform(0.22, 0.45)
            hook = top + np.array([np.cos(angle), 0, np.sin(angle)]) * wide * 0.80
            model.tube([hook, hook - [0, 0.6 * long, 0], hook * [1.03, 1, 1.03] - [0, long, 0]], [0.012, 0.018, 0.0], "light", 4)
    return model.finished(1.45)


def fern(seed):
    """Fronds that bend outward, and long stalks that curl over, with a glowing lantern at the end of each."""
    rng, model = np.random.default_rng(seed), Model(PICTURES)
    for i in range(9):
        angle = i * 2 * np.pi / 9 + rng.uniform(-0.25, 0.25)
        way, side = np.array([np.cos(angle), 0, np.sin(angle)]), np.array([-np.sin(angle), 0, np.cos(angle)])
        reach, height, steps = rng.uniform(0.70, 1.0), rng.uniform(1.0, 1.7), 6
        line = [way * (reach * (0.06 + 0.94 * t**1.5)) + [0, height * np.sin(t * 2.3) ** 0.9 if t else 0, 0] for t in np.linspace(0, 1, steps)]
        widths = [0.03, 0.13, 0.17, 0.15, 0.09, 0.0]
        for step in range(steps - 1):
            low, high, a, b = line[step], line[step + 1], widths[step], widths[step + 1]
            v, w = step / (steps - 1), (step + 1) / (steps - 1)
            model.quad([low - side * a, high - side * b, high + side * b, low + side * a], "leaf", None, ((0, v), (0, w), (1, w), (1, v)))
    for i in range(4):
        angle, height = i * np.pi / 2 + rng.uniform(-0.5, 0.5), rng.uniform(1.9, 2.8)
        way = np.array([np.cos(angle), 0, np.sin(angle)])
        line = [way * (0.05 + 0.62 * t**2.2) + [0, height * np.sin(2.15 * t) ** 0.95 if t else 0, 0] for t in np.linspace(0, 1, 8)]
        model.tube(line, np.linspace(0.055, 0.020, 8), "stem", 5)
        size = rng.uniform(0.14, 0.22)
        model.tube([line[-1] + [0, size * (part - 1.0), 0] for part in (-0.9, -0.5, 0.2, 0.8, 1.1)],
                   [size * part for part in (0.0, 0.75, 1.0, 0.6, 0.0)], "light", 7, closed=False)
    return model.finished(1.35)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    write_dds(OUT / "glow_sea.dds", np.concatenate([sea(), np.ones((1024, 1024, 1))], axis=2))
    write_dds(OUT / "moss_ground.dds", ground())
    write_dds(OUT / "mist.dds", mist())
    write_textures(OUT)
    for number in range(1, 4):
        write_mesh(OUT / f"mushrooms_{number}.mesh", *mushrooms(1320 + number))
        write_mesh(OUT / f"fern_{number}.mesh", *fern(1330 + number))
    files = sorted(OUT.iterdir())
    print(f"Wrote {len(files)} files, {sum(file.stat().st_size for file in files) // 1024} KB, to {OUT}")


if __name__ == "__main__":
    main()
