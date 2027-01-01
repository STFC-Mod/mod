#!/usr/bin/env python3
"""Generates the files of the Haven's winter theme, which are built into the mod: assets/haven_winter.

Everything is made from numbers. Nothing here reads or contains the game's artwork.
"""

import struct
from pathlib import Path

import etcpak
import numpy as np
from PIL import Image, ImageFilter

OUT = Path(__file__).resolve().parents[2] / "assets/haven_winter"

# Bluer than it should look: the Haven's light is a warm yellow.
SNOW = np.array([0.79, 0.86, 1.0])

# The tree's colours, one square of its texture each: red, green, blue and glow.
TREE_COLOURS = {
    "dark": (0.05, 0.17, 0.11, 0),
    "green": (0.08, 0.30, 0.17, 0),
    "light": (0.13, 0.40, 0.22, 0),
    "snow": (*SNOW, 0),
    "trunk": (0.27, 0.17, 0.11, 0),
    "gold": (1.0, 0.78, 0.22, 0.8),
    "red": (0.92, 0.10, 0.10, 0.6),
    "blue": (0.20, 0.50, 1.0, 0.7),
}


# --- Noise ---


def noise(size, seed, falloff=1.6):
    """Tiling noise from 0 to 1, evenly spread: the inverse FFT of a random spectrum repeats at its edges."""
    rng = np.random.default_rng(seed)
    fy, fx = np.meshgrid(np.fft.fftfreq(size), np.fft.fftfreq(size), indexing="ij")
    radius = np.hypot(fx, fy)
    radius[0, 0] = 1
    spectrum = np.exp(2j * np.pi * rng.random((size, size))) / radius**falloff
    spectrum[0, 0] = 0
    field = np.fft.ifft2(spectrum).real
    return field.argsort(axis=None).argsort().reshape(size, size) / (size * size - 1)


def smooth(low, high, value):
    t = np.clip((value - low) / (high - low), 0, 1)
    return t * t * (3 - 2 * t)


def blurred(mask, radius):
    image = Image.fromarray((mask * 255).astype(np.uint8))
    return np.asarray(image.filter(ImageFilter.GaussianBlur(radius)), float) / 255


# --- Files ---


