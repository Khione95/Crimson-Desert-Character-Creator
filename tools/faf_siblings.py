"""Female Armor Fit: an item's other men's variants take the rule of the variant beside them.

An item lists its variants side by side, each a part and who wears it, and the game can
give a woman a variant not marked for Kliff (Martial Monk's Cloth Robe gave
cd_m0001_00_orcumer_ub_0003, seen in the Module's test). fam_sets.siblings finds them (the
Module's way, tested there): a man's part next to a part with a rule, in the same slot,
takes that rule's target - an existing copy or women's part, so the part table and the dye
rows stay as they are. Repeated until nothing new is found. Left out: parts any of the
game's rule files name (a second rule crashes the game as it starts), the items' dropped
models, parts that already have a rule.

The last step of a Female Armor Fit build: faf_port.py, faf_dlc_women.py, then this. A
package without the DLC's rules is refused (1.0.11 went out without them).
Usage: python faf_siblings.py <package zip> <new zip>
"""
import json
import os
import re
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import faf_dlc_women as D
import fam_sets as S
import game_dlc
import game_files
import pappt

TOP = 'Female Armor Fit/0009/'
COMMON = TOP + D.COMMON
# Only the package's own rules: an If matched on its women's bodies (FemaleFitBodies, and
# FemaleFitBodiesDlc in the copies of the game's rule files, whose other Ifs are the game's -
# helm_type's slim helmets under a hood are not women's versions).
CONDITION = re.compile(r'<Condition SourcePartPrefab="([^"]+)">(.*?)</Condition>', re.S)
OURS = re.compile(r'<If [^>]*?TargetPartPrefab="([^"]+)"[^>]*?MatchPartPrefabGroup="FemaleFitBodies(?:Dlc)?"')


def own_rules(text):
    for source, body in CONDITION.findall(text):
        m = OURS.search(body)
        if m:
            yield source, m.group(1)


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    source_zip, out = sys.argv[1:]
    z = zipfile.ZipFile(source_zip)
    names = set(z.namelist())
    common = z.read(COMMON).decode('utf-8-sig').replace('\r\n', '\n')
    table = {}
    for name in names:
        if name.startswith(TOP + D.FOLDER) and name.endswith('.xml'):
            for s, t in own_rules(z.read(name).decode('utf-8-sig', 'replace')):
                table.setdefault(s, t)
    lower = {s.lower() for s in table}
    missing = [a for a, _ in D.PAIRS if a.lower() not in lower]
    if missing:
        raise SystemExit(f'the package has no rules for the DLC\'s armor ({len(missing)} pairs missing): run faf_dlc_women.py first')

    # A rule whose target no part table has (the game renamed cd_phm_00_hel_0202 to ..._w in
    # 2026-11-26, and the shared table took its copies from older rules) points at nothing:
    # taken out, the part stays as the game has it until its copy is in the table.
    parts = {n.lower() for n, _, _ in pappt.records(z.read(TOP + D.TABLE))[0]}
    parts |= {n.lower() for n, _, _ in pappt.records(game_dlc.part_table())[0]}
    dead = sorted(s for s, t in table.items() if t.lower() not in parts)
    for s in dead:
        common, n = re.subn(r'<Condition SourcePartPrefab="' + re.escape(s) + r'">\s*<If [^>]*/>\s*</Condition>\n?', '', common)
        if n != 1:
            raise SystemExit(f'the rule on {s} is not in {D.COMMON} as one If')
        print(f'  taken out (its target is in no part table): {s} -> {table.pop(s)}')
    lower = {s.lower() for s in table}

    games = set()
    for e in game_files.entries('^' + D.FOLDER + r'[^/]+\.xml$'):
        games |= {s.lower() for s in re.findall(r'SourcePartPrefab="([^"]+)"', game_files.read(e).decode('utf-8-sig', 'replace'))}

    added = {}
    while True:
        more = {k: v for k, v in S.siblings({**table, **added}).items()
                if k not in added and k.lower() not in lower and k.lower() not in games and 'dropitem' not in k.lower()}
        if not more:
            break
        added.update(more)

    lines = []
    for source, target in sorted(added.items()):
        lines += [f'<Condition SourcePartPrefab="{source}">',
                  f'\t<If Type="Match" TargetPartPrefab="{target}" MatchPartPrefabGroup="FemaleFitBodies"/>',
                  '</Condition>']
        print(f'  {source} -> {target}')
    common = common.rstrip() + '\n' + '\n'.join(lines) + '\n'

    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as new:
        for item in z.infolist():
            data = z.read(item.filename)
            if item.filename == COMMON:
                data = ('﻿' + common).encode('utf-8')
            new.writestr(item, data)
    print(f'{len(added)} siblings take their neighbour\'s rule, {len(dead)} rules without a target taken out; '
          f'{out} {os.path.getsize(out) / 1e6:.1f} MB')


if __name__ == '__main__':
    main()
