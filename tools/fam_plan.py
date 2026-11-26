"""Female Armor Module: what there is to do. Kliff's armor parts (the game's and
the DLC's items), the hand-picked swaps of the module's 2.6 and the women's parts
to choose from; cache/fam_plan.json. Then previews of all of them.

Usage: python fam_plan.py [previews]
"""
import collections
import glob
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import faf_dlc_women
import faf_native_female as F
import game_dlc
import game_files as G
import icon_meshes as M
import pappt

ROOT = os.path.join(HERE, '..')
OLD = os.path.join(os.path.expanduser('~'), 'Desktop', 'Crimson Mod Folders Unpacked', 'Female Armor Module')
PLAN = os.path.join(ROOT, 'cache', 'fam_plan.json')
PREVIEWS = os.path.join(ROOT, 'cache', 'fam_previews')
SLOTS = ('ub', 'hand', 'foot', 'hel', 'cloak', 'mask')
WOMEN = re.compile(r'(?i)_(phw|pow|nhw|now|pgw|pdw)_|^cd_nhw')
FOLDER = 'character/descriptors/conditionalpartprefab/'


def slot(part):
    for t in re.split(r'[_\d]+', part.lower()):
        if t in SLOTS:
            return t
    return None


def wearers(data, hash_of):
    out = []
    for off in range(len(data) - 3):
        p = hash_of.get(struct.unpack_from('<I', data, off)[0])
        if p:
            w = {struct.unpack_from('<I', data, o)[0] for o in range(off + 4, off + 4 + F.WEARER_REACH)} & set(F.WEARERS)
            if w:
                out.append((p, w))
    return out


def old_rules():
    rules = {}
    for f in glob.glob(OLD + r'\**\conditionalpartprefab_*.xml', recursive=True):
        text = open(f, encoding='utf-8-sig', errors='replace').read()
        for s, t in re.findall(r'<Condition\s+SourcePartPrefab="([^"]+)"[^>]*>\s*<If[^>]*TargetPartPrefab="([^"]+)"', text):
            rules[s] = t
    return rules


def main():
    base = [n for n, _, _ in pappt.records(G.read(next(G.entries(r'^character/bin__/partprefabtable\.pappt$'))))[0]]
    dlc = [n for n, _, _ in pappt.records(game_dlc.part_table())[0]]
    names = base + dlc
    hash_of = {G._hash_little(n.encode(), 810718): n for n in names}
    tables = (G.read(next(G.entries(r'iteminfo\.staticinfobody$'))),
              G.read(next(game_dlc.entries(r'iteminfo\.dlc_01\.staticinfobody$', '0008'))))
    kliff, damiane = set(), {}
    for data in tables:
        v = wearers(data, hash_of)
        for i, (p, w) in enumerate(v):
            if F.KLIFF in w:
                kliff.add(p)
                nxt = v[i + 1] if i + 1 < len(v) else (None, set())
                if F.DAMIANE in nxt[1] and F.KLIFF not in nxt[1] and F.slot(nxt[0]) == F.slot(p):
                    damiane.setdefault(p, nxt[0])
    old = old_rules()
    pairs = dict(faf_dlc_women.PAIRS)
    # The game's own rules that change a part with its state: a swap would freeze it.
    state = {s.lower() for e in G.entries('^' + FOLDER + r'conditionalpartprefab_(cloak_op|bag_type|head)\.xml$')
             for s in re.findall(r'SourcePartPrefab="([^"]+)"', G.read(e).decode('utf-8-sig', 'replace'))}
    sources, necklaces, left = [], {}, collections.Counter()
    for p in sorted(kliff):
        if p in old or p in pairs:
            continue
        if p in damiane and (slot(p) or F.slot(p) == 'necklace'):
            continue
        if not slot(p):
            left['other slot'] += 1
            continue
        if p.lower() in state:
            left['state rule'] += 1
            continue
        if not p.startswith('cd_') and not re.match(r'(?i)cd_', p):
            left['not cd_'] += 1
            continue
        sources.append(p)
    women = sorted({n for n in names if WOMEN.search(n) and slot(n) and 'nude' not in n.lower() and 'empty' not in n.lower()})
    plan = {'old': old, 'pairs': pairs, 'damiane': {k: v for k, v in damiane.items() if slot(k) or F.slot(k) == 'necklace'},
            'sources': sources, 'women': women}
    json.dump(plan, open(PLAN, 'w'), indent=0)
    print('old', len(old), 'dlc pairs', len(pairs), 'damiane', len(plan['damiane']), 'sources', len(sources), collections.Counter(slot(p) for p in sources).most_common(), 'left', dict(left))
    print('women', len(women), collections.Counter(slot(p) for p in women).most_common())
    if 'previews' in sys.argv:
        import fam_render
        fam_render.previews(sources + women, PREVIEWS)
        print('previews', len(os.listdir(PREVIEWS)), flush=True)


if __name__ == '__main__':
    main()
