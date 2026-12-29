#!/usr/bin/env python3
"""Generates the files of the Haven's desert theme, which are built into the mod: assets/haven_desert.

Everything is made from numbers. Nothing here reads or contains the game's artwork.
"""

from pathlib import Path

import numpy as np

from make_winter import blurred, noise, picture, smooth, write_dds, write_mesh
from shapes import Model, blend, border, carried, cells, grid, swell, write_atlas

OUT = Path(__file__).resolve().parents[2] / "assets/haven_desert"

# src/mod/haven/snow.cc paints with the same two. The Haven's light makes them much brighter.
SAND = np.array([0.50, 0.255, 0.135])
CLAY = np.array([0.30, 0.125, 0.070])
METAL = np.array([0.150, 0.165, 0.170])
RUST = np.array([0.210, 0.095, 0.050])


def ripples(size, across, along, seed, bend=0.35):
    """What the wind makes of sand: `across` and `along` waves over the picture, from 0 to 1. Tiles."""
    y, x = np.meshgrid(np.arange(size) / size, np.arange(size) / size, indexing="ij")
    phase = across * x + along * y + bend * 4 * (noise(size, seed, 2.4) - 0.5) + 0.5 * bend * (noise(size, seed + 1, 1.7) - 0.5)
    # Steep on the side away from the wind.
    at = phase - np.floor(phase)
    return np.where(at < 0.7, at / 0.7, (1 - at) / 0.3)


def lit(height, relief):
    """How bright the Haven's sun makes a relief, about 1 where it is level, with the shadows it throws. Tiles."""
    size = len(height)
    # Towards the sun, to the right and down in the picture. On the screen that is the upper left: the Haven's camera
    # looks at the picture from its top right corner.
    sun = np.array([0.24, 0.68, 0.69])
    raised = height * relief * size
    right = (np.roll(raised, -1, 1) - np.roll(raised, 1, 1)) / 2
    down = (np.roll(raised, -1, 0) - np.roll(raised, 1, 0)) / 2
    facing = (sun[2] - sun[0] * right - sun[1] * down) / np.sqrt(1 + right**2 + down**2)
    shade = np.zeros((size, size))
    for step in range(2, 60, 2):
        # What stands higher than the ray to the sun, that far away.
        over = np.roll(raised, (-round(0.94 * step), -round(0.33 * step)), (0, 1)) - raised - 0.96 * step
        shade = np.maximum(shade, smooth(0, 3, over))
    return np.clip(facing / sun[2], 0.42, 1.40) * (1 - 0.38 * blurred(shade, 1))


# --- What lies under the dunes: old machines, by their height and how worn they are ---


def placed(size, x, y, turn, tilt):
    """The picture as seen from a machine at x, y, and how far its tilt raises each place."""
    down, right = np.meshgrid((np.arange(size) + 0.5) / size - y, (np.arange(size) + 0.5) / size - x, indexing="ij")
    c, s = np.cos(turn), np.sin(turn)
    u, v = c * right + s * down, c * down - s * right
    return u, v, tilt[0] * u + tilt[1] * v


def seam(at, every, width):
    """1 on lines that are `every` apart."""
    return 1 - smooth(0.5 * width, width, np.abs(at - np.round(at / every) * every))


def deck(size, x, y, turn, tilt, half=(0.23, 0.15)):
    """The outside of a hull: plates with seams, two ridges, a round hatch and vents."""
    u, v, lift = placed(size, x, y, turn, tilt)
    # Its corners are cut off.
    inside = np.maximum(np.maximum(np.abs(u) - half[0], np.abs(v) - half[1]), 0.72 * (np.abs(u) + np.abs(v) - 0.80 * sum(half)))
    height = 0.022 + lift - 0.005 * np.maximum(seam(u, 0.0767, 0.0035), seam(v + 0.03 * np.sign(np.sin(41 * u)), 0.075, 0.0035))
    height += 0.011 * (1 - smooth(0.008, 0.012, np.abs(np.abs(v) - 0.082)))
    hatch = np.hypot(u + 0.07, v)
    height += 0.010 * (1 - smooth(0.007, 0.010, np.abs(hatch - 0.048))) - 0.012 * (1 - smooth(0.036, 0.041, hatch))
    vents = (np.abs(u - 0.10) < 0.045) & (np.abs(v) < 0.035)
    height -= vents * 0.012 * seam(u, 0.015, 0.008)
    return np.where(inside < 0, height, -9.0)


