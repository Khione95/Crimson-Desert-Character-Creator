"""Female Armor Module: the direct women's counterpart of a man's part, where the
game has one and no item says so: the women's model was made from the man's. The
sign: the same slot and design number in the game's matching families of names
(cd_phm_00_hel_0072_d, cd_phw_01_hel_0072_d). Then the outlines must agree. Of a
design's colour variants, the same one, else the one nearest in colour. (Mesh names
inside the models are no sign alone: sub-meshes are shared between armors.)

Writes tools/game_data/fam_direct.json ({man's part: women's part}) and
cache/fam_direct.png, a picture of them for checking by eye.
Usage: python fam_direct.py
"""
import collections
import json
import os
import re
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fam_match as F
import fam_plan as P
import game_files as G
import icon_meshes as M

OUT = os.path.join(HERE, 'game_data', 'fam_direct.json')
SHEET = os.path.join(HERE, '..', 'cache', 'fam_direct.png')
OUTLINE_CLOSE = 0.16


def key(part):
    """(slot, design number) from a part's name."""
    m = re.search(r'_(ub|hand|foot|hel|cloak|mask)_(?:\d\d_)?(\d{4,5}(?:_\d\d)?)', re.sub(r'_index\d+', '', part.lower()))
    if not m:
        return None
    # The region and folder of armor made for one (so, no, de; m0001).
    region = re.search(r'_(so|no|de)_p', part.lower())
    return m.group(1), m.group(2), region.group(1) if region else ''


def same_family(man, woman):
    """The game's names for a women's model made from a man's: cd_phm_00_... and
    cd_phw_01_..., or the man's whole name after cd_phw_ (cd_m0001_00_skullknight_ub_0003,
    cd_phw_m0001_00_skullknight_ub_0003). Any other same number is chance: seen by eye,
    cd_m0001_00_de_phm_ub_23001 and de_phw_ub_23001 are different armors."""
    man, woman = man.lower(), woman.lower()
    if re.match(r'cd_phm_\d\d_', man) and woman.startswith('cd_phw_01_'):
        return True
    stem = re.sub(r'^cd_(phm_)?', '', re.sub(r'_index\d+', '', man))
    return re.sub(r'_index\d+', '', woman) == 'cd_phw_' + stem


def own_meshes(part):
    """The mesh names of a part's models, upper case, that name a man's armor of its slot."""
    names = set()
    for path in M.part_models(part):
        e = M.find(path)
        if e:
            names |= {n.decode().upper() for n in re.findall(rb'CD_[A-Za-z0-9_]{6,}', G.read(e))}
    return names


def main():
    plan = json.load(open(P.PLAN))
    sources = set(plan['old']) | set(plan['sources'])
    women = plan['women']
    previews = P.PREVIEWS
    feats = {}
    for part in list(sources) + women:
        path = os.path.join(previews, part + '.png')
        if os.path.exists(path):
            f = F.features(path)
            if f:
                feats[part] = f
    by_key = collections.defaultdict(list)
    for w in women:
        k = key(w)
        if k:
            by_key[k].append(w)
    found = {}
    why = {}
    for s in sorted(sources):
        k = key(s)
        if not k or s not in feats:
            continue
        candidates = {w for w in by_key.get(k, []) if same_family(s, w)}
        close = []
        for w in candidates:
            if w not in feats:
                continue
            outline = float(np.abs(feats[s][0] - feats[w][0]).mean())
            if outline <= OUTLINE_CLOSE:
                colour = float(np.sqrt(((feats[s][1] - feats[w][1]) ** 2).mean()))
                close.append((colour, w, outline))
        if close:
            close.sort()
            # The same colour variant, if the women's design has it.
            index = re.search(r'_index\d+', s.lower())
            same = [c for c in close if index and index.group(0) in c[1].lower()]
            best = (same or close)[0]
            found[s] = best[1]
            why[s] = round(best[2], 3)
    json.dump(found, open(OUT, 'w'), indent=0, sort_keys=True)
    print('direct counterparts', len(found), collections.Counter(P.slot(s) for s in found).most_common())
    changed = {s: (plan['old'][s], t) for s, t in found.items() if s in plan['old'] and plan['old'][s].lower() != t.lower()}
    print('old swaps they change', len(changed))
    for s, (a, b) in sorted(changed.items()):
        print(' ', s, ':', a, '->', b, why[s])
    icons = F.icon_entries()
    rows = sorted(found.items(), key=lambda r: (P.slot(r[0]), r[0]))
    columns, cell = 6, 104
    sheet = Image.new('RGB', (columns * cell * 2, cell * ((len(rows) + columns - 1) // columns)), (60, 60, 60))
    for i, (s, t) in enumerate(rows):
        x, y = (i % columns) * cell * 2, (i // columns) * cell
        sheet.paste((35, 45, 70), (x, y, x + cell, y + cell))
        for j, part in enumerate((s, t)):
            e = F.icon_of(part, icons)
            f = os.path.join(previews, part + '.png')
            im = M.texture(e['path']) if e else Image.open(f) if os.path.exists(f) else None
            if im is not None:
                im = im.convert('RGBA').resize((cell, cell))
                sheet.paste(im, (x + j * cell, y), im)
    sheet.save(SHEET)
    with open(SHEET[:-4] + '.txt', 'w') as f:
        for s, t in rows:
            f.write(f'{s} {t}\n')
    print(SHEET, sheet.size)


if __name__ == '__main__':
    main()
