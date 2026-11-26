"""Female Armor Module: for each man's part without a swap, the women's parts that
look most like it, from the previews (fam_plan.py): same slot, by outline, by
where which colour is, by colours overall and by how much detail it has. A
women's part already used costs a little, so that not all take the same one.

Writes cache/fam_matches.json ({part: [best women's parts]}) and sheets:
cache/fam_sheets/<n>.png, a row per part: the game's icon, then the best ones.
Choices by hand: tools/game_data/fam_choices.json ({part: women's part or null}).

Usage: python fam_match.py
"""
import collections
import json
import math
import os
import re
import sys

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fam_look as L
import fam_plan
import fam_render as R
import game_dlc
import game_files as G
import icon_meshes as M

ROOT = os.path.join(HERE, '..')
MATCHES = os.path.join(ROOT, 'cache', 'fam_matches.json')
SHEETS = os.path.join(ROOT, 'cache', 'fam_sheets')
CHOICES = os.path.join(HERE, 'game_data', 'fam_choices.json')
METALS = os.path.join(ROOT, 'cache', 'fam_metal.json')
SCORES = os.path.join(ROOT, 'cache', 'fam_scores.json')
SHOW = 5
ROWS = 10
CELL = 110
USED_COST = 0.05


def icon_entries():
    """Lower-case icon name -> entry, in M's index so that M.texture reads it."""
    M._load_index()
    out = {}
    for e in list(G.entries(r'ui/texture/icon/.*\.dds$')) + list(game_dlc.entries(r'ui/texture/icon/.*\.dds$', '0012')):
        out[e['path'].rsplit('/', 1)[1].lower()[:-4]] = e
        M._paths[e['path'].lower()] = e
    return out


def icon_of(part, icons):
    """The icon file of a part's item: by its name, or by its name without the helmet or cloak type's ending."""
    name = 'itemicon_prefab_' + part.lower()
    if name in icons:
        return icons[name]
    stripped = re.sub(r'_(c|d|dd|f|i|s|t|u|y|v|a|n|op_t)$', '', name)
    return icons.get(stripped)


def metal_share(part):
    """How much of a part's materials is metal, from the layers each takes (plate against cloth and leather)."""
    total, metal = 0.0, 0.0
    for path in M.part_models(part):
        x = M.find(path.replace('character/model/', 'character/modelproperty/').replace('.pac', '.pac_xml'))
        if not x:
            continue
        text = G.read(x).decode('utf-8-sig', 'replace')
        text = text.split('<ModelProperty Index=')[1] if '<ModelProperty Index=' in text else text
        for body in re.findall(r'<SkinnedMeshMaterialWrapper\b[^>]*>(.*?)</SkinnedMeshMaterialWrapper>', text, re.S):
            mask = L.small_texture(R.texture_of(body, '_colorBlendingMaskTexture'))
            w = mask[..., :3].reshape(-1, 3).mean(0) if mask is not None else np.array((1, 0, 0), dtype=np.float32)
            w = w / max(float(w.sum()), 1e-3)
            for i, c in enumerate('RGB'):
                sp = L.small_texture(R.texture_of(body, f'_detailMaterialMask{c}'))
                if sp is not None:
                    metal += float(w[i]) * float(sp[..., 2].mean())
                total += float(w[i])
    return metal / total if total else 0.0


def metal_shares(parts):
    known = json.load(open(METALS)) if os.path.exists(METALS) else {}
    for i, part in enumerate(parts):
        if part not in known:
            try:
                known[part] = metal_share(part)
            except Exception:
                known[part] = 0.0
        if i % 200 == 0:
            L.small_texture.cache_clear()
            print(f'metal {i}/{len(parts)}', flush=True)
    json.dump(known, open(METALS, 'w'))
    return known


def colours(im):
    """Colours overall, and how bright, of what is there."""
    a = np.asarray(im.convert('RGBA'), dtype=np.float32) / 255
    flat = a[..., :3][a[..., 3] > 0.5]
    if not len(flat):
        return None
    bins = np.minimum((flat * 5).astype(np.int32), 4)
    hist = np.bincount(bins[:, 0] * 25 + bins[:, 1] * 5 + bins[:, 2], minlength=125).astype(np.float32)
    return hist / hist.sum(), float(flat.mean())


def features(path):
    im = Image.open(path).convert('RGBA')
    a = np.asarray(im, dtype=np.float32) / 255
    if a[..., 3].mean() < 0.005:
        return None
    alpha = a[..., 3]
    rgb = a[..., :3]
    outline = np.asarray(Image.fromarray((alpha * 255).astype(np.uint8)).resize((16, 16), Image.BOX), dtype=np.float32) / 255
    # Colours in a grid, weighted by how much is there; the empty ones mid grey.
    small = np.asarray(im.resize((8, 8), Image.BOX), dtype=np.float32) / 255
    grid = small[..., :3] * small[..., 3:] + 0.4 * (1 - small[..., 3:])
    flat = rgb[alpha > 0.5]
    bins = np.minimum((flat * 5).astype(np.int32), 4)
    hist = np.bincount(bins[:, 0] * 25 + bins[:, 1] * 5 + bins[:, 2], minlength=125).astype(np.float32)
    hist /= max(hist.sum(), 1)
    grey = rgb.mean(2)
    detail = (np.abs(np.diff(grey, axis=0))[:, :-1] + np.abs(np.diff(grey, axis=1))[:-1])
    return outline.ravel(), grid.ravel(), hist, float((detail * alpha[:-1, :-1]).sum() / max(alpha.sum(), 1)), float(flat.mean())


