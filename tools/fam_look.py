"""Female Armor Module: how a part looks, cheaply, to compare men's armor with
women's: a front view of its models, coloured as the game colours armor. Armor
has no colour texture: _colorBlendingMaskTexture's R, G, B say how much of
_tintColorR, G, B each point takes.

Usage: python fam_look.py <out dir> <part> ...   writes <part>.png
"""
import functools
import json
import os
import re
import sys

import numpy as np
from PIL import Image

import game_files
import icon_meshes as M
import pac

SIZE = 128
GREY = np.array((0.42, 0.42, 0.42))


@functools.lru_cache(maxsize=256)
def small_texture(path):
    if not M.find(path):
        return None
    try:
        im = M.texture(path).convert('RGBA')
    except Exception:
        return None
    im.thumbnail((256, 256))
    return np.asarray(im, dtype=np.float32) / 255


def colour(text):
    """#rrggbbaa -> linear-ish 0..1 RGB as stored."""
    return np.array([int(text[i:i + 2], 16) for i in (1, 3, 5)], dtype=np.float32) / 255


def materials(model_path):
    """Per submesh name: base texture, mask, tints."""
    entry = M.find(model_path.replace('character/model/', 'character/modelproperty/').replace('.pac', '.pac_xml'))
    if not entry:
        return {}, []
    text = game_files.read(entry).decode('utf-8-sig', 'replace')
    first = text.split('<ModelProperty Index=')[1] if '<ModelProperty Index=' in text else text
    by_name, order = {}, []
    for m in re.finditer(r'<SkinnedMeshMaterialWrapper\b([^>]*)>(.*?)</SkinnedMeshMaterialWrapper>', first, re.S):
        body = m.group(2)

        def texture_of(name):
            found = re.search(r'StringItemID="' + name + r'"[^>]*>\s*<ResourceReferencePath_ITexture[^>]*_path="([^"]*)"', body)
            return found.group(1) if found else ''

        tints = {c: re.search(r'_name="_tintColor' + c + r'" _value="(#[0-9a-fA-F]{8})"', body) for c in 'RGB'}
        name = re.search(r'_subMeshName="([^"]*)"', m.group(1))
        mat = {'base': texture_of('_baseColorTexture'), 'mask': texture_of('_colorBlendingMaskTexture'),
               'normal': texture_of('_normalTexture'), 'tints': [colour(tints[c].group(1)) if tints[c] else GREY for c in 'RGB'],
               'shader': (re.search(r'_materialName="(\w+)"', m.group(0)) or [0, ''])[1]}
        by_name[(name.group(1) if name else '').lower()] = mat
        order.append(mat)
    return by_name, order


def sample(tex, uv):
    h, w = tex.shape[:2]
    x = (uv[:, 0] % 1.0 * w).astype(np.int32).clip(0, w - 1)
    y = (uv[:, 1] % 1.0 * h).astype(np.int32).clip(0, h - 1)
    return tex[y, x]


def points_of(model_path):
    """Points on the model's surface with colours: positions, colours."""
    entry = M.find(model_path)
    if not entry:
        return None
    model = pac.Model(game_files.read(entry))
    names, order = materials(entry['path'])
    out_p, out_c = [], []
    for i, g in enumerate(model.geometry(0)):
        tris = g['tris']
        if not len(tris):
            continue
        at = g['voffset']
        count = len(g['pos'])
        vertex = np.frombuffer(bytes(model.data[at:at + count * pac.STRIDE]), dtype=np.uint8).reshape(count, pac.STRIDE)
        uv = vertex[:, 8:12].copy().view('<f2').astype(np.float32)
        pos = g['pos'].astype(np.float32)
        a, b, c = tris[:, 0], tris[:, 1], tris[:, 2]
        # Each triangle's corners' middles and centre, so thin parts leave no holes.
        w = np.array([(1, 0, 0), (0, 1, 0), (0, 0, 1), (.5, .5, 0), (0, .5, .5), (.5, 0, .5), (1 / 3, 1 / 3, 1 / 3)], dtype=np.float32)
        P = np.concatenate([pos[a] * u + pos[b] * v + pos[c] * t for u, v, t in w])
        U = np.concatenate([uv[a] * u + uv[b] * v + uv[c] * t for u, v, t in w])
        mat = names.get((g['desc']['name'] or '').lower()) or (order[i] if i < len(order) else None)
        C = np.tile(GREY, (len(P), 1)).astype(np.float32)
        if mat:
            tex = small_texture(mat['base']) if mat['base'] else None
            mask = small_texture(mat['mask']) if mat['mask'] else None
            if tex is not None:
                C = sample(tex, U)[:, :3]
            elif mask is not None:
                s = sample(mask, U)[:, :3]
                t = np.stack(mat['tints'])
                total = s.sum(1, keepdims=True)
                C = s @ t / np.maximum(total, 1e-3)
                C = np.where(total > 0.02, C, t[0])
            else:
                C = np.tile(mat['tints'][0], (len(P), 1))
        out_p.append(P)
        out_c.append(C)
    if not out_p:
        return None
    return np.concatenate(out_p), np.concatenate(out_c)


def front_view(points, colours, size=SIZE):
    """Front view filling the square, keeping proportions, with simple shading from depth: RGBA floats."""
    lo, hi = points.min(0), points.max(0)
    span = max(hi[0] - lo[0], hi[1] - lo[1], 1e-3)
    centre = (lo + hi) / 2
    x = ((points[:, 0] - centre[0]) / span + 0.5) * (size - 1)
    y = (0.5 - (points[:, 1] - centre[1]) / span) * (size - 1)
    ix, iy = x.astype(np.int32).clip(0, size - 1), y.astype(np.int32).clip(0, size - 1)
    # The game's faces look along -z: nearest to the viewer is the lowest z; written last.
    order = np.argsort(-points[:, 2])
    out = np.zeros((size, size, 4), dtype=np.float32)
    out[iy[order], ix[order], :3] = colours[order]
    out[iy[order], ix[order], 3] = 1
    return out, (hi - lo)


def part_points(part):
    ps, cs = [], []
    for path in M.part_models(part):
        got = points_of(path)
        if got is not None:
            ps.append(got[0])
            cs.append(got[1])
    if not ps:
        raise KeyError(part)
    return np.concatenate(ps), np.concatenate(cs)


def view(part, size=SIZE):
    p, c = part_points(part)
    return front_view(p, c, size)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for part in sys.argv[2:]:
        im, span = view(part)
        Image.fromarray((im * 255).astype(np.uint8), 'RGBA').save(os.path.join(out, part + '.png'))
        print(part, np.round(span, 2))


if __name__ == '__main__':
    main()
