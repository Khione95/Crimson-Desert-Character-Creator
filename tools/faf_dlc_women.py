"""Female Armor Fit: the DLC's armor. The DLC keeps its own item and part tables
(dlc/dlc_01: iteminfo.dlc_01, partprefabtable_dlc_01.pappt), which
faf_native_female.py and faf_port.py do not read.

What the game also makes for women uses that version on women (PAIRS). Some of
those sets are two items, not one item's variants: the women's models carry the
men's mesh names (CD_PHM_00_UB_00_0503_N in cd_phw_00_ub_00_0214). A part the
game's own rules name can't have a second rule (the game crashes as it starts):
its rule gets an If of ours first, in a copy of that rules file, with the
bodies' group defined there too.

The rest is reshaped like the other armor (RESHAPED): models fitted into
cache/faf_fitted by armor_fit_released.py's fitter, zz_ copies of the prefabs,
the game's materials and physics. The copies are in the part table both
packages share, so: fit, build_data.py (it asks reshaped_parts()), then this.

Starts from a built package.
Usage: python faf_dlc_women.py <package zip> <version> <new zip>
"""
import json
import os
import re
import shutil
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import armor_dyes
import game_dlc
import game_files
import pappt

ROOT = os.path.join(HERE, '..')
FITTED = os.path.join(ROOT, 'cache', 'faf_fitted')
SHARED_TABLE = os.path.join(ROOT, 'build', 'Character Creator', '0009', 'character', 'bin__', 'partprefabtable.pappt')
TABLE = 'character/bin__/partprefabtable.pappt'
FOLDER = 'character/descriptors/conditionalpartprefab/'
COMMON = FOLDER + 'conditionalpartprefab_common.xml'
DYES = 'gamedata/binarystaticinfo__/bin/partprefabdyeslotinfo'
GROUP = 'FemaleFitBodiesDlc'
PAIRS = [
    # Marine Charter's Diving / Light Diving
    ('cd_phm_00_ub_00_0503', 'cd_phw_00_ub_00_0214'),
    ('cd_phm_00_hand_00_0503', 'cd_phw_00_hand_00_0214'),
    ('cd_phm_00_foot_00_0503', 'cd_phw_00_foot_00_0214'),
    ('cd_phm_00_hel_00_0503_c', 'cd_phw_00_hel_00_0214_d'),
    # Charter's Diving / Light Diving
    ('cd_phm_00_ub_00_0501', 'cd_phw_00_ub_00_0213'),
    ('cd_phm_00_hand_00_0501', 'cd_phw_00_hand_00_0213'),
    ('cd_phm_00_foot_00_0501', 'cd_phw_00_foot_00_0213'),
    ('cd_phm_00_hel_00_0501_c', 'cd_phw_00_hel_00_0213_d'),
    # Forsaken Oath Plate / Sunken Azuretide Plate
    ('cd_phm_00_ub_00_0506', 'cd_phw_00_ub_00_0218'),
    ('cd_phm_00_hand_00_0506', 'cd_phw_00_hand_00_0218'),
    ('cd_phm_00_foot_00_0506', 'cd_phw_00_foot_00_0218'),
    ('cd_phm_00_hel_00_0506_d', 'cd_phw_00_hel_00_0218_d'),
    # Wedding Attire, Gloves, Footwear: one item's variants
    ('cd_phm_00_ub_00_0512_sprv', 'cd_phw_00_ub_00_0211_index01_sprv'),
    ('cd_phm_00_hand_0105_index14', 'cd_phw_00_hand_00_0160_index03'),
    ('cd_phm_00_foot_0054_index07', 'cd_phw_00_foot_00_0163_index04'),
    # Sea Reaver's Hat / Stormlord Hat: the same model's counts
    ('cd_phm_00_hel_00_0505_dd', 'cd_phw_00_hel_00_0215_dd'),
    # Faded Guardian's Necklace
    ('cd_phm_00_necklace_0011', 'cd_phw_01_necklace_0011'),
]
# Kliff's parts in the DLC's items with no women's version and no rule yet.
# Left out: cd_phm_00_cloak_00_0376_y (the game's cloak rules name it, as others
# faf_port.py leaves out) and cd_phm_00_hel_empty (no model).
RESHAPED = [
    'cd_phm_00_bag_0072', 'cd_phm_00_bag_0074', 'cd_phm_00_bag_0075',
    'cd_phm_00_cloak_00_0494_s', 'cd_phm_00_cloak_00_0499_s',
    'cd_phm_00_foot_00_0494', 'cd_phm_00_foot_00_0498', 'cd_phm_00_foot_00_0499', 'cd_phm_00_foot_00_0504',
    'cd_phm_00_hand_00_0493', 'cd_phm_00_hand_00_0494', 'cd_phm_00_hand_00_0498',
    'cd_phm_00_hel_00_0493_d', 'cd_phm_00_hel_00_0494_c', 'cd_phm_00_hel_00_0498_dd', 'cd_phm_00_hel_00_0499_dd',
    'cd_phm_00_hel_00_0507_dd', 'cd_phm_00_hel_00_0510_dd', 'cd_phm_00_hel_00_0511_dd', 'cd_phm_00_hel_set_0008_d',
    'cd_phm_00_ub_0054_03', 'cd_phm_00_ub_00_0378', 'cd_phm_00_ub_00_0493', 'cd_phm_00_ub_00_0494',
    'cd_phm_00_ub_00_0498', 'cd_phm_00_ub_00_0499', 'cd_phm_00_ub_00_0505',
]
ROWS = r'^character/(bin__/prefab/.*\.prefab|model/.*\.pac|modelproperty/.*\.pac_xml|bin__/meshphysics/.*\.hkx)$'


