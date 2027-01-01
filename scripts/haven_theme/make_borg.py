#!/usr/bin/env python3
"""Generates the files of the Haven's Borg theme, which are built into the mod: assets/haven_borg.

Everything is made from numbers. Nothing here reads or contains the game's artwork.
"""

from pathlib import Path

import numpy as np

from make_winter import noise, picture, smooth, write_dds, write_mesh
from shapes import Model, blend, cells, grid, write_atlas

OUT = Path(__file__).resolve().parents[2] / "assets/haven_borg"

# The Haven's light makes them much brighter.
METAL = np.array([0.070, 0.078, 0.076])
RUST = np.array([0.095, 0.066, 0.046])
GREEN = np.array([0.10, 0.95, 0.22])


class Machinery:
    """A surface as on a Borg ship: dark panels of very different sizes with deep gaps between them, some of them full of
    small parts, bundles of conduits that run on from tile to tile, and few, small lights in rows. Tiles."""

    def __init__(self, size, seed, largest=0.36, dark=0.25, bundles=(1, 1), lit=1.0):
        self.size, self.unit = size, size / 1024
        self.rng = np.random.default_rng(seed)
        self.shade = np.full((size, size), 0.12)
        self.glow = np.zeros((size, size))
        self.largest, self.dark, self.lit = largest * size, dark, lit
        self.split(0, 0, size, size)
        for axis, count in enumerate(bundles):
            for i in range(count):
                self.bundle(axis, (i + self.rng.uniform(0.2, 0.8)) / count)

    def px(self, length):
        return max(int(round(length * self.unit)), 1)

    def block(self, left, top, wide, tall, shade, edge=3):
        """A raised plate, lit from the top left."""
        edge = self.px(edge)
        if wide <= 2 * edge or tall <= 2 * edge:
            return
        part = self.shade[top : top + tall, left : left + wide]
        part[:] = 0.45 * shade
        part[: -edge, : -edge] = 1.7 * shade
        part[edge:-edge, edge:-edge] = shade

    def split(self, left, top, wide, tall):
        rng = self.rng
        long, short = max(wide, tall), min(wide, tall)
        if long > self.largest or (long > 0.45 * self.largest and rng.random() < 0.55) or long > 3.2 * short:
            cut = int(long * rng.uniform(0.3, 0.7))
            if wide >= tall:
                self.split(left, top, cut, tall)
                self.split(left + cut, top, wide - cut, tall)
            else:
                self.split(left, top, wide, cut)
                self.split(left, top + cut, wide, tall - cut)
            return
        gap = self.px(rng.choice([4, 5, 9]))
        self.panel(left + gap, top + gap, wide - 2 * gap, tall - 2 * gap)

    def panel(self, left, top, wide, tall):
        rng, px = self.rng, self.px
        if rng.random() < self.dark:  # a hole, with a light far down here and there
            if rng.random() < 0.5:
                self.lights(left + px(16), top + tall // 2, wide - px(32), 6, 0.6)
            return
        shade = rng.choice([0.55, 0.8, 1.1, 1.7], p=[0.3, 0.35, 0.25, 0.1])
        self.block(left, top, wide, tall, shade, 4)
        kind = rng.choice(["parts", "slats", "strip", "hatch", "plain"], p=[0.38, 0.17, 0.15, 0.13, 0.17])
        rim = px(16)
        left, top, wide, tall = left + rim, top + rim, wide - 2 * rim, tall - 2 * rim
        if min(wide, tall) < px(34):
            return
        if kind == "parts":
            self.shade[top : top + tall, left : left + wide] = 0.22
            self.parts(left, top, wide, tall)
        elif kind == "slats":
            along = wide >= tall
            for at in range(0, (wide if along else tall) - px(8), px(18)):
                if along:
                    self.block(left + at, top, px(12), tall, 0.8 * shade + 0.25, 2)
                    self.shade[top : top + tall, left + at + px(12) : left + at + px(18)] = 0.12
                else:
                    self.block(left, top + at, wide, px(12), 0.8 * shade + 0.25, 2)
                    self.shade[top + at + px(12) : top + at + px(18), left : left + wide] = 0.12
        elif kind == "strip":
            middle, high = top + tall // 2, px(30)
            self.shade[middle - high // 2 : middle + high // 2, left : left + wide] = 0.10
            self.lights(left + px(8), middle, wide - px(16), 12, 1.0)
        elif kind == "hatch":
            y, x = np.mgrid[top : top + tall, left : left + wide]
            away = np.hypot(x - left - wide / 2, y - top - tall / 2) / (min(wide, tall) / 2)
            part, light = self.shade[top : top + tall, left : left + wide], self.glow[top : top + tall, left : left + wide]
            rings = np.array([0.15, 1.3, 0.9, 0.2, 1.1, 0.7, 0.15])[np.clip(away * 6.5, 0, 6).astype(int)]
            part[away < 1] = (rings * max(shade, 0.7))[away < 1]
            turn = np.arctan2(y - top - tall / 2, x - left - wide / 2)
            ring = (np.abs(away - 0.54) < 0.06) & (np.sin(6 * turn) > -0.55)
            if rng.random() < 0.6:
                light[ring] = 0.85 * self.lit

    def parts(self, left, top, wide, tall):
        """Small blocks, ribs and gaps, of any size and direction."""
        rng, px = self.rng, self.px
        if max(wide, tall) > px(96) or (max(wide, tall) > px(44) and rng.random() < 0.6):
            cut = int(max(wide, tall) * rng.uniform(0.25, 0.75))
            if wide >= tall:
                self.parts(left, top, cut, tall)
                self.parts(left + cut, top, wide - cut, tall)
            else:
                self.parts(left, top, wide, cut)
                self.parts(left, top + cut, wide, tall - cut)
            return
        wide, tall, kind = wide - px(5), tall - px(5), rng.random()
        if min(wide, tall) < px(7):
            return
        if kind < 0.52:
            self.block(left, top, wide, tall, rng.uniform(0.4, 1.9), 2)
        elif kind < 0.82:  # ribs, along the longer side
            for at in range(0, min(wide, tall) - px(5), px(11)):
                if wide >= tall:
                    self.shade[top + at : top + at + px(6), left : left + wide] = 1.5
                else:
                    self.shade[top : top + tall, left + at : left + at + px(6)] = 1.5
        elif kind < 0.90:
            high = min(tall, px(12))
            self.glow[top : top + high, left : left + min(wide, px(34))] = 0.8 * self.lit

    def lights(self, left, middle, wide, high, power):
        """A row of small lights, some of them out."""
        step, high = self.px(self.rng.choice([16, 22])), self.px(high)
        for x in range(left, left + wide - step, step):
            if self.rng.random() < 0.8:
                self.glow[middle - high // 2 : middle - high // 2 + high, x : x + int(0.62 * step)] = power * self.lit

    def bundle(self, axis, at):
        """Conduits side by side that bend by 45 degrees and back. One or two of them carry light."""
        rng, size = self.rng, self.size
        along, across = np.meshgrid(np.arange(size), np.arange(size))
        first, bend = rng.uniform(0.1, 0.3) * size, rng.choice([-1, 1]) * rng.uniform(0.08, 0.16) * size
        back = rng.uniform(0.6, 0.75) * size
        middle = at * size + np.sign(bend) * (np.clip(along - first, 0, abs(bend)) - np.clip(along - back, 0, abs(bend)))
        apart, count = self.px(20), int(rng.integers(3, 6))
        far = (across - middle + size / 2) % size - size / 2 + apart * count / 2
        lane, inside = np.floor(far / apart), (far > -0.4 * apart) & (far < apart * (count + 0.4))
        offset = np.abs(far / apart - lane - 0.5) * 2  # 0 in the middle of a conduit, 1 between two
        shade = np.where(inside & (lane >= 0) & (lane < count), np.where(offset < 0.62, 1.5 - 1.3 * offset, 0.08), 0.08)
        carries = rng.permutation(count)[: 1 + (count > 4)]
        glow = np.where(inside & np.isin(lane, carries), 0.42 * self.lit * (1 - smooth(0.14, 0.34, offset)), 0.0)
        if axis:
            inside, shade, glow = inside.T, shade.T, glow.T
        self.shade = np.where(inside, shade, self.shade)
        self.glow = np.where(inside, glow, self.glow)

    def finished(self, seed):
        """The colour, and how brightly it glows."""
        size = self.size
        wear = 0.70 + 0.6 * noise(size, seed, 1.2)
        rust = 0.7 * smooth(0.55, 0.8, noise(size, seed + 1, 1.8))
        rgb = blend(np.broadcast_to(METAL, (size, size, 3)), RUST, rust) * (self.shade * wear)[..., None]
        # The light spills onto what is around it.
        away = np.fft.fftfreq(size) * size
        soft = np.zeros((size, size))
        for reach, share in ((9, 0.55), (30, 0.55)):
            blur = np.exp(-((away / (reach * self.unit)) ** 2))
            blur = np.outer(blur, blur) / blur.sum() ** 2
            soft += share * np.fft.ifft2(np.fft.fft2(self.glow) * np.fft.fft2(blur)).real
        light = np.clip(self.glow + soft, 0, 1)
        rgb = rgb * (1 + 5 * soft[..., None] * GREEN) * (1 - light[..., None]) + GREEN * light[..., None]
        return np.clip(rgb + 0.30 * (smooth(0.8, 1.0, self.glow) ** 2)[..., None], 0, 1), self.glow


def ground(size=1024):
    """The terrain's four tiles, bottom left first: panels, panels with more conduits, wide plates, and the shore.
    src/mod/haven/snow.cc also takes the first for the plating on buildings."""
    tiles = [Machinery(size, 900, 0.36, 0.16, (1, 1)).finished(901),
             Machinery(size, 910, 0.30, 0.20, (2, 1)).finished(911),
             Machinery(size, 920, 0.50, 0.06, (0, 1), 0.7).finished(921),
             Machinery(size, 930, 0.36, 0.40, (2, 0), 0.8).finished(931)]
    tiles = [rgb * bright for (rgb, _), bright in zip(tiles, (1.0, 1.0, 1.25, 0.8))]
    return np.concatenate([np.clip(cells([tiles[2:], tiles[:2]]), 0, 1), np.ones((2 * size, 2 * size, 1))], axis=2)


def depths(size=1024):
    """What lies where the sea was: machinery far below, mostly dark, with long conduits for the current. Tiles."""
    rgb, _ = Machinery(size, 942, 0.24, 0.45, (2, 3), 1.2).finished(943)
    return np.clip(rgb * [0.62, 0.80, 0.70], 0, 1)


def haze(size=256):
    """Four clouds of green haze, in the layout of the fog's own."""
    x, y = grid(size)
    clouds = []
    for seed in range(4):
        body = 1 - smooth(0.20, 0.85, np.hypot(x, y) + 0.55 * (noise(size, 950 + seed, 1.7) - 0.5))
        billows = np.abs(noise(size, 960 + seed, 1.5) - 0.5) * 2
        rgb = blend(np.broadcast_to([0.07, 0.17, 0.10], (size, size, 3)), [0.18, 0.72, 0.28], 0.85 * billows**2)
        alpha = 0.95 * body * (0.55 + 0.45 * noise(size, 970 + seed, 1.4)) * (1 - smooth(0.8, 0.98, np.hypot(x, y)))
        clouds.append(picture(alpha, rgb))
    return cells([clouds[:2], clouds[2:]])


HALO, ARC, GROUND_LIGHT = (0.12, 1.0, 0.28), (0.85, 1.0, 0.88), (0.45, 1.0, 0.55)


def plasma(size=256):
    """Three branching arcs of plasma, which run top to bottom, and at the top right their glow on the ground."""
    x, y = grid(size)

    def arc(rng, start, end, spread, steps=6):
        """Points from start to end, each half of the way displaced again."""
        points = np.array([start, end])
        for _ in range(steps):
            middle = (points[1:] + points[:-1]) / 2
            middle[:, 0] += rng.normal(0, spread, len(middle))
            points = np.insert(points, np.arange(1, len(points)), middle, axis=0)
            spread *= 0.55
        return points

    def near(points):
        """How far each texel is from a line through the points."""
        distance = np.full((size, size), np.inf)
        for (ax, ay), (bx, by) in zip(points[:-1], points[1:]):
            dx, dy = bx - ax, by - ay
            along = np.clip(((x - ax) * dx + (y - ay) * dy) / max(dx * dx + dy * dy, 1e-9), 0, 1)
            distance = np.minimum(distance, np.hypot(x - ax - along * dx, y - ay - along * dy))
        return distance

    fade = (1 - smooth(0.80, 0.98, np.abs(x))) * (1 - smooth(0.90, 1.0, np.abs(y)))
    parts = []
    for seed in range(3):
        rng = np.random.default_rng(760 + seed)
        trunk = arc(rng, (rng.uniform(-0.25, 0.25), -0.97), (rng.uniform(-0.15, 0.15), 0.95), 0.16)
        distance = near(trunk)
        for start in rng.choice(np.arange(10, 50), 4, replace=False):
            tip = trunk[start] + [rng.choice([-1, 1]) * rng.uniform(0.25, 0.6), rng.uniform(0.2, 0.55)]
            distance = np.minimum(distance, near(arc(rng, trunk[start], tip, 0.08, 4)) * 1.6 + 0.004)
        core = 1 - smooth(0.008, 0.028, distance)
        halo = 0.75 * np.exp(-distance / 0.07) + 0.22 * np.exp(-((distance / 0.30) ** 2))
        alpha = np.clip(np.maximum(core, halo), 0, 1) * fade
        parts.append(picture(alpha, blend(np.broadcast_to(HALO, (size, size, 3)), ARC, core)))
    radius = np.hypot(x, y)
    glow = 0.8 * np.exp(-((radius / 0.42) ** 2)) * (1 - smooth(0.75, 0.98, radius))
    parts.append(picture(glow, blend(np.broadcast_to(HALO, (size, size, 3)), GROUND_LIGHT, glow)))
    return cells([[parts[2], parts[3]], parts[:2]])


def sprites(size=128):
    """What rises from the machines, and from the growth and the sea of the other themes, for the mod to colour. From the
    bottom left: a glowing speck, a puff, another puff, and nothing."""
    x, y = grid(size)
    radius = np.hypot(x, y)
    edge = 1 - smooth(0.75, 0.97, radius)
    white = np.ones((size, size, 3))
    speck = np.clip(1 - smooth(0.08, 0.30, radius) + 0.55 * np.exp(-((radius / 0.42) ** 2)), 0, 1) * edge
    puffs = []
    for seed in (770, 780):
        body = 1 - smooth(0.25, 0.90, radius + 0.55 * (noise(size, seed, 1.7) - 0.5))
        shade = 0.55 + 0.45 * noise(size, seed + 1, 1.5)
        puffs.append(picture(body * (0.65 + 0.35 * noise(size, seed + 2, 1.4)) * edge, white * shade[..., None]))
    empty = picture(np.zeros((size, size)), white)
    return cells([[puffs[1], empty], [picture(speck, white), puffs[0]]])


# --- Models ---

PICTURES = ("panel", "plate", "light", "dark")


def write_textures(out, size=256):
    x, y = grid(size)
    panel, glow = Machinery(size, 1003, 0.42, 0.10, (0, 1)).finished(1001)
    plate, _ = Machinery(size, 1010, 0.60, 0.0, (0, 0), 0.0).finished(1011)
    beam = 0.65 + 0.35 * np.cos(np.pi * x) * (0.8 + 0.2 * np.sin(9 * np.pi * y))
    light = np.array([0.22, 1.0, 0.36]) * beam[..., None]
    write_atlas(out, "borg", [(panel, glow), (1.5 * plate, np.zeros((size, size))), (light, beam),
                              (0.5 * plate, np.zeros((size, size)))])


def node(seed):
    """A squat machine of many blocks around a glowing core."""
    rng, model = np.random.default_rng(seed), Model(PICTURES)
    model.box((0, 0.05, 0), (0.70, 0.09, 0.70), "plate", 0.4, 0.92)
    model.box((0, 0.22, 0), (0.50, 0.10, 0.50), "dark", 0.4, 0.95)
    height = rng.uniform(1.25, 1.6)
    model.tube([(0, 0.2, 0), (0, height, 0)], [0.17, 0.14], "light", 8)
    for i in range(4):
        turn = 0.4 + i * np.pi / 2
        tall = height * rng.uniform(0.70, 1.02)
        way = np.array([np.sin(turn), 0, np.cos(turn)])
        model.box(way * 0.34 + [0, 0.2 + tall / 2, 0], (0.15, tall / 2, 0.12), "panel", turn, 0.80, "plate")
        for _ in range(3):
            at = way * rng.uniform(0.40, 0.52) + [0, rng.uniform(0.25, 0.2 + 0.8 * tall), 0]
            model.box(at, rng.uniform(0.05, 0.12, 3), str(rng.choice(["plate", "dark", "panel"])), turn)
    model.box((0, height + 0.05, 0), (0.24, 0.07, 0.24), "plate", 0.4, 0.7)
    for _ in range(6):
        angle, away = rng.uniform(0, 6.28), rng.uniform(0.62, 0.86)
        half = rng.uniform((0.06, 0.06, 0.06), (0.14, 0.22, 0.14))
        model.box((np.cos(angle) * away, half[1] - 0.02, np.sin(angle) * away), half, "panel", rng.uniform(0, 1.5), 0.9, "dark")
    return model.finished()


def pylon(seed):
    """A tall mast with arms, and conduits that run down from it."""
    rng, model = np.random.default_rng(seed), Model(PICTURES)
    height = rng.uniform(2.7, 3.2)
    model.box((0, 0.10, 0), (0.42, 0.14, 0.42), "plate", 0.3, 0.8)
    model.box((0, 0.2 + height / 2, 0), (0.20, height / 2, 0.20), "panel", 0.3, 0.42)
    for i in range(3):
        level, turn = height * (0.42 + 0.22 * i), 0.3 + rng.integers(2) * np.pi / 2
        reach = 0.52 - 0.11 * i
        model.box((0, level, 0), (reach, 0.05, 0.08), "plate", turn)
        for side in (-1, 1):
            tip = np.array([np.cos(turn) * reach * side, level, -np.sin(turn) * reach * side])
            model.box(tip, (0.07, 0.17, 0.10), "dark", turn)
            model.box(tip + [0, 0.02, 0], (0.075, 0.05, 0.105), "light", turn)
    model.tube([(0, height + 0.15, 0), (0, height + 0.62, 0)], [0.045, 0.0], "light", 5)
    for i in range(4):
        angle = 0.3 + np.pi / 4 + i * np.pi / 2 + rng.uniform(-0.3, 0.3)
        way = np.array([np.cos(angle), 0, np.sin(angle)])
        model.tube([way * 0.12 + [0, height * rng.uniform(0.45, 0.7), 0], way * 0.42 + [0, height * 0.24, 0],
                    way * 0.72 + [0, 0.12, 0], way * 0.95 + [0, -0.02, 0]], [0.035, 0.045, 0.05, 0.05], "dark", 5)
    return model.finished()


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    write_dds(OUT / "borg_depths.dds", np.concatenate([depths(), np.ones((1024, 1024, 1))], axis=2))
    write_dds(OUT / "borg_ground.dds", ground())
    write_dds(OUT / "borg_haze.dds", haze())
    write_dds(OUT / "borg_plasma.dds", plasma())
    write_dds(OUT / "sprites.dds", sprites())
    write_textures(OUT)
    for number in range(1, 4):
        write_mesh(OUT / f"borg_node_{number}.mesh", *node(1020 + number))
        write_mesh(OUT / f"borg_pylon_{number}.mesh", *pylon(1030 + number))
    files = sorted(OUT.iterdir())
    print(f"Wrote {len(files)} files, {sum(file.stat().st_size for file in files) // 1024} KB, to {OUT}")


if __name__ == "__main__":
    main()
