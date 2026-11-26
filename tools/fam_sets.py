"""Female Armor Module: armor sets, so that a set's pieces all become one women's set.

Men's sets: the game's item names without the piece's word and its material
(Forsaken Oath Plate Armor, ... Boots, ... Gloves, ... Helm), each piece's part
what the item gives Kliff.
Women's sets: the same for what items give Damiane, and the parts' names: the same
design number across slots (cd_phw_00_ub_00_0161, cd_phw_00_foot_00_0161).

consistent(table): with a set's main piece decided (the chest, else gloves, boots,
helmet), the others take the pieces of that women's set where it has them. Direct
counterparts stay as they are.
"""
import collections
import json
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import armor_types
import faf_native_female as F
import fam_plan as P
import game_dlc
import game_files as G
import pappt

WORDS = {
    'ub': 'armor attire uniform robes robe suit workwear clothes clothing mail vest coat outfit garb tunic dress plate_armor'.split(),
    'foot': 'boots shoes footwear greaves sabatons sandals'.split(),
    'hand': 'gloves gauntlets bracers handguards'.split(),
    'hel': 'helm helmet hat hood cap veil headgear crown'.split(),
    'cloak': 'cloak cape mantle'.split(),
}
MATERIALS = {'plate', 'leather', 'cloth', 'fabric', 'chain', 'combat', 'light'}
ORDER = ('ub', 'hand', 'foot', 'hel', 'cloak')
SIBLING_REACH = 120   # bytes between two variants of an item, part to part


def piece_of(name):
    """(slot, set name) of an item's name, or None."""
    words = re.sub(r'\(\+\d+\)', '', name).strip().split()
    for slot, kinds in WORDS.items():
        for i in range(len(words) - 1, -1, -1):
            if words[i].lower().strip(",'") in kinds:
                rest = words[:i] + words[i + 1:]
                rest = [w for w in rest if w.lower() not in MATERIALS]
                return slot, ' '.join(rest).lower()
    return None


def dlc_names():
    import lz4.block
    # Since the game update of 2026-11-26 the DLC's item names are in the game's own
    # item.paloc (armor_types.item_names reads it): no table of their own any more.
    e = next(game_dlc.entries(r'/eng/item\.dlc_01\.paloc$', '0020'), None)
    if e is None:
        return {}
    data = G.read(e)
    size = struct.unpack_from('<I', data, 12)[0]
    text = lz4.block.decompress(data[17:], uncompressed_size=size)
    names = {}
    for m in re.finditer(rb'\x10\x00\x00\x00(\d{16})', text):
        n = struct.unpack_from('<I', text, m.end())[0]
        if 0 < n < 200:
            names[m.group(1)] = text[m.end() + 4:m.end() + 4 + n].decode('utf-8', 'replace')
    return names


def sets():
    """{'men': {set name: {slot: [parts]}}, 'women': the same for Damiane}."""
    names = [n for n, _, _ in pappt.records(G.read(next(G.entries(r'^character/bin__/partprefabtable\.pappt$'))))[0]]
    names += [n for n, _, _ in pappt.records(game_dlc.part_table())[0]]
    hash_of = {G._hash_little(n.encode(), 810718): n for n in names}
    labels = armor_types.item_names()
    labels.update(dlc_names())
    tables = (G.read(next(G.entries(r'iteminfo\.staticinfobody$'))),
              G.read(next(game_dlc.entries(r'iteminfo\.dlc_01\.staticinfobody$', '0008'))))
    men, women = collections.defaultdict(lambda: collections.defaultdict(list)), collections.defaultdict(lambda: collections.defaultdict(list))
    for data in tables:
        keys = [(m.start(), m.group(1)) for m in re.finditer(rb'\x10\x00\x00\x00(\d{16})', data)
                if m.group(1) in labels and len(labels[m.group(1)]) < 60 and '.' not in labels[m.group(1)]]
        for i, (at, key) in enumerate(keys):
            piece = piece_of(labels[key])
            if not piece:
                continue
            slot, name = piece
            end = keys[i + 1][0] if i + 1 < len(keys) else len(data)
            for off in range(at, min(end, at + 6000) - 3):
                part = hash_of.get(struct.unpack_from('<I', data, off)[0])
                if not part or P.slot(part) != slot:
                    continue
                w = {struct.unpack_from('<I', data, o)[0] for o in range(off + 4, off + 4 + F.WEARER_REACH)} & set(F.WEARERS)
                if F.KLIFF in w and part not in men[name][slot]:
                    men[name][slot].append(part)
                if F.DAMIANE in w and F.KLIFF not in w and part not in women[name][slot]:
                    women[name][slot].append(part)
    return {'men': {k: dict(v) for k, v in men.items()}, 'women': {k: dict(v) for k, v in women.items()}}


