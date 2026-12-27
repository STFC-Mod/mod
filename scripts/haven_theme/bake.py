#!/usr/bin/env python3
"""Paints snow on the Haven's buildings, roads and rocks, from the game's own asset cache.

For trying out changes: the mod paints the same snow itself, in src/mod/haven/snow.cc, and does not load these files.

The output holds the game's artwork, repainted. Keep it on this computer: do not commit or share it.
"""

import argparse
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
import UnityPy
from PIL import Image
from UnityPy.helpers.MeshHelper import MeshHandler

from make_winter import SNOW, blurred, noise, smooth, write_dds

MAC_CACHE = Path.home() / "Library/Caches/com.scopely.startrek"
MAC_THEMES = Path.home() / "Library/Preferences/com.stfcmod.startrekpatch/haven_themes"

GROUND = "text_pb_ground_diffuse"
# Shared props, in bundles named only "textures" and "meshes": the texture and the meshes that wear it.
PROPS = {
    "text_pb_stones_diffuse": "model_pb_env_stone_",
}
# Cut-out cards, which have no useful "up": the texture and how much frost it gets.
FROSTED = {
    "texture_pb_plants_diff": 0.55,
}

# Decals laid on the terrain, painted with grass or sand around the subject. That ground turns to snow: how much of a
# texel does, from its red, green and blue. The golden mushrooms are buried, and leave only bumps.
DECALS = {
    "texture_pb_env_mushroom_diff": lambda r, g, b: np.ones_like(r),
    "texture_pb_groundrock_diff": lambda r, g, b: smooth(0.08, 0.2, r - b),
}

# --- Snow ---


def snow_colour(rgb, seed):
    """Snow that keeps a little of the shading painted into the texture below it."""
    light = rgb.mean(axis=2, keepdims=True)
    grain = noise(rgb.shape[0], seed, 0.9)[..., None]
    return np.clip(SNOW * (0.88 + 0.08 * light + 0.06 * grain), 0, 1)


def blend(rgb, mask, seed):
    mask = mask[..., None]
    return rgb * (1 - mask) + snow_colour(rgb, seed) * mask


def upward_mask(meshes, size):
    """How far each texel faces up, from 0 to 1. A texel used by several faces takes the least upward of them, so a
    patch shared by a roof and a wall stays clean. Texels no face uses are 0."""
    lowest = np.full((size, size), np.inf)
    for normals_y, uv, triangles in meshes:
        for triangle in triangles:
            points = uv[triangle]
            # A face may sit in a repeat of the texture.
            points = (points - np.floor(points.min(axis=0) + 1e-4)) * size
            points[:, 1] = size - points[:, 1]
            (ax, ay), (bx, by), (cx, cy) = points - 0.5
            area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay)
            x0, y0 = np.floor(points.min(axis=0) - 1).astype(int)
            x1, y1 = np.ceil(points.max(axis=0) + 1).astype(int)
            if abs(area) < 1e-6 or x1 - x0 > 2 * size or y1 - y0 > 2 * size:
                continue
            x, y = np.meshgrid(np.arange(x0, x1), np.arange(y0, y1))
            u = ((x - ax) * (cy - ay) - (cx - ax) * (y - ay)) / area
            v = ((bx - ax) * (y - ay) - (x - ax) * (by - ay)) / area
            inside = (u >= -0.01) & (v >= -0.01) & (u + v <= 1.01)
            a, b, c = normals_y[triangle]
            facing = (a + (b - a) * u + (c - a) * v)[inside]
            np.minimum.at(lowest, (y[inside] % size, x[inside] % size), facing)
    return smooth(0.35, 0.8, np.where(np.isfinite(lowest), lowest, 0))


# --- Bundles ---


def pixels(texture):
    return np.asarray(texture.image.convert("RGBA"), float) / 255


def rotate(q, v):
    axis = np.array([q.x, q.y, q.z])
    return v + 2 * np.cross(axis, np.cross(axis, v) + q.w * v)