def dish(size, x, y, turn, tilt, radius=0.14):
    """A round dish with spokes, a broad rim and a hub."""
    u, v, lift = placed(size, x, y, turn, tilt)
    away, around = np.hypot(u, v), np.arctan2(v, u)
    height = 0.004 + lift + 0.030 * (away / radius) ** 2 - 0.004 * seam(away, radius / 3, 0.004)
    spoke = np.abs(np.sin(4 * around)) * away / 4
    height += 0.008 * (1 - smooth(0.004, 0.006, spoke)) + 0.012 * (1 - smooth(0.010, 0.013, np.abs(away - radius + 0.012)))
    height += 0.035 * (1 - smooth(0.022, 0.030, away))
    return np.where(away < radius, height, -9.0)


def pipes(size, x, y, turn, tilt, long=0.34):
    """Three pipes side by side, with collars."""
    u, v, lift = placed(size, x, y, turn, tilt)
    height = np.full((size, size), -9.0)
    for middle, radius, end in ((-0.036, 0.017, 0.9), (0.0, 0.012, 1.0), (0.034, 0.019, 0.7)):
        thick = radius * (1 + 0.28 * seam(u + middle, 0.12, 0.014))
        skin = np.sqrt(np.clip(thick**2 - (v - middle) ** 2, 0, None))
        height = np.where((skin > 0) & (np.abs(u) < long * end), np.maximum(height, 0.004 + lift + skin), height)
    return height


def ribs(size, x, y, turn, tilt, count=7):
    """The bare frame of a hull: a keel, and ribs across it that get shorter towards the bow."""
    u, v, lift = placed(size, x, y, turn, tilt)
    height = np.where((np.abs(v) < 0.010) & (np.abs(u) < 0.25), 0.016 + lift, -9.0)
    for number in range(count):
        at, reach = -0.225 + 0.075 * number, 0.155 * np.sqrt(1 - (number / (count + 0.6)) ** 2)
        bent = np.abs(u - at + 1.1 * v**2) < 0.0085
        # They curve up from the keel, and stick out of the sand at their ends.
        height = np.where(bent & (np.abs(v) < reach), np.maximum(height, 0.010 + lift + 1.5 * v**2), height)
    return height


def dunes(size, waves, seed, light=1.0, machines=(), depth=1.0):
    """Dunes, with their crests across the wind and small ripples on them, that have covered most of the machines."""
    y, x = np.meshgrid(np.arange(size) / size, np.arange(size) / size, indexing="ij")
    phase = waves[0] * x + waves[1] * y + 0.17 * swell(size, 1700 + seed, 2) + 0.045 * swell(size, 1705 + seed, 6)
    # A long slope up with the wind, and a short, steep one down.
    at = phase - np.floor(phase)
    broad = np.where(at < 0.74, smooth(0, 1.15, at / 0.74) / smooth(0, 1.15, 1.0), smooth(0, 1, (1 - at) / 0.26))
    high = np.clip(0.62 + 0.24 * swell(size, 1710 + seed, 3), 0.15, 1.1)
    wind = ripples(size, 5 * waves[0] + 3, 9 * waves[1], 1720 + seed, 1.2)
    sand = 0.085 * depth * broad * high + 0.0008 * wind * (0.3 + 0.7 * smooth(0.35, 0.65, noise(size, 1725 + seed, 2.0)))
    grain = 0.88 + 0.16 * noise(size, 1730 + seed, 0.7) + 0.18 * (noise(size, 1740 + seed, 1.8) - 0.5)
    rgb = SAND * (light * grain * (0.93 + 0.14 * broad))[..., None]
    metal = np.full((size, size), -9.0)
    for machine in machines:
        metal = np.maximum(metal, machine)
    # Sand has drifted onto them unevenly.
    drifted = sand + 0.022 * (noise(size, 1750 + seed, 2.1) - 0.45)
    bare = smooth(0.0, 0.0035, metal - drifted)
    rust = 0.8 * smooth(0.55, 0.85, noise(size, 1760 + seed, 1.5))
    worn = blend(METAL * np.ones((size, size, 3)), RUST, rust) * (0.72 + 0.55 * noise(size, 1770 + seed, 0.9))[..., None]
    dusty = 0.30 + 0.70 * (1 - smooth(0.0, 0.018, metal - drifted))
    worn = blend(worn, SAND * 0.75, dusty * smooth(0.35, 0.75, noise(size, 1780 + seed, 1.4)))
    rgb = blend(rgb, worn, bare)
    height = np.maximum(sand, np.where(bare > 0, metal, -9.0))
    return np.clip(rgb * lit(height, 1.0)[..., None], 0, 1)