def distance(a, b):
    outline = np.abs(a[0] - b[0]).mean()
    grid = np.sqrt(((a[1] - b[1]) ** 2).mean())
    hist = 0.5 * np.minimum(1, np.abs(a[2] - b[2]).sum())
    return outline * 1.2 + grid * 0.9 + hist * 1.1 + abs(a[3] - b[3]) * 3 + abs(a[4] - b[4]) * 0.7 + abs(a[5] - b[5]) * 0.8


def design(part):
    """A part without its colour variant's ending."""
    return re.sub(r'_index\d+', '', part.lower())


def label(draw, x, y, text):
    draw.rectangle((x, y + CELL - 11, x + CELL - 1, y + CELL - 1), fill=(0, 0, 0))
    draw.text((x + 1, y + CELL - 11), text[-20:], fill=(255, 255, 255))


def main():
    plan = json.load(open(fam_plan.PLAN))
    previews = fam_plan.PREVIEWS
    feats = {}
    for part in plan['sources'] + plan['women']:
        path = os.path.join(previews, part + '.png')
        if os.path.exists(path):
            f = features(path)
            if f:
                feats[part] = f
    print('previews usable', len(feats), 'of', len(plan['sources']) + len(plan['women']))
    # The game's own icon has the true colours, where a part has one.
    icons = icon_entries()
    metals = metal_shares(sorted(feats))
    from_icons = 0
    for part, f in list(feats.items()):
        e = icon_of(part, icons)
        got = colours(M.texture(e['path'])) if e else None
        hist, bright = got if got else (f[2], f[4])
        from_icons += bool(got)
        feats[part] = (f[0], f[1], hist, f[3], bright, metals.get(part, 0.0))
    print('colours from game icons', from_icons, flush=True)
    by_slot = collections.defaultdict(list)
    for w in plan['women']:
        if w in feats:
            by_slot[fam_plan.slot(w)].append(w)
    uses = collections.Counter(t.lower() for t in plan['old'].values())
    uses.update(t.lower() for t in plan['pairs'].values())
    uses.update(t.lower() for t in plan['damiane'].values())
    matches, scores = {}, {}
    # Those with the fewest good ones first: helmets last would all take what is left.
    order = sorted((p for p in plan['sources'] if p in feats), key=lambda p: (len(by_slot[fam_plan.slot(p)]), p))
    missing = [p for p in plan['sources'] if p not in feats]
    for part in order:
        women = by_slot[fam_plan.slot(part)]
        scored = sorted((distance(feats[part], feats[w]) + USED_COST * math.log1p(uses[w.lower()]), w) for w in women)
        # Each design once: its best colour variant.
        best, seen = [], set()
        for s, w in scored:
            if design(w) not in seen:
                seen.add(design(w))
                best.append(w)
                scores[(part, w)] = s
            if len(best) == SHOW:
                break
        matches[part] = best
        if matches[part]:
            uses[matches[part][0].lower()] += 1
    json.dump(matches, open(MATCHES, 'w'), indent=0)
    json.dump({p: float(scores[(p, matches[p][0])]) for p in matches if matches[p]}, open(SCORES, 'w'), indent=0)
    print('matched', len(matches), 'no preview', missing)

    os.makedirs(SHEETS, exist_ok=True)
    for f in os.listdir(SHEETS):
        os.remove(os.path.join(SHEETS, f))
    rows = sorted(matches, key=lambda p: (fam_plan.slot(p), p))
    for sheet_no in range(0, len(rows), ROWS):
        part_rows = rows[sheet_no:sheet_no + ROWS]
        sheet = Image.new('RGB', (CELL * (SHOW + 1), CELL * len(part_rows)), (70, 70, 70))
        draw = ImageDraw.Draw(sheet)
        for r, part in enumerate(part_rows):
            y = r * CELL
            e = icon_of(part, icons)
            im = M.texture(e['path']).convert('RGBA') if e else Image.open(os.path.join(previews, part + '.png')).convert('RGBA')
            im = im.resize((CELL, CELL))
            sheet.paste((35, 45, 70), (0, y, CELL, y + CELL))
            sheet.paste(im, (0, y), im)
            label(draw, 0, y, part[3:])
            for c, w in enumerate(matches[part]):
                x = (c + 1) * CELL
                im = Image.open(os.path.join(previews, w + '.png')).convert('RGBA').resize((CELL, CELL))
                sheet.paste(im, (x, y), im)
                label(draw, x, y, w[3:])
        sheet.save(os.path.join(SHEETS, f'{sheet_no // ROWS:02d}.png'))
        with open(os.path.join(SHEETS, f'{sheet_no // ROWS:02d}.txt'), 'w') as f:
            for part in part_rows:
                f.write(part + ' ' + ' '.join(f'{w}={scores[(part, w)]:.2f}' for w in matches[part]) + '\n')
    print('sheets', len(rows) // ROWS + 1)


if __name__ == '__main__':
    main()
