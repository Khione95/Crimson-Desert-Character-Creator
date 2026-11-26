"""Female Armor Module: pictures of armor parts in Blender (fam_render_blender.py).
Armor has no colour texture: each material's mask (_colorBlendingMaskTexture)
mixes three colours (_tintColorR, G, B), each with a tiling layer
(_detailDiffuseMask*, _detailMaterialMask*: colour; roughness in G, metal in B).
Here a material's colour map is made from them, as near as this gets.

Usage: python fam_render.py <out dir> <part> ...   writes <out dir>/<part>.png
       fam_render.previews(parts, out dir): small and quick, for comparing
"""
import json
import os
import re
import shutil
import subprocess
import sys

import numpy as np
from PIL import Image

import fam_look as L
import game_files
import icon_meshes as M
import pac

HERE = os.path.dirname(os.path.abspath(__file__))
MESHES = os.path.join(HERE, '..', 'cache', 'fam_meshes')
BLENDER = r'C:\Program Files\Blender Foundation\Blender 5.1\blender.exe'
SCRIPT = os.path.join(HERE, 'fam_render_blender.py')
BELOW_NORMAL = 0x00004000
LAYER_REPEAT = 6
CLOAK_MODEL = re.compile(r'(?i)/19_cloak/|_cloak_')


def slot_of(part):
    for t in re.split(r'[_\d]+', part.lower()):
        if t in ('ub', 'hand', 'foot', 'hel', 'cloak', 'mask', 'bag', 'necklace'):
            return t
    return ''


def texture_of(body, name):
    m = re.search(r'StringItemID="' + name + r'"[^>]*>\s*<ResourceReferencePath_ITexture[^>]*_path="([^"]*)"', body)
    return m.group(1) if m else ''


def colour_of(body, name):
    m = re.search(r'_name="' + name + r'" _value="(#[0-9a-fA-F]{8})"', body)
    return L.colour(m.group(1)) if m else None