def ground(size=1024):
    """The terrain's four tiles, bottom left first: dunes over a dish and pipes, dunes over a hull and the frame of
    another, low and pale dunes, and coarse, dark sand on the shore."""
    tiles = [
        dunes(size, (1, -2), 0, 1.0, (dish(size, 0.70, 0.30, 0.4, (0.10, -0.12)), pipes(size, 0.36, 0.72, 0.5, (0.05, 0.0)) + 0.040)),
        dunes(size, (-1, -2), 1, 0.97, (deck(size, 0.33, 0.33, -0.35, (0.10, 0.08)) + 0.018, ribs(size, 0.66, 0.74, 0.35, (-0.05, 0.0)) + 0.044)),
        dunes(size, (1, -3), 2, 1.10, (), 0.6),
        dunes(size, (-1, -3), 3, 0.82, (), 0.5),
    ]
    return np.concatenate([cells([tiles[2:], tiles[:2]]), np.ones((2 * size, 2 * size, 1))], axis=2)


def film(size=256):
    """Plain sand, for the film over the ground that is still locked."""
    grain = 0.80 + 0.22 * noise(size, 1790, 0.8) + 0.25 * (noise(size, 1791, 1.8) - 0.5)
    return np.concatenate([np.clip(SAND * grain[..., None], 0, 1), np.ones((size, size, 1))], axis=2)


# The bed of the dried-out sea, in the colours it should have: the Haven's light does not reach it.
MUD = np.array([0.700, 0.440, 0.275])


def seabed(size=1024, lit_too=True):
    """What a sea leaves behind when it dries out: mud that has broken into plates, pale where salt has settled, and
    sand that still lies in the ripples of the waves. Seen from above. Tiles. With `lit_too` off, its colours alone and
    its height."""
    y, x = np.meshgrid(np.arange(size) / size, np.arange(size) / size, indexing="ij")
    jagged = [0.008 * (noise(size, seed, 1.6) - 0.5) for seed in (1811, 1812)]
    large = border(size, 13, 1813, x + jagged[0], y + jagged[1])
    small = border(size, 33, 1814, x + jagged[1], y + jagged[0])
    basin = swell(size, 1803, 2.6)
    rippled = smooth(0.55, 1.35, swell(size, 1806, 3.0) + 0.5 * (noise(size, 1805, 1.7) - 0.5))
    mud = 1 - rippled
    cracks = np.maximum(1 - smooth(0.0010, 0.0032, large), 0.45 * (1 - smooth(0.0006, 0.0018, small))) * mud
    # Low, even and wavy, unlike what the wind makes.
    waves = (0.5 + 0.5 * np.sin(2 * np.pi * (26 * y + 9 * x + 0.55 * swell(size, 1808, 5)))) * rippled
    salt = smooth(0.50, 0.95, noise(size, 1809, 2.1)) * smooth(0.002, 0.012, large) * mud
    height = 0.012 * basin + 0.0016 * waves - 0.0020 * cracks + 0.0030 * noise(size, 1818, 1.6)
    rgb = MUD * np.ones((size, size, 3))
    rgb = blend(rgb, [0.660, 0.385, 0.225], rippled)
    rgb = blend(rgb, [0.600, 0.355, 0.215], 0.7 * smooth(0.2, 1.6, -basin))
    rgb = blend(rgb, [0.820, 0.600, 0.420], 0.55 * salt)
    rgb = blend(rgb, [0.270, 0.140, 0.085], 0.62 * cracks)
    rgb = rgb * (0.88 + 0.14 * noise(size, 1819, 0.8) + 0.14 * (noise(size, 1820, 1.8) - 0.5))[..., None]
    return np.clip(rgb * (0.25 + 0.75 * lit(height, 1.0))[..., None], 0, 1) if lit_too else (rgb, height)