def game_index_of_files():
    """Path -> entry for the character files; the DLC's win."""
    files = {e['path']: e for e in game_files.entries(ROWS)}
    files.update({e['path']: e for e in game_dlc.entries(ROWS)})
    return files


def copy_of(path):
    folder, name = path.rsplit('/', 1)
    return f'{folder}/zz_{name[3:]}' if name.startswith('cd_') else None


def fitted(model):
    return os.path.join(FITTED, *model.split('/'))


def prefab_paths(files):
    return {p.rsplit('/', 1)[1][:-len('.prefab')]: p for p in files if p.endswith('.prefab')}


def models_of(data):
    return sorted({m.decode() for m in re.findall(rb'character/model/[ -~]+?\.pac', data)})


def reshaped_parts(files=None):
    """{part: its copy} for the RESHAPED parts with a fitted model."""
    files = files or game_index_of_files()
    prefabs = prefab_paths(files)
    out = {}
    for part in RESHAPED:
        data = game_files.read(files[prefabs[part]])
        if any(copy_of(m) and os.path.exists(fitted(m)) for m in models_of(data)):
            out[part] = 'zz_' + part[3:]
        else:
            print('no fitted model for', part)
    return out


def reshaped_files(files, have):
    """The new files: path -> bytes, for the copies the package doesn't have yet."""
    prefabs = prefab_paths(files)
    out = {}
    for part in reshaped_parts(files):
        data = game_files.read(files[prefabs[part]])
        for m in models_of(data):
            copy = copy_of(m)
            if not copy or not os.path.exists(fitted(m)):
                continue
            data = data.replace(m.encode(), copy.encode())
            out[copy] = open(fitted(m), 'rb').read()
            sub = m[len('character/model/'):-len('.pac')]
            zsub = copy[len('character/model/'):-len('.pac')]
            for src, dst in ((f'character/modelproperty/{sub}.pac_xml', f'character/modelproperty/{zsub}.pac_xml'),
                             (f'character/bin__/meshphysics/{sub}.hkx', f'character/bin__/meshphysics/{zsub}.hkx')):
                if src in files:
                    out[dst] = game_files.read(files[src])
        out[copy_of(prefabs[part])] = data
    return {p: d for p, d in out.items() if p not in have}