def siblings(table):
    """An item's variants sit side by side in its record, each a part and who wears it.
    A woman can get a variant not marked for Kliff (Martial Monk's Cloth Robe:
    cd_m0001_00_orcumer_ub_0003, seen in game, beside the Kliff's without its beads):
    {such a man's part: the women's part of the variant beside it that has a swap}."""
    names = [n for n, _, _ in pappt.records(G.read(next(G.entries(r'^character/bin__/partprefabtable\.pappt$'))))[0]]
    names += [n for n, _, _ in pappt.records(game_dlc.part_table())[0]]
    hash_of = {G._hash_little(n.encode(), 810718): n for n in names}
    state = {s.lower() for e in G.entries('^' + P.FOLDER + r'conditionalpartprefab_(cloak_op|bag_type|head)\.xml$')
             for s in re.findall(r'SourcePartPrefab="([^"]+)"', G.read(e).decode('utf-8-sig', 'replace'))}
    out = {}
    for data in (G.read(next(G.entries(r'iteminfo\.staticinfobody$'))),
                 G.read(next(game_dlc.entries(r'iteminfo\.dlc_01\.staticinfobody$', '0008')))):
        found = []
        for off in range(len(data) - 3):
            part = hash_of.get(struct.unpack_from('<I', data, off)[0])
            if part:
                found.append((off, part))
        for (a, x), (b, y) in zip(found, found[1:]):
            if b - a > SIBLING_REACH or P.slot(x) != P.slot(y) or not P.slot(x):
                continue
            for part, other in ((x, y), (y, x)):
                if other in table and part not in table and part not in out and not P.WOMEN.search(part) \
                        and part.lower() not in state and 'empty' not in part.lower():
                    out[part] = table[other]
    return out


def design(part):
    """A women's part's family and design number, across slots."""
    p = re.sub(r'_index\d+', '', part.lower())
    m = re.search(r'^(.*?)_(ub|hand|foot|hel|cloak)_(set_|00_|\d\d_)?(\d{3,5})', p)
    if not m:
        return None
    family = m.group(1)
    family = re.sub(r'^cd_phw_0[01]$', 'cd_phw', family)
    number = m.group(4).lstrip('0') or '0'
    return family, 'set' if m.group(3) == 'set_' else '', number


def women_families(women):
    out = collections.defaultdict(lambda: collections.defaultdict(list))
    for w in women:
        d = design(w)
        if d and P.slot(w) in ORDER:
            out[d][P.slot(w)].append(w)
    return out


def matching(options, like):
    """Of a design's pieces, the one with the same colour variant as the chest, else its plain one."""
    index = re.search(r'_index\d+', like.lower())
    if index:
        same = [o for o in options if index.group(0) in o.lower()]
        if same:
            return same[0]
    plain = [o for o in options if '_index' not in o.lower()]
    return (plain or options)[0]


def consistent(table, fixed, women):
    """Changes table's non-fixed pieces to their set's women's set. Returns (changes, report)."""
    data = sets()
    families = women_families(women)
    by_part = collections.defaultdict(set)
    for name, pieces in data['women'].items():
        for slot, parts in pieces.items():
            for p in parts:
                by_part[p.lower()].add(name)
    changes, report = {}, []
    decided = set()
    ordered = sorted(data['men'].items(), key=lambda kv: (-len(kv[1]), kv[0]))
    for name, pieces in ordered:
        if len(pieces) < 2:
            continue
        main = next((s for s in ORDER if s in pieces and any(p in table for p in pieces[s])), None)
        if not main:
            continue
        anchor = next(p for p in pieces[main] if p in table)
        target = table[anchor]
        wanted = {}
        for w in by_part.get(target.lower(), ()):
            for slot, parts in data['women'][w].items():
                wanted.setdefault(slot, parts)
        fam = families.get(design(target))
        if fam:
            for slot, parts in fam.items():
                wanted.setdefault(slot, parts)
        row = {'set': name, 'main': anchor, 'target': target, 'slots': {}}
        for slot, parts in pieces.items():
            if slot == main:
                continue
            for part in parts:
                if part in fixed or part in decided:
                    continue
                if slot in wanted:
                    new = matching(wanted[slot], target)
                    if table.get(part, '').lower() != new.lower():
                        changes[part] = new
                    decided.add(part)
                    row['slots'][slot] = new
                else:
                    row['slots'].setdefault(slot, None)
        report.append(row)
    return changes, report


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    data = sets()
    print('men sets', len(data['men']), 'with 2+ pieces', sum(len(v) >= 2 for v in data['men'].values()))
    print('women sets', len(data['women']), 'with 2+ pieces', sum(len(v) >= 2 for v in data['women'].values()))
    for n, v in list(data['men'].items())[:10]:
        print(' ', n, {k: x[:2] for k, x in v.items()})