# Where the crashed craft lies, as in src/mod/features/haven_theme.cc, and how much of the sea its picture covers: its
# middle by x and z, its width, and that of the seabed's tiles, all in the game's units.
CRASH, CRASH_WIDTH, SEA_TILE = (4700.0, 2450.0), 2000.0, 3000.0


def crash(size=1024):
    """One crashed craft in the dried mud, seen from above: a hull like those under the dunes, broken open at the stern,
    with a wing torn off and the furrow it ploughed. It lies on the seabed of that very place, and fades into it. The bed is `kHavenSeabedSteps` in that file, which darkens it with its depth."""
    rgb, height = seabed(1024, False)
    down, right = np.meshgrid((np.arange(size) + 0.5) / size - 0.5, (np.arange(size) + 0.5) / size - 0.5, indexing="ij")
    # The texture's bottom left is at the origin, and z grows towards its top.
    across = ((CRASH[0] + right * CRASH_WIDTH) / SEA_TILE) % 1
    along = (1 - (CRASH[1] - down * CRASH_WIDTH) / SEA_TILE) % 1
    row, column = (along * 1024).astype(int) % 1024, (across * 1024).astype(int) % 1024
    rgb, height = soft3(rgb[row, column]), soft(np.pad(height[row, column], 32, "edge"), 0.0012)[32:-32, 32:-32] * SEA_TILE / CRASH_WIDTH
    # u runs along the craft towards its nose, and v to its side.
    turn = np.radians(-72)
    y0, x0 = down + 0.10, right - 0.02
    u, v = np.cos(turn) * x0 + np.sin(turn) * y0, np.cos(turn) * y0 - np.sin(turn) * x0
    rough = noise(size, 1830, 1.6) - 0.5

    # The furrow, with the mud it threw up on both sides and in front of the nose.
    trail = smooth(-0.62, -0.30, u) * (1 - smooth(0.20, 0.30, u))
    wide = 0.062 + 0.020 * rough
    furrow = trail * (1 - smooth(0.6 * wide, wide, np.abs(v)))
    banks = trail * np.exp(-(((np.abs(v) - 1.35 * wide) / 0.024) ** 2)) * (0.6 + 1.6 * np.clip(rough + 0.4, 0, 1))
    heap = np.exp(-(((u - 0.315) / 0.035) ** 2) - (v / 0.085) ** 2)
    height = height - 0.016 * furrow + 0.018 * banks + 0.028 * heap + 0.010 * (banks + heap) * rough
    fresh = np.clip(furrow + banks + heap, 0, 1)
    rgb = blend(rgb, blend(np.array([0.560, 0.320, 0.185]) * np.ones((size, size, 3)), MUD, noise(size, 1831, 1.3)), 0.85 * smooth(0.1, 0.6, fresh))

    metal = np.full((size, size), -9.0)

    def add(inside, high):
        nonlocal metal
        metal = np.where(inside, np.maximum(metal, high), metal)

    # The hull: round, with plates, a ridge, a cockpit and hatches. Its stern is torn off along a ragged line.
    torn = -0.13 + 0.05 * np.sin(38 * v + 1) + 0.04 * rough
    beam = 0.074 * np.sqrt(np.clip(1 - (np.clip(u + 0.02, 0, None) / 0.30) ** 2.2, 0, 1)) * (0.86 + 0.14 * smooth(-0.2, 0.05, u))
    share = np.clip(np.abs(v) / np.maximum(beam, 1e-6), 0, 1)
    hull = 0.012 + 0.040 * np.sqrt(1 - share**2) - 0.055 * np.clip(u, 0, None)
    hull = hull - 0.0035 * np.maximum(seam(u, 0.052, 0.0024), seam(v + 0.011, 0.034, 0.0024))
    hull += 0.007 * (1 - smooth(0.008, 0.011, np.abs(v))) * (u < 0.09)
    hatch = np.hypot(u + 0.045, v - 0.030)
    hull += 0.006 * (1 - smooth(0.003, 0.005, np.abs(hatch - 0.017))) - 0.006 * (1 - smooth(0.011, 0.014, hatch))
    window = np.hypot((u - 0.165) / 0.045, v / 0.026) < 1
    hull -= 0.006 * window
    body = (share < 1) & (u > torn) & (u < 0.28)
    add(body, hull)
    # Behind the tear, the frame is bare: a keel and ribs.
    add((np.abs(v) < 0.006) & (u > -0.31) & (u <= torn), 0.014)
    for number in range(6):
        at, reach = -0.155 - 0.028 * number, 0.070 - 0.006 * number
        add((np.abs(u - at + 1.4 * v**2) < 0.0045) & (np.abs(v) < reach), 0.010 + 2.6 * v**2)
    # One wing is still on. The other lies behind it, where it broke off.
    def wing(a, b, lift):
        inside = (b > 0) & (b < 0.20) & (a < 0.055 - 0.42 * b) & (a > -0.095 - 0.10 * b)
        high = 0.020 + lift - 0.035 * b - 0.0035 * np.maximum(seam(a + 0.42 * b, 0.040, 0.0024), seam(b, 0.050, 0.0024))
        high += 0.007 * (1 - smooth(0.004, 0.006, np.abs(a - 0.045 + 0.42 * b))) - 0.005 * ((np.abs(a + 0.045) < 0.020) & (np.abs(b - 0.11) < 0.05)) * seam(b, 0.011, 0.006)
        return inside, high

    add(*wing(u, v - 0.055, 0.004))
    c, w = np.cos(0.9), np.sin(0.9)
    add(*wing(c * (u + 0.20) + w * (v + 0.155), -(c * (v + 0.155) - w * (u + 0.20)), 0.0))
    # Two engines: one in place, and one that rolled away.
    for eu, ev, spin in ((-0.075, 0.094, 0.05), (-0.36, 0.150, 1.0)):
        a, b = np.cos(spin) * (u - eu) + np.sin(spin) * (v - ev), np.cos(spin) * (v - ev) - np.sin(spin) * (u - eu)
        thick = 0.021 * (1 + 0.16 * seam(a, 0.035, 0.006))
        add((np.abs(b) < thick) & (np.abs(a) < 0.062), 0.012 + np.sqrt(np.clip(thick**2 - b**2, 0, None)))
    # Plates all along the way.
    rng = np.random.default_rng(1835)
    for _ in range(22):
        pu, pv, spin, long, high = rng.uniform(-0.55, 0.10), rng.normal(0, 0.13), rng.uniform(0, 3.1), rng.uniform(0.005, 0.016), rng.uniform(0.004, 0.011)
        a, b = np.cos(spin) * (u - pu) + np.sin(spin) * (v - pv), np.cos(spin) * (v - pv) - np.sin(spin) * (u - pu)
        add((np.abs(a) < long) & (np.abs(b) < 0.6 * long * (1 + 0.5 * np.sign(a))), high + 0.3 * a)

    # Sand has blown onto it since, as on the machines under the dunes.
    drifted = height - soft(np.pad(height, 32, "edge"), 0.02)[32:-32, 32:-32] + 0.026 * (noise(size, 1836, 2.0) - 0.42)
    bare = smooth(0.0, 0.0030, metal - drifted)
    worn = blend(METAL * 1.9 * np.ones((size, size, 3)), RUST * 1.8, 0.8 * smooth(0.50, 0.85, noise(size, 1837, 1.5)))
    worn = worn * (0.70 + 0.55 * noise(size, 1838, 0.9))[..., None]
    worn = blend(worn, [0.050, 0.055, 0.060], 0.75 * (window & body))
    # Burnt around the tear.
    worn = worn * (1 - 0.55 * np.exp(-(((u + 0.13) / 0.05) ** 2)))[..., None]
    worn = blend(worn, MUD * 0.85, (0.25 + 0.75 * (1 - smooth(0.0, 0.016, metal - drifted))) * smooth(0.35, 0.80, noise(size, 1839, 1.5)))
    soot = np.exp(-(((u + 0.20) / 0.13) ** 2) - (v / 0.10) ** 2) * noise(size, 1840, 1.6)
    rgb = blend(blend(rgb, [0.200, 0.115, 0.075], 0.55 * soot), worn, bare)
    height = np.where(bare > 0, np.maximum(height, metal), height)
    # Only what the crash has changed, so that the waterlines of the bed go on around it.
    touched = np.maximum.reduce([smooth(0.05, 0.4, fresh), 0.8 * soot, (metal > -1).astype(float)])
    shown = np.maximum(bare, smooth(0.06, 0.55, soft(np.pad(touched, 32, "edge"), 0.012)[32:-32, 32:-32] + 0.25 * touched))
    shown *= 1 - smooth(0.44, 0.495, np.maximum(np.abs(down), np.abs(right)))
    # About as dark as the bed is there.
    return picture(shown, np.clip(rgb * 0.88 * (0.25 + 0.75 * lit(height, 1.0))[..., None], 0, 1))


