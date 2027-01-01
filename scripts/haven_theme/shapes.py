"""What the Haven's themes share: patterns, and models put together from simple solids with one texture for all."""

import numpy as np

from make_winter import write_dds

# --- Patterns ---


def grid(size):
    """x and y from -1 to 1."""
    axis = (np.arange(size) + 0.5) / size * 2 - 1
    return np.meshgrid(axis, axis)


def blend(below, above, share):
    return below + (np.asarray(above) - below) * share[..., None]


def cells(rows):
    return np.concatenate([np.concatenate(row, axis=1) for row in rows])


def border(size, count, seed, x, y):
    """How far x, y (as shares of the picture) are from the border between two of `count` by `count` plates. Tiles."""
    points = 0.12 + 0.76 * np.random.default_rng(seed).random((count, count, 2))
    x, y = x * count, y * count
    column, row = np.floor(x).astype(int), np.floor(y).astype(int)
    to = []
    for j in range(-2, 3):
        for i in range(-2, 3):
            at = points[(row + j) % count, (column + i) % count]
            to.append(np.stack([column + i + at[..., 0] - x, row + j + at[..., 1] - y], axis=-1))
    to = np.stack(to)
    nearest = np.take_along_axis(to, np.linalg.norm(to, axis=-1).argmin(axis=0)[None, ..., None], axis=0)
    apart = to - nearest
    length = np.linalg.norm(apart, axis=-1)
    middle = (0.5 * (to + nearest) * apart).sum(axis=-1) / np.maximum(length, 1e-9)
    return np.where(length > 1e-6, middle, count).min(axis=0) / count


def swell(size, seed, waves):
    """Smooth hills around 0, about 1 high, with at most `waves` of them across the picture. Tiles."""
    fx, fy = np.meshgrid(np.fft.fftfreq(size) * size, np.fft.fftfreq(size) * size)
    reach = np.hypot(fx, fy)
    spectrum = np.fft.fft2(np.random.default_rng(seed).standard_normal((size, size)))
    field = np.fft.ifft2(spectrum * np.exp(-((reach / waves) ** 2)) * (reach > 0.5)).real
    return field / field.std()


def carried(field, dx, dy):
    """The field, each texel taken from `dx`, `dy` of the picture's size away, between texels too."""
    size = len(field)
    y, x = np.meshgrid(np.arange(size), np.arange(size), indexing="ij")
    x, y = (x + dx * size) % size, (y + dy * size) % size
    left, top = x.astype(int) % size, y.astype(int) % size
    right, below, u, v = (left + 1) % size, (top + 1) % size, x % 1, y % 1
    return ((field[top, left] * (1 - u) + field[top, right] * u) * (1 - v)
            + (field[below, left] * (1 - u) + field[below, right] * u) * v)


# --- Models ---

# A model's texture is four pictures: these, from the bottom left, by the names each theme gives them.
QUARTERS = ((0, 0), (1, 0), (0, 1), (1, 1))


def write_atlas(out, name, pictures):
    """Writes `name`.dds and `name`_msae.dds. `pictures` holds four pairs of colours and glow, rows from top to bottom."""
    size = len(pictures[0][0])
    colours, surface = np.ones((2 * size, 2 * size, 4)), np.ones((2 * size, 2 * size, 4))
    # Metal, smoothness, occlusion and glow.
    surface[..., 0], surface[..., 1] = 0, 0.35
    for (column, row), (rgb, glow) in zip(QUARTERS, pictures):
        place = np.s_[(1 - row) * size : (2 - row) * size, column * size : (column + 1) * size]
        colours[place][..., :3] = np.clip(rgb, 0, 1)
        surface[place][..., 3] = np.clip(glow, 0, 1)
    write_dds(out / f"{name}.dds", colours)
    write_dds(out / f"{name}_msae.dds", surface)