def write_dds(path, image):
    """DXT1, or DXT5 when the image has alpha, with every mipmap."""
    alpha = bool((image[..., 3] < 0.99).any())
    height, width = image.shape[:2]
    level = image
    data = []
    while True:
        rows, columns = level.shape[:2]
        block = np.pad(level, ((0, -rows % 4), (0, -columns % 4), (0, 0)), "edge")
        raw = (np.clip(block, 0, 1) * 255 + 0.5).astype(np.uint8)
        compress = etcpak.compress_bc3 if alpha else etcpak.compress_bc1
        data.append(compress(raw.tobytes(), raw.shape[1], raw.shape[0]))
        if rows == columns == 1:
            break
        level = level[: max(rows // 2 * 2, 1), : max(columns // 2 * 2, 1)]
        if rows > 1:
            level = (level[0::2] + level[1::2]) / 2
        if columns > 1:
            level = (level[:, 0::2] + level[:, 1::2]) / 2
    # DDS_HEADER: the flags for caps, height, width, pixel format, mipmaps and linear size, then a FourCC format.
    header = struct.pack("<4s7I44x", b"DDS ", 124, 0xA1007, height, width, len(data[0]), 0, len(data))
    header += struct.pack("<2I4s20x", 32, 0x4, b"DXT5" if alpha else b"DXT1")
    header += struct.pack("<I16x", 0x401008)
    path.write_bytes(header + b"".join(data))


# --- Pictures and models ---


def fir(seed, decorated=True):
    """Flat-shaded triangles of a tree 1 in radius that stands on y = 0, as (corners, colour)."""
    rng = np.random.default_rng(seed)
    faces = []

    def ring(count, radius, y, turn=0.0):
        angles = turn + np.arange(count) * 2 * np.pi / count
        radius, y = np.broadcast_to(radius, count), np.broadcast_to(y, count)
        return np.stack([np.cos(angles) * radius, y, np.sin(angles) * radius], axis=1)

    def face(a, b, c, colour, inside):
        """Unity's front faces are clockwise, so the cross product points out in its left-handed space."""
        out = np.dot(np.cross(b - a, c - a), (a + b + c) / 3 - inside) > 0
        faces.append((np.array([a, b, c] if out else [a, c, b]), colour))

    def cone(points, tip, colour, inside):
        for i, point in enumerate(points):
            face(point, points[(i + 1) % len(points)], tip, colour, inside)

    def bauble(centre, size, colour):
        belt = ring(4, size, 0) + centre
        for y in (size, -size):
            cone(belt, centre + [0, y, 0], colour, centre)

    cone(ring(9, 0.62 + 0.12 * rng.random(9), -0.02), np.array([0, 0.16, 0]), "snow", np.array([0, -1, 0]))
    cone(ring(6, 0.13, 0.0), np.array([0, 1.2, 0]), "trunk", np.array([0, 0.3, 0]))

    tiers, branches = 4, 9
    for tier in range(tiers):
        radius = 1 - 0.21 * tier
        base = 0.34 + 0.46 * tier
        tip = np.array([0, base + 0.78, 0])
        heart = np.array([0, base + 0.2, 0])
        turn = rng.random() * 2 * np.pi
        # Branch ends stick out and droop; the gaps between them sit higher.
        out = np.tile([1.0, 0.68], branches)
        skirt = ring(2 * branches, radius * out * (0.93 + 0.14 * rng.random(2 * branches)),
                     base + np.tile([-0.07, 0.07], branches), turn)
        middle = ring(2 * branches, radius * 0.45, base + 0.36, turn)
        cone(middle, tip, "snow" if tier == tiers - 1 else "light", heart)
        cone(skirt, np.array([0, base + 0.12, 0]), "dark", np.array([0, base + 1, 0]))
        colours = np.where(rng.random(branches) < 0.5, "snow", "green")
        for i in range(2 * branches):
            after = (i + 1) % (2 * branches)
            colour = str(colours[(i + 1) // 2 % branches])
            face(middle[i], middle[after], skirt[i], "light" if colour == "green" else colour, heart)
            face(middle[after], skirt[after], skirt[i], colour, heart)
        for i in range(branches):
            if decorated and rng.random() < 0.7:
                bauble(skirt[2 * i] - [0, 0.06, 0], 0.085, str(rng.choice(["red", "gold", "blue"])))

    if not decorated:
        return faces
    top = np.array([0, 0.34 + 0.46 * (tiers - 1) + 0.86, 0])
    for axis in range(3):
        points = np.array([[1, 0, 0], [0, 1, 0], [-1, 0, 0], [0, -1, 0]], float) * 0.07
        points = np.insert(points[:, :2], axis, 0, axis=1) + top
        for side in (0.24, -0.24):
            cone(points, top + np.eye(3)[axis] * side, "gold", top)
    return faces


def write_mesh(path, corners, uv):
    """The magic, the counts, then positions, normals, tangents and UVs as floats, and the triangles as int32. Takes
    three corners and their texture coordinates for each flat-shaded triangle."""
    normals = np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0])
    normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-9)
    side = corners[:, 1] - corners[:, 0]
    side /= np.maximum(np.linalg.norm(side, axis=1, keepdims=True), 1e-9)
    count = 3 * len(corners)
    tangents = np.concatenate([side, np.ones((len(side), 1))], axis=1)
    columns = [corners.reshape(-1, 3), *(np.repeat(column, 3, axis=0) for column in (normals, tangents)), uv.reshape(-1, 2)]
    data = b"".join(column.astype("<f4").tobytes() for column in columns)
    path.write_bytes(struct.pack("<4s2i", b"HVM1", count, count) + data + np.arange(count, dtype="<i4").tobytes())


def write_model(path, faces):
    corners = np.array([corners for corners, _ in faces], float).reshape(-1, 3, 3)
    names = list(TREE_COLOURS)
    uv = np.array([((names.index(colour) + 0.5) / len(names), 0.5) for _, colour in faces], float).reshape(-1, 2)
    write_mesh(path, corners, np.repeat(uv, 3, axis=0))


def tree_textures(out):
    cells = np.repeat(np.array(list(TREE_COLOURS.values()), float), 8, axis=0)
    cells = np.broadcast_to(cells, (64, *cells.shape))
    write_dds(out / "christmas_tree.dds", np.concatenate([cells[..., :3], np.ones((64, 64, 1))], axis=2))
    msae = np.zeros((64, 64, 4))
    msae[..., 1], msae[..., 2], msae[..., 3] = 0.25, 1, cells[..., 3]
    write_dds(out / "christmas_tree_msae.dds", msae)
    write_dds(out / "flat_normal.dds", np.broadcast_to([0.5, 0.5, 1.0, 1.0], (4, 4, 4)))


def ice(size=1024):
    """How white the ice is: haze, cracks along the edges of random cells, and drifts of snow."""
    y, x = np.meshgrid(np.arange(size) / size, np.arange(size) / size, indexing="ij")
    x, y = (axis + 0.07 * (noise(size, seed, 2.0) - 0.5) for axis, seed in ((x, 1), (y, 2)))

    def cracks(cells, width, seed):
        nearest = np.full((2, size, size), np.inf)
        for px, py in np.random.default_rng(seed).random((cells, 2)):
            dx, dy = (np.abs((axis - at + 0.5) % 1 - 0.5) for axis, at in ((x, px), (y, py)))
            distance = np.hypot(dx, dy)
            nearest = np.sort(np.concatenate([nearest, distance[None]]), axis=0)[:2]
        return 1 - smooth(0, width, nearest[1] - nearest[0])

    haze = 0.16 * noise(size, 3, 1.5)
    lines = np.maximum(0.6 * cracks(9, 0.010, 4), 0.32 * cracks(42, 0.006, 5) * noise(size, 6))
    drifts = 0.7 * smooth(0.66, 0.92, noise(size, 7, 1.9))
    return np.clip(np.maximum(haze + lines, drifts), 0, 1)


def picture(alpha, rgb=(1, 1, 1)):
    return np.concatenate([np.broadcast_to(rgb, (*alpha.shape, 3)), alpha[..., None]], axis=2)


def snowflakes(size=128):
    """Sixteen six-armed crystals in a square. A blue rim lets them show up against snow."""
    y, x = np.meshgrid((np.arange(size) + 0.5) / size * 2 - 1, (np.arange(size) + 0.5) / size * 2 - 1, indexing="ij")
    # Fold the plane onto half of one arm, which points along x.
    radius, angle = np.hypot(x, y), np.arctan2(y, x)
    angle = np.abs((angle + np.pi / 6) % (np.pi / 3) - np.pi / 6)
    x, y = radius * np.cos(angle), radius * np.sin(angle)

    def line(start, end, width):
        start, step = np.array(start), np.array(end) - np.array(start)
        along = np.clip(((x - start[0]) * step[0] + (y - start[1]) * step[1]) / max(step @ step, 1e-9), 0, 1)
        distance = np.hypot(x - start[0] - along * step[0], y - start[1] - along * step[1])
        return 1 - smooth(width, width + 0.035, distance)

    rows = []
    for row in range(4):
        cells = []
        for column in range(4):
            rng = np.random.default_rng(100 + row * 4 + column)
            crystal = line((0, 0), (0.80, 0), 0.026)
            for at in np.sort(rng.uniform(0.25, 0.74, rng.integers(2, 5))):
                reach = rng.uniform(0.12, 0.30) * (1.15 - at)
                crystal = np.maximum(crystal, line((at, 0), (at + reach * 0.6, reach), 0.020))
            # A plate or a ring in the middle.
            hexagon = radius * np.cos(angle)
            plate = rng.uniform(0.10, 0.24)
            ring = 1 - smooth(0.02, 0.05, np.abs(hexagon - plate))
            crystal = np.maximum(crystal, ring if rng.random() < 0.6 else 1 - smooth(plate - 0.03, plate, hexagon))
            rim = np.clip(blurred(crystal, size / 40) * 1.5, 0, 1) * (1 - smooth(0.85, 0.98, radius))
            alpha = np.maximum(crystal, 0.6 * rim)
            white = (crystal / np.maximum(alpha, 1e-6))[..., None]
            cells.append(np.concatenate([white + (1 - white) * np.array([0.42, 0.58, 0.80]), alpha[..., None]], 2))
        rows.append(np.concatenate(cells, axis=1))
    return np.concatenate(rows)


def snowstorm(size=256):
    """Three smears of flakes and, at the top right, a gust of powder. They fly along the vertical."""
    y, x = np.meshgrid((np.arange(size) + 0.5) / size * 2 - 1, (np.arange(size) + 0.5) / size * 2 - 1, indexing="ij")
    edge = (1 - smooth(0.7, 0.95, np.abs(x))) * (1 - smooth(0.6, 0.97, np.abs(y)))
    cells = []
    for seed in range(3):
        rng = np.random.default_rng(200 + seed)
        smear = np.zeros((size, size))
        for _ in range(5):
            cx, cy, width, length = rng.uniform((-0.5, -0.4, 0.05, 0.2), (0.5, 0.4, 0.16, 0.5))
            smear = np.maximum(smear, rng.uniform(0.6, 1) * np.exp(-(((x - cx) / width) ** 2) - ((y - cy) / length) ** 2))
        cells.append(smear * edge)
    # Noise stretched along the flight.
    streaks = noise(size, 210, 1.3)[np.arange(size) // 8]
    streaks = blurred(streaks, 5)
    cells.append(0.42 * smooth(0.35, 0.8, streaks) * np.exp(-((x / 0.5) ** 2) - (y / 0.55) ** 2) * edge)
    return picture(np.concatenate([np.concatenate([cells[2], cells[3]], 1), np.concatenate(cells[:2], 1)]))


def snow_cloud(size=256):
    """Four ragged clouds of powder snow, in the layout of the fog's own."""
    y, x = np.meshgrid((np.arange(size) + 0.5) / size * 2 - 1, (np.arange(size) + 0.5) / size * 2 - 1, indexing="ij")
    cells = []
    for seed in range(4):
        warp = 0.45 * (noise(size, 300 + seed, 1.8) - 0.5)
        body = 1 - smooth(0.25, 0.85, np.hypot(x, y) + warp)
        wisps = 0.45 + 0.55 * noise(size, 310 + seed, 1.4)
        cells.append(0.95 * body * wisps * (1 - smooth(0.8, 0.98, np.hypot(x, y))))
    return picture(np.concatenate([np.concatenate(cells[:2], 1), np.concatenate(cells[2:], 1)]))


def snow_ground(size=512):
    """The terrain's four tiles, each repeated on its own across the ground: grain, and broad soft hollows."""
    tiles = []
    for seed in range(4):
        light = 0.93 + 0.07 * noise(size, 400 + seed, 0.9) - 0.05 * smooth(0.55, 0.95, noise(size, 410 + seed, 1.9))
        tiles.append(np.clip(SNOW * light[..., None], 0, 1))
    ground = np.concatenate([np.concatenate(tiles[:2], 1), np.concatenate(tiles[2:], 1)])
    return np.concatenate([ground, np.ones((2 * size, 2 * size, 1))], axis=2)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    tree_textures(OUT)
    write_dds(OUT / "ice.dds", np.concatenate([np.repeat(ice()[..., None], 3, axis=2), np.ones((1024, 1024, 1))], 2))
    write_dds(OUT / "snow_ground.dds", snow_ground())
    write_dds(OUT / "snowfall.dds", snowflakes())
    write_dds(OUT / "snowstorm.dds", snowstorm(128))
    write_dds(OUT / "snow_cloud.dds", snow_cloud())
    for number in range(1, 5):
        write_model(OUT / f"christmas_tree_{number}.mesh", fir(number))
    for number in range(1, 4):
        write_model(OUT / f"fir_{number}.mesh", fir(10 + number, decorated=False))
    files = sorted(OUT.iterdir())
    print(f"Wrote {len(files)} files, {sum(file.stat().st_size for file in files) // 1024} KB, to {OUT}")


if __name__ == "__main__":
    main()