def soft3(rgb):
    """The colours without the steps between texels of a picture that has been enlarged."""
    return np.stack([soft(np.pad(rgb[..., part], 32, "edge"), 0.0009)[32:-32, 32:-32] for part in range(3)], axis=2)


def soft(field, reach):
    """The field, blurred over `reach` of its size. Tiles."""
    size = len(field)
    fx, fy = np.meshgrid(np.fft.fftfreq(size) * size, np.fft.fftfreq(size) * size)
    return np.fft.ifft2(np.fft.fft2(field) * np.exp(-2 * (np.pi * reach) ** 2 * (fx**2 + fy**2))).real


def sandstorm(size=1024):
    """A sheet of blown dust, seen from above: clouds that fold into themselves, thin between them. Tiles. The mod
    slides several over each other. It has no hard edges, no streaks and no grains: those look like rock, rain and snow."""
    def centred(seed, falloff):
        return noise(size, seed, falloff) - 0.5

    # Each field is pushed around by the one before, which makes the curls.
    ax, ay = centred(1901, 2.6), centred(1902, 2.6)
    bx, by = carried(centred(1903, 2.3), 0.16 * ax, 0.16 * ay), carried(centred(1904, 2.3), 0.16 * ax, 0.16 * ay)
    dust = carried(noise(size, 1905, 1.95), 0.20 * bx, 0.20 * by)
    dust = 0.68 * dust + 0.20 * carried(1 - 2 * np.abs(centred(1906, 1.8)), 0.24 * bx, 0.24 * by)
    dust += 0.12 * carried(noise(size, 1907, 1.35), 0.10 * bx, 0.10 * by)
    # Light falls in from the sun's side, and gets lost where much dust lies in its way.
    broad = soft(dust, 0.004)
    away = sum(np.roll(broad, (-round(size * 0.94 * far), -round(size * 0.33 * far)), (0, 1)) for far in (0.012, 0.025, 0.045)) / 3
    light = np.clip(0.50 + 3.0 * (broad - away), 0, 1)
    rgb = blend(np.array([0.400, 0.225, 0.125]) * np.ones((size, size, 3)), [0.930, 0.660, 0.430], 0.65 * light + 0.35 * smooth(0.2, 0.9, dust))
    rgb = blend(rgb, [0.560, 0.345, 0.205], 0.6 * smooth(0.0, 0.35, np.abs(bx)))
    rgb = rgb * (0.94 + 0.12 * noise(size, 1908, 0.9))[..., None]
    return picture(0.26 + 0.70 * smooth(0.22, 0.78, dust), np.clip(rgb, 0, 1))


