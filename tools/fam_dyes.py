"""Female Armor Module: dye rows for the women's models the game has none for (most
NPC armor), so that all of them can be dyed.

What the game's own 1704 rows follow (partprefabdyeslotinfo, see armor_dyes.py):
- a mesh's three slots are its R, G, B colours, each a dye group's number (0-11) or
  FF; a part's models share the numbers, so a group is one thing to colour;
- a group holds one material kind (metal, leather, cloth): the colour's layer tells
  it (cd_texturelayer_001 cloth, 002 leather, 003 metal, 90% right);
- a colour with its own settings is in one group (96%);
- the 12 flags after the kinds: the groups the mesh uses (91%).
A colour counts if the material has settings for it and its mask uses it. Older
materials (SkinnedMeshStandard: a colour texture, no tints) have _dyeingColorMask*,
or nothing: the game gives 175 of 282 such meshes slots all the same, so those count
by what their _maskTexture holds.
"""
import collections
import os
import re
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import armor_dyes as D
import fam_look as L
import fam_render as R
import game_dlc
import game_files as G
import icon_meshes as M

SEED = 810718
KINDS = {'001': 'cloth', '010': 'cloth', '002': 'leather', '003': 'metal', '015': 'metal'}
GROUPS = 12
USED = 0.005


def property_files():
    files = {e['path'].rsplit('/', 1)[1].lower(): e for e in G.entries(r'^character/modelproperty/.*\.pac_xml$')}
    files.update({e['path'].rsplit('/', 1)[1].lower(): e for e in game_dlc.entries(r'^character/modelproperty/.*\.pac_xml$')})
    return files


def mesh_materials(path, files):
    """[(mesh name, material text)] of a model's first look."""
    entry = files.get(path.rsplit('/', 1)[1].lower() + '_xml')
    if entry is None:
        return []
    text = G.read(entry).decode('utf-8', 'replace')
    text = text.split('<ModelProperty Index=')[1] if '<ModelProperty Index=' in text else text
    out = []
    for m in re.finditer(r'<SkinnedMeshMaterialWrapper\b([^>]*)>(.*?)</SkinnedMeshMaterialWrapper>', text, re.S):
        sub = re.search(r'_subMeshName="([^"]*)"', m.group(1))
        if sub:
            out.append((sub.group(1), m.group(2)))
    return out


def setting(body, c):
    """A colour's settings, or None if it has none."""
    found = [re.search(f'_name="{n}{c}" _value="(#[0-9a-fA-F]+)"', body) for n in ('_dyeingDetailLayerColorMask', '_tintColor', '_dyeingColorMask')]
    return found[0].group(1)[:7] if found[0] else found[1].group(1)[:7] if found[1] else found[2].group(1)[:7] if found[2] else None


def mask_shares(body, cache={}):
    path = R.texture_of(body, '_colorBlendingMaskTexture')
    if not path:
        return None
    if path not in cache:
        t = L.small_texture(path)
        if t is None:
            cache[path] = None
        else:
            w = t[..., :3] / np.maximum(t[..., :3].sum(2, keepdims=True), 1e-3)
            cache[path] = (w > 0.5).mean((0, 1)).tolist()
    return cache[path]


def old_channels(body, cache={}):
    """An older material with no colour settings: the colours its _maskTexture holds, or only the first if it has none."""
    path = R.texture_of(body, '_maskTexture')
    if not path:
        return {0}
    if path not in cache:
        t = L.small_texture(path)
        cache[path] = {0} if t is None else ({i for i in range(3) if float((t[..., i] > 0.25).mean()) > 0.03} or {0})
    return cache[path]


def kind_of(body, c, known):
    if known:
        return known
    layer = R.texture_of(body, f'_detailDiffuseMask{c}') or R.texture_of(body, f'_detailNormalMask{c}')
    m = re.search(r'cd_texturelayer_(\d+)_', layer or '')
    return KINDS.get(m.group(1), 'cloth') if m else 'cloth'


def known_kinds(blob):
    """The kinds a game's row gives a mesh of this name, per colour."""
    n, = struct.unpack_from('<I', blob, 0)
    at = 4 + n + 3
    out = []
    for _ in range(3):
        k, = struct.unpack_from('<I', blob, at)
        out.append(blob[at + 4:at + 4 + k].decode('latin-1'))
        at += 4 + k
    return out