def tiled(tex, size):
    h, w = tex.shape[:2]
    y = (np.arange(size) * LAYER_REPEAT * h // size) % h
    x = (np.arange(size) * LAYER_REPEAT * w // size) % w
    return tex[y][:, x]


def bake(body, name, out_dir, size=512):
    """The material's colour map, and its metal and roughness."""
    mask = L.small_texture(texture_of(body, '_colorBlendingMaskTexture'))
    png = re.sub(r'\W', '_', name).lower() + '_' + format(abs(hash(body)) & 0xFFFFFFFF, '08x') + '.png'
    weights = np.zeros((size, size, 3), dtype=np.float32)
    if mask is None:
        weights[..., 0] = 1
    else:
        im = np.asarray(Image.fromarray((mask[..., :3] * 255).astype(np.uint8)).resize((size, size)), dtype=np.float32) / 255
        weights = im / np.maximum(im.sum(2, keepdims=True), 1e-3)
    colour = np.zeros((size, size, 3), dtype=np.float32)
    metal, rough, total = 0.0, 0.0, 0.0
    for i, c in enumerate('RGB'):
        # The dye colour of the layer, where the material has one, is what shows
        # (a tint alone made rust-brown shoes pink); the game's own default dye.
        tint = colour_of(body, f'_dyeingDetailLayerColorMask{c}')
        if tint is None:
            tint = colour_of(body, f'_tintColor{c}')
        tint = tint if tint is not None else np.full(3, 0.5, dtype=np.float32)
        layer = L.small_texture(texture_of(body, f'_detailDiffuseMask{c}'))
        # The layer gives the grain, not the colour: about 1 on average.
        detail = tiled(layer[..., :3], size) / max(float(layer[..., :3].mean()), 0.05) if layer is not None else np.ones((size, size, 3), dtype=np.float32)
        colour += weights[..., i, None] * np.clip(tint * detail, 0, 1)
        sp = L.small_texture(texture_of(body, f'_detailMaterialMask{c}'))
        share = float(weights[..., i].mean())
        if sp is not None:
            mean = sp[..., :3].reshape(-1, 3).mean(0)
            rough += share * float(mean[1])
            metal += share * float(mean[2])
            total += share
    alpha = np.ones((size, size, 1), dtype=np.float32)
    base = L.small_texture(texture_of(body, '_baseColorTexture'))
    if base is not None:
        im = np.asarray(Image.fromarray((base * 255).astype(np.uint8)).resize((size, size)), dtype=np.float32) / 255
        colour, alpha = im[..., :3], im[..., 3:]
    overlay = L.small_texture(texture_of(body, '_overlayColorTexture'))
    if overlay is not None:
        im = np.asarray(Image.fromarray((overlay[..., :3] * 255).astype(np.uint8)).resize((size, size)), dtype=np.float32) / 255
        colour = np.clip(colour * im * 2, 0, 1)
    Image.fromarray((np.concatenate([colour, alpha], 2) * 255).astype(np.uint8), 'RGBA').save(os.path.join(out_dir, png))
    return png, (metal / total if total else 0.0), (rough / total if total else 0.6)


def export(path, out_dir, size=512, normals=True):
    name = os.path.basename(path)[:-len('.pac')].lower()
    target = os.path.join(out_dir, name + '.json')
    if os.path.exists(target):
        return name
    entry = M.find(path)
    if not entry:
        return None
    model = pac.Model(game_files.read(entry))
    x = M.find(path.replace('character/model/', 'character/modelproperty/').replace('.pac', '.pac_xml'))
    text = game_files.read(x).decode('utf-8-sig', 'replace') if x else ''
    first = text.split('<ModelProperty Index=')[1] if '<ModelProperty Index=' in text else text
    mats = {}
    order = []
    for m in re.finditer(r'<SkinnedMeshMaterialWrapper\b([^>]*)>(.*?)</SkinnedMeshMaterialWrapper>', first, re.S):
        sub = re.search(r'_subMeshName="([^"]*)"', m.group(1))
        mats[(sub.group(1) if sub else '').lower()] = m.group(2)
        order.append(m.group(2))
    arrays, subs = {}, []
    for i, g in enumerate(model.geometry(0)):
        at = g['voffset']
        count = len(g['pos'])
        vertex = np.frombuffer(bytes(model.data[at:at + count * pac.STRIDE]), dtype=np.uint8).reshape(count, pac.STRIDE)
        arrays[f'pos{i}'] = g['pos'].astype(np.float32)
        arrays[f'normal{i}'] = g['normal'].astype(np.float32)
        arrays[f'uv{i}'] = vertex[:, 8:12].copy().view('<f2').astype(np.float32)
        arrays[f'tris{i}'] = g['tris'].astype(np.int32)
        label = g['desc']['name'] or ''
        body = mats.get(label.lower()) or (order[i] if i < len(order) else '')
        base, normal, metal, rough = '', '', 0.0, 0.6
        if body:
            base, metal, rough = bake(body, f'{name}_{i}', out_dir, size)
            n = texture_of(body, '_normalTexture')
            if normals and n and M.find(n):
                normal = M.normal_png(n, out_dir)
        subs.append({'name': label, 'base': base, 'normal': normal, 'metal': metal, 'rough': rough})
    np.savez(os.path.join(out_dir, name + '.npz'), **arrays)
    json.dump(subs, open(target, 'w'))
    return name


def render(parts, out_dir, size=256, samples=32, threads=6, no_cloak=False):
    """no_cloak: without the models of the part's built-in cloak."""
    os.makedirs(out_dir, exist_ok=True)
    os.makedirs(MESHES, exist_ok=True)
    jobs = []
    for part in parts:
        out = os.path.join(out_dir, part + '.png')
        if os.path.exists(out):
            continue
        try:
            models = [export(p, MESHES) for p in M.part_models(part) if not (no_cloak and CLOAK_MODEL.search(p))]
        except Exception as x:
            print('skipped', part, repr(x)[:100], flush=True)
            continue
        models = [m for m in models if m]
        if models:
            jobs.append({'out': os.path.abspath(out), 'models': models, 'slot': slot_of(part)})
    if not jobs:
        return
    config = os.path.join(out_dir, 'jobs.json')
    json.dump({'meshes': os.path.abspath(MESHES), 'threads': threads, 'samples': samples, 'size': size, 'jobs': jobs}, open(config, 'w'))
    subprocess.call([BLENDER, '-b', '-P', SCRIPT, '--', os.path.abspath(config)], creationflags=BELOW_NORMAL,
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def previews(parts, out_dir, batch=40, threads=6):
    """128 pixels, few samples, no normal maps; the meshes are thrown away after each batch."""
    os.makedirs(out_dir, exist_ok=True)
    temp = os.path.join(HERE, '..', 'cache', 'fam_preview_meshes')
    todo = [p for p in parts if not os.path.exists(os.path.join(out_dir, p + '.png'))]
    print(len(todo), 'previews to make', flush=True)
    for start in range(0, len(todo), batch):
        shutil.rmtree(temp, ignore_errors=True)
        os.makedirs(temp)
        jobs = []
        for part in todo[start:start + batch]:
            try:
                models = [export(p, temp, 128, False) for p in M.part_models(part)]
            except Exception as x:
                print('skipped', part, repr(x)[:100], flush=True)
                continue
            models = [m for m in models if m]
            if models:
                jobs.append({'out': os.path.abspath(os.path.join(out_dir, part + '.png')), 'models': models, 'slot': slot_of(part)})
        if jobs:
            config = os.path.join(temp, 'jobs.json')
            json.dump({'meshes': os.path.abspath(temp), 'threads': threads, 'samples': 10, 'size': 128, 'jobs': jobs}, open(config, 'w'))
            subprocess.call([BLENDER, '-b', '-P', SCRIPT, '--', os.path.abspath(config)], creationflags=BELOW_NORMAL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        L.small_texture.cache_clear()
        print(f'{min(start + batch, len(todo))}/{len(todo)}', flush=True)
    shutil.rmtree(temp, ignore_errors=True)


if __name__ == '__main__':
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    render(sys.argv[2:], sys.argv[1])