# --- Models ---

PICTURES = ("strata", "rock", "bark", "metal")


def write_textures(out, size=256):
    x, y = grid(size)
    up = (1 - y) / 2
    level = up * 9 + 0.9 * (noise(size, 1600, 2.0) - 0.5)
    shades = np.random.default_rng(1601).uniform(0.55, 1.35, 16)
    band = np.interp(level + 2, np.arange(16), shades)
    strata = blend(CLAY * 1.15 * np.ones((size, size, 3)), SAND, smooth(0.8, 1.2, band)) * (0.75 + 0.35 * noise(size, 1602, 1.0) + 0.15 * band)[..., None]
    rock = SAND * (0.75 + 0.45 * noise(size, 1603, 1.2))[..., None]
    bark = np.array([0.23, 0.16, 0.11]) * (0.7 + 0.35 * np.cos(10 * np.pi * x) + 0.4 * noise(size, 1604, 1.0))[..., None]
    plates = np.maximum(seam(x, 0.5, 0.03), seam(y + 0.25 * np.sign(np.sin(2 * np.pi * x)), 0.5, 0.03))
    metal = blend(METAL * 1.5 * np.ones((size, size, 3)), RUST * 1.2, 0.7 * smooth(0.55, 0.85, noise(size, 1605, 1.6)))
    metal = metal * ((0.7 + 0.6 * noise(size, 1606, 1.0)) * (1 - 0.55 * plates))[..., None]
    metal = blend(metal, SAND, 0.75 * smooth(0.55, 0.85, noise(size, 1607, 1.8)))
    none = np.zeros((size, size))
    write_atlas(out, "desert", [(strata, none), (rock, none), (bark, none), (metal, none)])