def part_rows(models, files, known, by_key):
    """Rows for a part's models without one: {model path: (mesh list)}, numbered as one part, after the groups its other models' rows use."""
    taken = set()
    todo = []
    for path in models:
        rec = by_key.get(G._hash_little(path.encode(), SEED))
        if rec is not None:
            for blob in (D.meshes(rec) or {}).values():
                n, = struct.unpack_from('<I', blob, 0)
                taken |= {s for s in blob[4 + n:4 + n + 3] if s != 0xFF}
        else:
            todo.append(path)
    groups = {}
    free = [g for g in range(GROUPS) if g not in taken] or list(range(GROUPS))

    def group_of(kind, colour):
        key = (kind, colour)
        if key not in groups:
            same_kind = [g for k, g in groups.items() if k[0] == kind]
            # Out of numbers: one more colour of a kind joins that kind's last group.
            if len(groups) >= len(free):
                groups[key] = same_kind[-1] if same_kind else free[-1]
            else:
                groups[key] = free[len(set(groups.values()))]
        return groups[key]

    out = {}
    for path in todo:
        meshes = []
        for name, body in mesh_materials(path, files):
            shares = mask_shares(body)
            kinds = known_kinds(known[name.lower()]) if name.lower() in known else ['', '', '']
            slots, names = [], []
            plain = old_channels(body) if all(setting(body, c) is None for c in 'RGB') else None
            for i, c in enumerate('RGB'):
                colour = setting(body, c) if plain is None else (f'plain {i}' if i in plain else None)
                if colour is None or (shares is not None and shares[i] <= USED):
                    slots.append(0xFF)
                    names.append(b'')
                    continue
                kind = kind_of(body, c, kinds[i])
                slots.append(group_of(kind, colour))
                names.append(kind.encode())
            meshes.append((name.encode(), slots, names))
        if any(s != 0xFF for _, slots, _ in meshes for s in slots):
            out[path] = meshes
    return out


def record(path, meshes, index=0):
    key = G._hash_little(path.encode(), SEED)
    made = []
    for name, slots, names in meshes:
        flags = bytes(1 if g in slots else 0 for g in range(GROUPS))
        made.append(D.text(name) + bytes(slots) + b''.join(D.text(k) for k in names) + flags + b'\xff' + bytes(4))
    # The model's own name (its file name without .pac) goes in the header (armor_dyes.NAMES);
    # the record starts with the key and its index (the game update of 2026-11-26).
    model_name = path.rsplit('/', 1)[1][:-len('.pac')]
    D.NAMES[key] = model_name.encode()
    return key, struct.pack('<IIBI', key, index, 0, len(made)) + b''.join(made) + D.text(path.encode())


def build(targets, no_cloak):
    """The whole table with rows for targets' models: (header, body, report)."""
    header = G.read(next(G.entries('^' + D.BASE + r'\.staticinfoheader$')))
    body = G.read(next(G.entries('^' + D.BASE + r'\.staticinfobody$')))
    by_key, rows = D.entries(header, body)
    known = {}
    for rec in by_key.values():
        for name, blob in (D.meshes(rec) or {}).items():
            known.setdefault(name, blob)
    files = property_files()
    new_body, new_rows = bytearray(body), list(rows)
    made = {}
    state = {}
    for part in sorted(targets):
        try:
            models = [m for m in M.part_models(part) if not (part.lower() in no_cloak and R.CLOAK_MODEL.search(m))]
        except KeyError:
            state[part] = 'no models'
            continue
        fresh = {m: v for m, v in part_rows(models, files, known, by_key).items() if m not in made}
        made.update(fresh)
        has = [m for m in models if G._hash_little(m.encode(), SEED) in by_key or m in made]
        state[part] = 'all' if len(has) == len(models) else 'some' if has else 'none'
    for path, meshes in sorted(made.items()):
        key, rec = record(path, meshes, len(new_rows))
        if key in by_key:
            continue
        new_rows.append((key, len(new_body)))
        new_body += rec
    if len(new_rows) > 0xFFFF:
        raise SystemExit('too many dye rows')
    new_header = D.header_bytes(new_rows, len(new_body))
    return new_header, bytes(new_body), {'made': len(made), 'parts': collections.Counter(state.values()), 'none': [p for p, s in state.items() if s == 'none'], 'some': [p for p, s in state.items() if s == 'some'], 'rows': new_rows, 'body': bytes(new_body), 'made_paths': sorted(made)}