def read_mesh(mesh, transform):
    """A mesh's upward normals, UVs and triangles, or None for a mesh without them."""
    handler = MeshHandler(mesh)
    handler.process()
    if not handler.m_Normals or not handler.m_UV0:
        return None
    normals = np.array(handler.m_Normals, float)[:, :3]
    while transform is not None:
        normals = rotate(transform.m_LocalRotation, normals)
        transform = transform.m_Father.read() if transform.m_Father.m_PathID else None
    triangles = np.array([t for part in handler.get_triangles() for t in part], int)
    return normals[:, 1], np.array(handler.m_UV0, float)[:, :2], triangles


def load(paths):
    """The textures of some bundles by lower-case name, and their meshes as (lower-case name, geometry)."""
    textures, meshes = {}, []
    for path in paths:
        for item in UnityPy.load(str(path)).objects:
            if item.type.name == "Texture2D":
                texture = item.read()
                textures[texture.m_Name.lower()] = texture
            elif item.type.name == "MeshFilter":
                mesh_filter = item.read()
                if not mesh_filter.m_Mesh.m_PathID or mesh_filter.m_Mesh.m_FileID:
                    continue
                mesh = mesh_filter.m_Mesh.read()
                parts = [part.component for part in mesh_filter.m_GameObject.read().m_Component]
                transform = next(part.read() for part in parts if part.type.name == "Transform")
                meshes.append((mesh.m_Name.lower(), mesh, transform))
    return textures, meshes


def versions(cache, bundle):
    return sorted(cache.glob(f"{bundle}/*/__data"), key=lambda path: path.stat().st_mtime)


# --- Output ---


def finish(job, name, before, after):
    write_dds(job["out"] / f"{name}.dds", after)
    if job["preview"]:
        pair = np.concatenate([before[..., :3], after[..., :3]], axis=1)
        image = Image.fromarray((np.clip(pair, 0, 1) * 255).astype(np.uint8)).resize((512, 256))
        image.save(job["preview"] / f"{name}.png")
    return name


# --- Snow jobs ---


def snow_on(job, name, textures, meshes, seed):
    """Snow on a textured model: its colours, and its MSAE map (metallic, smoothness, occlusion, emission)."""
    before = pixels(textures[name])
    size = before.shape[0]
    if before.shape[1] != size:
        raise ValueError(f"{name} is not square")
    geometry = [read for read in (read_mesh(mesh, transform) for _, mesh, transform in meshes) if read]
    mask = blurred(upward_mask(geometry, size), size / 512)
    # Thin, uneven cover toward the edges of each patch.
    mask = smooth(0.15, 0.75, mask * (0.6 + 0.6 * noise(size, seed)))
    # Roads stay readable under a dusting.
    mask *= 0.6 if "asphalt" in name else 0.95

    done = []
    msae_name = name.removesuffix("_diff") + "_msae"
    if msae_name in textures and name.endswith("_diff"):
        msae = pixels(textures[msae_name])
        if msae.shape[:2] == mask.shape:
            # Lit windows and signs keep their glow.
            mask = mask * (1 - smooth(0.05, 0.25, msae[..., 3]))
            painted = msae.copy()
            painted[..., 0] *= 1 - mask
            done.append(finish(job, msae_name, msae, painted))
    after = before.copy()
    after[..., :3] = blend(before[..., :3], mask, seed)
    done.append(finish(job, name, before, after))
    return done


def frost(job, name, texture, strength, seed):
    before = pixels(texture)
    after = before.copy()
    light = before[..., :3].mean(axis=2)
    after[..., :3] = blend(before[..., :3], strength * (0.5 + 0.5 * smooth(0.1, 0.6, light)), seed)
    return finish(job, name, before, after)


def snow_decal(job, name, texture, seed):
    before = pixels(texture)
    after = before.copy()
    ground = blurred(DECALS[name](*np.moveaxis(before[..., :3], 2, 0)), 1)
    after[..., :3] = blend(before[..., :3], 0.2 + 0.75 * ground, seed)
    return finish(job, name, before, after)