def hoodoos(seed):
    """Pillars that the wind has worn thin below their caps, on a mound."""
    rng, model = np.random.default_rng(seed), Model(PICTURES)
    model.tube([(0, -0.05, 0), (0, 0.10, 0), (0, 0.20, 0)], [0.98, 0.72, 0.30], "rock", 11, 1 + rng.uniform(-0.14, 0.14, 11))
    places = [(0.0, 0.05, 1.0)]
    for i in range(4):
        angle, away = i * np.pi / 2 + rng.uniform(-0.45, 0.45), rng.uniform(0.40, 0.66)
        places.append((np.cos(angle) * away, np.sin(angle) * away, rng.uniform(0.30, 0.68)))
    for x, z, size in places:
        height, wide = 2.3 * size * rng.uniform(0.85, 1.1), 0.15 + 0.17 * size
        shape = ((-0.02, 1.25), (0.16, 1.0), (0.38, 0.72), (0.55, 0.80), (0.68, 0.52), (0.78, 0.58), (0.84, 0.98), (0.94, 0.90), (1.0, 0.45))
        lean = rng.uniform(-0.12, 0.12, 2) * size
        model.tube([(x + lean[0] * y, y * height, z + lean[1] * y) for y, _ in shape],
                   [wide * r * rng.uniform(0.92, 1.08) for _, r in shape], "strata", 9, 1 + rng.uniform(-0.16, 0.16, 9))
    return model.finished()


def mound(model, rng):
    model.tube([(0, -0.05, 0), (0, 0.10, 0), (0, 0.24, 0)], [1.0, 0.80, 0.25], "rock", 12, 1 + rng.uniform(-0.12, 0.12, 12))


def wreck(kind):
    """What still sticks out of the sand: the ribs of a hull, a fallen engine, or a mast with a dish."""
    rng, model = np.random.default_rng(1640 + kind), Model(PICTURES)
    mound(model, rng)
    if kind == 1:
        for i in range(5):
            z, high = -0.68 + 0.34 * i, (0.75, 1.15, 1.35, 1.10, 0.62)[i]
            for side in (-1, 1):
                # Some have broken off.
                end = 0.45 if (i, side) in ((1, 1), (4, -1)) else 1.0
                line = [(side * 0.62 * np.cos(a) , high * np.sin(a) - 0.05, z + 0.06 * a) for a in np.linspace(0, end * 1.35, 6)]
                model.tube(line, np.linspace(0.075, 0.045, 6), "metal", 5)
        model.tube([(0, 0.18, -0.85), (0, 0.26, 0), (0, 0.16, 0.80)], [0.09, 0.10, 0.08], "metal", 6)
    elif kind == 2:
        model.tube([(-0.80, 0.02, -0.1), (-0.50, 0.20, -0.05), (0.15, 0.55, 0.05), (0.46, 0.72, 0.10), (0.52, 0.75, 0.10)],
                   [0.30, 0.38, 0.42, 0.36, 0.30], "metal", 10)
        for at, high in ((-0.2, 0.36), (0.12, 0.535)):
            model.tube([(at, high, 0), (at + 0.10, high + 0.055, 0.01)], [0.47, 0.47], "metal", 10)
        model.box((-0.15, 0.72, 0.0), (0.30, 0.20, 0.03), "metal", 0.1, 0.55)
        model.box((0.62, 0.12, -0.50), (0.16, 0.12, 0.13), "metal", 0.6)
    else:
        lean = np.array([0.30, 1.0, 0.12])
        model.tube([lean * h for h in (-0.05, 0.9, 1.75)], [0.12, 0.09, 0.05], "metal", 6)
        for h, wide in ((0.75, 0.36), (1.15, 0.26)):
            model.tube([lean * h + [-wide, 0.08, 0.1], lean * h + [wide, -0.08, -0.1]], [0.035, 0.035], "metal", 4)
        model.tube([(-0.52, 0.16, -0.30), (-0.50, 0.24, -0.28), (-0.40, 0.46, -0.18)], [0.10, 0.18, 0.46], "metal", 11)
        model.box((0.38, 0.16, 0.52), (0.22, 0.16, 0.14), "metal", -0.4, 0.8)
    return model.finished(1.25)