class Model:
    """Flat-shaded triangles with a place in the texture each."""

    def __init__(self, names):
        self.names = names  # of the texture's four pictures
        self.corners, self.uv = [], []

    def face(self, points, uv, picture, inside=None):
        """A triangle that shows on the side away from `inside`, or on both sides without it."""
        points = np.asarray(points, float)
        # Unity's front faces are clockwise, so the cross product points out in its left-handed space.
        facing = np.cross(points[1] - points[0], points[2] - points[0])
        column, row = QUARTERS[self.names.index(picture)]
        # Clear of the neighbouring pictures, which the smaller mipmaps would mix in.
        uv = [((column + 0.05 + 0.90 * u) / 2, (row + 0.05 + 0.90 * v) / 2) for u, v in np.clip(uv, 0, 1)]
        orders = ((0, 1, 2), (0, 2, 1))
        if inside is not None:
            orders = orders[:1] if np.dot(facing, points.mean(axis=0) - inside) > 0 else orders[1:]
        for order in orders:
            self.corners.append(points[list(order)])
            self.uv.append([uv[i] for i in order])

    def quad(self, points, picture, inside=None, uv=((0, 0), (0, 1), (1, 1), (1, 0))):
        for order in ((0, 1, 2), (0, 2, 3)):
            self.face([points[i] for i in order], [uv[i] for i in order], picture, inside)

    def box(self, middle, half, picture, turn=0.0, taper=1.0, top=None):
        """`taper` is how wide the top is against the bottom."""
        c, s = np.cos(turn), np.sin(turn)
        middle = np.asarray(middle, float)

        def at(x, y, z):
            wide = taper if y > 0 else 1.0
            x, z = x * half[0] * wide, z * half[2] * wide
            return middle + [c * x + s * z, y * half[1], c * z - s * x]

        around = ((-1, -1), (1, -1), (1, 1), (-1, 1))
        for (ax, az), (bx, bz) in zip(around, around[1:] + around[:1]):
            self.quad([at(ax, -1, az), at(ax, 1, az), at(bx, 1, bz), at(bx, -1, bz)], picture, middle)
        self.quad([at(x, 1, z) for x, z in around], top or picture, middle)

    def tube(self, points, radii, picture, sides=6, wave=None, closed=True):
        """Skin around a line through `points`, `radii` from it. `wave` makes it uneven all around."""
        points, wave = np.asarray(points, float), np.ones(sides) if wave is None else wave
        along = np.gradient(points, axis=0)
        along /= np.maximum(np.linalg.norm(along, axis=1, keepdims=True), 1e-9)
        # One direction for the whole line, or its skin would twist.
        side = np.cross(along.mean(axis=0), [0.31, 0.12, 0.94])
        angles = np.arange(sides) * 2 * np.pi / sides
        rings = []
        for point, way, radius in zip(points, along, radii):
            right = side - way * np.dot(side, way)
            right /= np.linalg.norm(right)
            ahead = np.cross(way, right)
            rings.append(point + (radius * wave)[:, None] * (np.cos(angles)[:, None] * right + np.sin(angles)[:, None] * ahead))
        far = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(points, axis=0), axis=1) + np.abs(np.diff(radii)))])
        far = far / max(far[-1], 1e-9)
        for step in range(len(points) - 1):
            low, high, inside = rings[step], rings[step + 1], (points[step] + points[step + 1]) / 2
            for i in range(sides):
                j, left, right = (i + 1) % sides, i / sides, (i + 1) / sides
                uv = ((left, far[step]), (left, far[step + 1]), (right, far[step + 1]), (right, far[step]))
                corners = [low[i], high[i], high[j], low[j]]
                if radii[step + 1] < 1e-6:
                    self.face([corners[0], points[step + 1], corners[3]], (uv[0], uv[1], uv[3]), picture, inside)
                elif radii[step] < 1e-6:
                    self.face([points[step], corners[1], corners[2]], (uv[0], uv[1], uv[2]), picture, inside)
                else:
                    self.quad(corners, picture, inside, uv)
        if closed and radii[-1] > 1e-6:
            for i in range(sides):
                self.face([rings[-1][i], points[-1], rings[-1][(i + 1) % sides]], ((0, 1), (0.5, 1), (1, 1)), picture, points[-2])

    def finished(self, scale=1.0):
        """Corners and texture coordinates, for write_mesh: 1 in radius, on y = 0, and then `scale` times as large."""
        corners = np.array(self.corners)
        corners[..., [0, 2]] /= np.hypot(corners[..., 0], corners[..., 2]).max()
        return corners * scale, np.array(self.uv)