def snow_ground(job, name, texture):
    """The terrain's four tiles. Each repeats on its own, so each gets its own tiling noise."""
    before = pixels(texture)
    after = before.copy()
    half = before.shape[0] // 2
    # A little dirt shows through in places; the rest is covered.
    for (row, column), bare in {(0, 0): 0.14, (0, 1): 0.0, (1, 0): 0.0, (1, 1): 0.06}.items():
        tile = np.s_[row * half : (row + 1) * half, column * half : (column + 1) * half]
        seed = 10 + row * 2 + column
        cover = 0.80 + 0.18 * smooth(bare - 0.1, bare + 0.1, noise(half, seed)) if bare else np.full((half, half), 0.98)
        after[tile][..., :3] = blend(before[tile][..., :3], cover, seed)
    return finish(job, name, before, after)


# --- Running ---


def run(job):
    try:
        textures, meshes = load(job["bundles"])
        done = []
        for index, (name, texture) in enumerate(sorted(textures.items())):
            if name == GROUND:
                done.append(snow_ground(job, name, texture))
            elif name in FROSTED:
                done.append(frost(job, name, texture, FROSTED[name], index))
            elif name in DECALS:
                done.append(snow_decal(job, name, texture, index))
            elif name in PROPS:
                own = [mesh for mesh in meshes if mesh[0].startswith(PROPS[name])]
                done += snow_on(job, name, textures, own, index)
            elif job["model"] and name.endswith("_veg"):
                done.append(frost(job, name, texture, 0.6, index))
            elif job["model"] and name.endswith("_diff"):
                own = [mesh for mesh in meshes if not any(part in mesh[0] for part in ("_mask", "_veg"))]
                done += snow_on(job, name, textures, own, index)
        return job["name"], done, None
    except Exception as error:  # One unreadable bundle must not stop the rest.
        return job["name"], [], f"{type(error).__name__}: {error}"


def make_jobs(cache, out, preview):
    common = {"out": out, "preview": preview}
    jobs = []
    for folder in sorted(cache.glob("prefab_planetary_*_textures")):
        name = folder.name.removesuffix("_textures")
        bundles = versions(cache, folder.name) + versions(cache, f"{name}_models_qlt4")
        jobs.append({"name": name, "bundles": bundles, "model": True, **common})
    shared = versions(cache, "textures") + versions(cache, "meshes")
    if shared:
        jobs.append({"name": "ground and props", "bundles": shared, "model": False, **common})
    return jobs


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mac = sys.platform == "darwin"
    parser.add_argument("--cache", type=Path, default=MAC_CACHE if mac else None, required=not mac,
                        help="the game's asset cache: the folder that holds prefab_planetary_1300107_textures")
    parser.add_argument("--out", type=Path, default=MAC_THEMES / "winter" if mac else None, required=not mac,
                        help="the theme folder to write")
    parser.add_argument("--preview", type=Path, help="also write before and after images to this folder")
    options = parser.parse_args()

    if not any(options.cache.glob("prefab_planetary_*")):
        sys.exit(f"No Haven bundles in {options.cache}. Open the Haven in the game once, then try again.")
    options.out.mkdir(parents=True, exist_ok=True)
    if options.preview:
        options.preview.mkdir(parents=True, exist_ok=True)

    written, failed = set(), False
    with ProcessPoolExecutor(max_workers=4) as pool:
        for name, done, error in pool.map(run, make_jobs(options.cache, options.out, options.preview)):
            written.update(done)
            if error or not done:
                failed = True
                print(f"  {name}: {error or 'nothing to paint'}")
    print(f"Wrote {len(written)} textures to {options.out}")
    if GROUND not in written:
        print("The ground texture was not found; the ground keeps its own look.")
    sys.exit(1 if failed or not written else 0)


if __name__ == "__main__":
    main()