def shrub(seed):
    """A dry shrub: bare, crooked branches with a few tufts at their ends."""
    rng, model = np.random.default_rng(seed), Model(PICTURES)

    def branch(foot, way, length, radius, depth):
        middle = foot + way * length * 0.5 + rng.normal(0, 0.07 * length, 3)
        tip = foot + way * length + rng.normal(0, 0.05 * length, 3)
        model.tube([foot, middle, tip], [radius, 0.8 * radius, 0.55 * radius if depth else 0.0], "bark", 5 if depth > 1 else 3, closed=False)
        if not depth:
            for _ in range(3):
                out = rng.normal(0, 1, 3)
                out, side = out / np.linalg.norm(out), rng.normal(0, 1, 3)
                model.face([tip, tip + out * 0.17 + side * 0.03, tip + out * 0.15 - side * 0.03], ((0.5, 0), (0, 1), (1, 1)), "rock")
            return
        for _ in range(3):
            turned = way + rng.normal(0, 0.52, 3) + [0, 0.12, 0]
            start = middle if rng.random() < 0.35 else tip
            branch(start, turned / np.linalg.norm(turned), length * rng.uniform(0.58, 0.78), radius * 0.55, depth - 1)

    for i in range(4):
        angle = i * np.pi / 2 + rng.uniform(-0.5, 0.5)
        way = np.array([0.62 * np.cos(angle), 1.0, 0.62 * np.sin(angle)])
        branch(np.array([0.06 * np.cos(angle), -0.04, 0.06 * np.sin(angle)]), way / np.linalg.norm(way), rng.uniform(0.55, 0.80), 0.055, 2)
    for _ in range(4):
        angle, away, size = rng.uniform(0, 6.28), rng.uniform(0.35, 0.8), rng.uniform(0.06, 0.14)
        x, z = np.cos(angle) * away, np.sin(angle) * away
        model.tube([(x, -0.03, z), (x, size * 0.7, z), (x, size * 1.1, z)], [size, 0.8 * size, 0.0], "rock", 6, 1 + rng.uniform(-0.2, 0.2, 6))
    corners, uv = model.finished()
    return corners, uv


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    write_dds(OUT / "seabed.dds", np.concatenate([seabed(), np.ones((1024, 1024, 1))], axis=2))
    write_dds(OUT / "crash.dds", crash())
    write_dds(OUT / "dunes.dds", ground())
    write_dds(OUT / "sand_film.dds", film())
    write_dds(OUT / "sandstorm.dds", sandstorm())
    write_textures(OUT)
    for number in range(1, 3):
        write_mesh(OUT / f"hoodoos_{number}.mesh", *hoodoos(1620 + number))
    for number in range(1, 4):
        write_mesh(OUT / f"wreck_{number}.mesh", *wreck(number))
        write_mesh(OUT / f"shrub_{number}.mesh", *shrub(1630 + number))
    files = sorted(OUT.iterdir())
    print(f"Wrote {len(files)} files, {sum(file.stat().st_size for file in files) // 1024} KB, to {OUT}")


if __name__ == "__main__":
    main()