def dye_tables(names, stage):
    """The dye table for the package's zz_ models: armor_dyes only reads their paths."""
    shutil.rmtree(stage, ignore_errors=True)
    group = os.path.join(stage, 'g')
    for name in names:
        full = os.path.join(group, *name.split('/'))
        os.makedirs(os.path.dirname(full), exist_ok=True)
        open(full, 'wb').close()
    armor_dyes.build(group, os.path.join(stage, 'o'))
    tables = {}
    for suffix in ('.staticinfoheader', '.staticinfobody'):
        tables[DYES + suffix] = open(os.path.join(stage, 'o', *(DYES + suffix).split('/')), 'rb').read()
    shutil.rmtree(stage)
    return tables


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    source_zip, version, out = sys.argv[1:]
    known = {n.lower() for n, _, _ in pappt.records(game_dlc.part_table())[0]}
    missing = [p for pair in PAIRS for p in pair if p.lower() not in known]
    if missing:
        raise SystemExit(f'not in the DLC part table: {missing}')

    z = zipfile.ZipFile(source_zip)
    top = 'Female Armor Fit/0009/'
    dyes_top = 'Female Armor Fit Dyes/0008/'
    common = z.read(top + COMMON).decode('utf-8-sig').replace('\r\n', '\n')
    bodies = re.search(r'<PartPrefabGroup Name="FemaleFitBodies">\n(.*?)</PartPrefabGroup>', common, re.S).group(1)
    ours = {s.lower() for s in re.findall(r'SourcePartPrefab="([^"]+)"', common.split('<!-- Female Armor Fit -->')[1])}
    games = {e['path']: game_files.read(e).decode('utf-8-sig').replace('\r\n', '\n')
             for e in game_files.entries('^' + FOLDER + r'[^/]+\.xml$')}

    files = game_index_of_files()
    copies = reshaped_parts(files)
    table = open(SHARED_TABLE, 'rb').read()
    names = {n for n, _, _ in pappt.records(table)[0]}
    absent = [c for c in copies.values() if c not in names]
    if absent:
        raise SystemExit(f'not in the shared part table, run build_data.py first: {absent}')

    changed, added = {}, []
    for source, target in PAIRS + list(copies.items()):
        if source.lower() in ours:
            raise SystemExit(f'the package already has a rule on {source}')
        rule = re.compile(r'(<Condition SourcePartPrefab="' + re.escape(source) + r'">\s*)', re.I)
        path = next((p for p, t in games.items() if rule.search(t)), None)
        if path is None:
            added.append((source, target))
            continue
        text = changed.get(path, games[path])
        changed[path] = rule.sub(lambda m: m.group(1) + f'<If Type="Match" TargetPartPrefab="{target}" MatchPartPrefabGroup="{GROUP}"/>\n\t', text, count=1)
        print(f'  {path.rsplit("/", 1)[1]}: {source} -> {target}')

    group = f'<PartPrefabGroup Name="{GROUP}">\n{bodies}</PartPrefabGroup>\n\n'
    for path, text in changed.items():
        at = re.search(r'<PartPrefabGroup|<Condition', text).start()
        changed[path] = text[:at] + group + text[at:]

    lines = []
    for source, target in added:
        lines += [f'<Condition SourcePartPrefab="{source}">',
                  f'\t<If Type="Match" TargetPartPrefab="{target}" MatchPartPrefabGroup="FemaleFitBodies"/>',
                  '</Condition>']
    common = common.rstrip() + '\n' + '\n'.join(lines) + '\n'

    have = {n[len(top):] for n in z.namelist() if n.startswith(top)}
    new_files = reshaped_files(files, have)
    tables = dye_tables(sorted(have | set(new_files)), os.path.join(ROOT, 'cache', 'faf_dlc_dyes'))

    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as new:
        for item in z.infolist():
            data = z.read(item.filename)
            if item.filename == top + COMMON:
                data = ('﻿' + common).encode('utf-8')
            elif item.filename == top + TABLE:
                data = table
            elif item.filename.startswith(dyes_top) and item.filename[len(dyes_top):] in tables:
                data = tables[item.filename[len(dyes_top):]]
            elif item.filename.endswith('mod.json'):
                info = json.loads(data.decode('utf-8'))
                info['modinfo']['version'] = version
                data = json.dumps(info, indent=2).encode('utf-8')
            new.writestr(item, data)
        for path, text in changed.items():
            new.writestr(top + path, ('﻿' + text).encode('utf-8'))
        for path, data in sorted(new_files.items()):
            new.writestr(top + path, data)
    print(f'{len(PAIRS)} parts to women\'s versions, {len(copies)} reshaped, {len(new_files)} new files; '
          f'{out} {os.path.getsize(out) / 1e6:.1f} MB')


if __name__ == '__main__':
    main()
