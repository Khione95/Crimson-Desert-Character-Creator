"""Female Armor Module's release: men's armor changed to a women's armor on female
bodies (the game's conditional part rules), with item icons of what is worn.

Since the game's update of 2026-10-30 the module's old form no longer worked:
- its rules matched the female bodies by their old names (cd_phw_00_nude_...);
- the game lists the rules folder from its archives, so its new rule files
  were never read: the rules now go at the end of the game's common rules;
- item icons were changed in stringinfo.pabgb, a table of a form that is gone.
  Now the item's icon file itself holds the new picture: no table is touched,
  and Character Creator's copy of the icon list stays the only one.

A part the game's rules name can't have a second rule (the game crashes as it
starts): that rule gets an If of ours first, in a copy of that rules file.

The swaps: the module's hand-picked ones, the game's own women's versions
(Damiane's variant of the item; the DLC's in faf_dlc_women.PAIRS), and for the
rest the choices made with fam_match.py.

The icons: the women's part's own icon in the game, else the module's old one,
else a picture made with fam_render.py.

Women's chests with a built-in cloak: women wear a copy with its cloak hidden,
which leaves the cloak slot free for a real cloak (the user's Cloak Remover's way).
The copy's prefab and part table record call the cloak's part Cvoak, and the player
descriptions Character Creator ships say <PartInOutSocket PartName="Cvoak"
Visible="Out"/>, which hides it. The copies are in the part table Character Creator
and this module share, so: fam_build.py --list, then build_data.py and the plugins,
then this.

The dye table (fam_dyes.py) is a mod of its own beside it, Female Armor Module Dyes,
as loose files DMM injects, as Female Armor Fit's.

Usage: python fam_build.py --list      writes game_data/fam_cloakless.json
       python fam_build.py <version> [name ending]   writes dist/Female Armor Module <version>[ ending].zip
"""
import collections
import glob
import io
import json
import os
import re
import shutil
import sys
import zipfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fam_direct
import fam_dyes
import fam_match
import fam_plan
import fam_render
import fam_sets
import game_dlc
import game_files as G
import icon_meshes as M
import pappt

ROOT = os.path.join(HERE, '..')
NAME = 'Female Armor Module'
FOLDER = fam_plan.FOLDER
COMMON = FOLDER + 'conditionalpartprefab_common.xml'
GROUP = 'FemaleArmorModuleBodies'
RENDERS = os.path.join(ROOT, 'cache', 'fam_icons')
OLD_ICONS = os.path.join(fam_plan.OLD, NAME + ' - Chest and Gloves', '0012', 'ui', 'texture', 'icon')
BODIES = re.compile(r'^(cd_)?p[hgod]w_00_nude', re.I)
ICON_SIZE = 256
CLOAKLESS = os.path.join(HERE, 'game_data', 'fam_cloakless.json')
CLOAKLESS_RENDERS = os.path.join(ROOT, 'cache', 'fam_icons_nocloak')
SHARED_TABLE = os.path.join(ROOT, 'build', 'Character Creator', '0009', 'character', 'bin__', 'partprefabtable.pappt')
TABLE = 'character/bin__/partprefabtable.pappt'
NAMED_CLOAK = b'\x05\0\0\0Cloak'
NAMED_NO_CLOAK = b'\x05\0\0\0Cvoak'
NO_CLOAK = set()
DYE_TABLE = 'gamedata/binarystaticinfo__/bin/partprefabdyeslotinfo'
CLOAK_CLOSE = 0.8


def swaps():
    """{man's part: women's part}, and the new ones (for the review sheet)."""
    plan = json.load(open(fam_plan.PLAN))
    matches = json.load(open(fam_match.MATCHES))
    scores = json.load(open(fam_match.SCORES))
    choices = json.load(open(fam_match.CHOICES))
    out = {}
    out.update(plan['damiane'])
    out.update(plan['pairs'])
    out.update(plan['old'])
    for part, target in choices['old_fixes'].items():
        if target:
            out[part] = target
        else:
            out.pop(part, None)
    new = {}
    new.update(choices['carried'])
    new.update({k: v for k, v in choices['chosen'].items() if v})
    # Cloaks: the women's are few. Only a close one, or the man's cloak's own
    # women's model: a cloak with none stays as it is.
    for part, found in matches.items():
        if fam_plan.slot(part) == 'cloak' and found:
            number = re.search(r'cloak_\d+_(\d+)', part)
            same = number and next((w for w in found if f'cloak_00_{number.group(1)}' in w or f'cloak_01_{number.group(1)}' in w), None)
            if same:
                new[part] = same
            elif scores.get(part, 9) <= CLOAK_CLOSE:
                new[part] = found[0]
    new = {k: v for k, v in new.items() if k not in out or k in choices['carried']}
    out.update(new)
    # A direct women's counterpart comes first, hand-picked swaps included.
    direct = json.load(open(fam_direct.OUT))
    for part, target in direct.items():
        if out.get(part, '').lower() != target.lower():
            new[part] = target
    out.update(direct)
    for part, target in list(plan['damiane'].items()) + list(plan['pairs'].items()):
        if part not in direct and out.get(part, '').lower() != target.lower():
            new[part] = target
            out[part] = target
    # A set's pieces become one women's set, those with a direct counterpart aside.
    fixed = set(direct) | set(plan['damiane']) | set(plan['pairs'])
    changes, report = fam_sets.consistent(out, fixed, plan['women'])
    out.update(changes)
    new.update(changes)
    json.dump(report, open(os.path.join(ROOT, 'cache', 'fam_set_report.json'), 'w'), indent=1)
    # Parts the game changes with their state (a cloak open or closed): a rule of
    # ours first would freeze them, so they stay as they are.
    state = {s.lower() for e in G.entries('^' + FOLDER + r'conditionalpartprefab_(cloak_op|bag_type|head)\.xml$')
             for s in re.findall(r'SourcePartPrefab="([^"]+)"', G.read(e).decode('utf-8-sig', 'replace'))}
    for part in [p for p in out if p.lower() in state]:
        out.pop(part)
        new.pop(part, None)
    print(f'{len(fixed & set(out))} pieces with a direct counterpart; {len(changes)} pieces changed to their set\'s women\'s set', flush=True)
    return out, new


def review(new, fixes, icons):
    """Sheets of the new swaps and the old ones changed: the man's icon, then what women wear."""
    folder = os.path.join(ROOT, 'dist', 'Female Armor Module review')
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    rows = sorted(list(new.items()) + list(fixes.items()), key=lambda r: (fam_plan.slot(r[0]) or '', r[0]))
    columns, lines, cell = 4, 9, 128
    for start in range(0, len(rows), columns * lines):
        page = rows[start:start + columns * lines]
        sheet = Image.new('RGB', (columns * cell * 2, cell * ((len(page) + columns - 1) // columns)), (60, 60, 60))
        for i, (source, target) in enumerate(page):
            x, y = (i % columns) * cell * 2, (i // columns) * cell
            sheet.paste((35, 45, 70), (x, y, x + cell, y + cell))
            for j, im in enumerate((icon_image(source, icons), icon_image(target, icons))):
                if im is not None:
                    im = im.convert('RGBA').resize((cell, cell))
                    sheet.paste(im, (x + j * cell, y), im)
        sheet.save(os.path.join(folder, f'new swaps {start // (columns * lines) + 1:02d}.png'))
    with open(os.path.join(folder, 'new swaps.txt'), 'w') as f:
        for source, target in rows:
            f.write(f'{source} -> {target}\n')
    return len(rows)


def icon_image(part, icons):
    bare = os.path.join(CLOAKLESS_RENDERS, part + '.png')
    if part.lower() in NO_CLOAK and os.path.exists(bare):
        return Image.open(bare)
    e = fam_match.icon_of(part, icons)
    made = os.path.join(RENDERS, part + '.png')
    preview = os.path.join(fam_plan.PREVIEWS, part + '.png')
    if e:
        return M.texture(e['path'])
    if old_icon(part):
        return Image.open(old_icon(part))
    if os.path.exists(made):
        return Image.open(made)
    return Image.open(preview) if os.path.exists(preview) else None


def table_slots(data):
    """{part: its slots} of a part table."""
    out = {}
    for name, start, _ in pappt.records(data)[0]:
        p = start
        for _ in range(3):
            p += 1 + data[p]
        p += 1
        p += 1 + data[p] + 1
        count = data[p]
        p += 1
        slots = []
        for _ in range(count):
            k = data[p]
            slots.append(data[p + 1:p + k].rstrip(b'\0').decode('latin-1'))
            p += 1 + k + 1
        out[name] = slots
    return out


def cloak_carriers(table):
    """{women's part with a built-in cloak, as the part table has its name: its copy's name}."""
    slots = table_slots(G.read(next(G.entries(r'^character/bin__/partprefabtable\.pappt$'))))
    slots.update(table_slots(game_dlc.part_table()))
    real = {k.lower(): k for k in slots}
    out = {}
    for target in set(table.values()):
        name = real[target.lower()]
        if fam_plan.slot(name) != 'cloak' and 'Cloak' in slots[name]:
            if not name.startswith('cd_'):
                raise SystemExit(f'a part without cd_: {name}')
            out[name] = 'zz_' + name[3:]
    return out


def copy_path(path):
    folder, name = path.rsplit('/', 1)
    return f'{folder}/zz_{name[3:]}'


def cloak_free_files(carriers):
    """path -> bytes: each copy's prefab, its cloak's part named Cvoak. Those that can't be made are left out."""
    M._load_index()
    files, failed = {}, []
    for part, copy in sorted(carriers.items()):
        entry = M.find_name(part + '.prefab', 'character/bin__/prefab/')
        data = G.read(entry)
        if NAMED_CLOAK not in data:
            failed.append((part, 'no cloak in its prefab'))
            continue
        files[copy_path(entry['path'])] = data.replace(NAMED_CLOAK, NAMED_NO_CLOAK)
    return files, failed


def old_icon(target):
    for p in glob.glob(os.path.join(OLD_ICONS, 'khione*.dds')):
        name = os.path.basename(p)[:-4].lower()
        if name.endswith('_' + target.lower()):
            return p
    return None


def icon_bytes(im):
    im = im.convert('RGBA').resize((ICON_SIZE, ICON_SIZE), Image.LANCZOS)
    out = io.BytesIO()
    im.save(out, format='DDS', pixel_format='DXT5')
    return out.getvalue()


def icons_for(table, icons):
    """{icon file's path in the game: its new DDS}."""
    wanted = collections.defaultdict(list)
    no_icon = []
    for source, target in table.items():
        e = fam_match.icon_of(source, icons)
        if e:
            wanted[target].append(e['path'])
        else:
            no_icon.append(source)
    bare = [t for t in wanted if t.lower() in NO_CLOAK]
    for start in range(0, len(bare), 30):
        fam_render.render(bare[start:start + 30], CLOAKLESS_RENDERS, size=ICON_SIZE, samples=48, threads=10, no_cloak=True)
        M_clear()
    to_render = [t for t in wanted if t.lower() not in NO_CLOAK and not fam_match.icon_of(t, icons) and not old_icon(t)]
    print(f'{len(wanted)} women\'s parts show an icon; {len(to_render)} pictures to make; items with no icon file of their own: {len(no_icon)}', flush=True)
    for start in range(0, len(to_render), 30):
        fam_render.render(to_render[start:start + 30], RENDERS, size=ICON_SIZE, samples=48, threads=10)
        M_clear()
    out, failed = {}, []
    for target, paths in wanted.items():
        e = fam_match.icon_of(target, icons)
        made = os.path.join(RENDERS, target + '.png')
        bare_made = os.path.join(CLOAKLESS_RENDERS, target + '.png')
        if target.lower() in NO_CLOAK and os.path.exists(bare_made):
            im = Image.open(bare_made)
        elif e:
            im = M.texture(e['path'])
        elif old_icon(target):
            im = Image.open(old_icon(target))
        elif os.path.exists(made):
            im = Image.open(made)
        else:
            failed.append(target)
            continue
        data = icon_bytes(im)
        for path in paths:
            out[path] = data
    return out, no_icon, failed


def M_clear():
    fam_render.L.small_texture.cache_clear()


def rules_of(table, bodies, games):
    changed, added = {}, []
    for source, target in sorted(table.items()):
        rule = re.compile(r'(<Condition\s+SourcePartPrefab="' + re.escape(source) + r'"\s*>\s*)', re.I)
        path = next((p for p, t in games.items() if rule.search(t)), None)
        if path is None:
            added.append((source, target))
            continue
        text = changed.get(path, games[path])
        changed[path] = rule.sub(lambda m, target=target: m.group(1) + f'<If Type="Match" TargetPartPrefab="{target}" MatchPartPrefabGroup="{GROUP}"/>\n\t', text, count=1)
    group = [f'<PartPrefabGroup Name="{GROUP}">'] + [f'\t<PartPrefab Name="{b}" WholeWord="True"/>' for b in bodies] + ['</PartPrefabGroup>', '']
    # Before the rules that use it, in each file.
    for path, text in changed.items():
        at = re.search(r'<PartPrefabGroup|<Condition', text).start()
        changed[path] = text[:at] + '\n'.join(group) + '\n' + text[at:]
    lines = list(group)
    for source, target in added:
        lines += [f'<Condition SourcePartPrefab="{source}">',
                  f'\t<If Type="Match" TargetPartPrefab="{target}" MatchPartPrefabGroup="{GROUP}"/>',
                  '</Condition>']
    common = changed.get(COMMON, games[COMMON])
    changed[COMMON] = common.rstrip() + f'\n\n<!-- {NAME} -->\n' + '\n'.join(lines) + '\n'
    return changed, len(added)


def main():
    if len(sys.argv) not in (2, 3):
        raise SystemExit(__doc__)
    if sys.argv[1] == '--list':
        table, _ = swaps()
        carriers = cloak_carriers(table)
        json.dump(carriers, open(CLOAKLESS, 'w'), indent=0, sort_keys=True)
        print(len(carriers), 'women\'s parts with a cloak ->', CLOAKLESS)
        return
    version = sys.argv[1]
    base = [n for n, _, _ in pappt.records(G.read(next(G.entries(r'^character/bin__/partprefabtable\.pappt$'))))[0]]
    dlc = [n for n, _, _ in pappt.records(game_dlc.part_table())[0]]
    known = {n.lower() for n in base + dlc}
    table, new = swaps()
    gone = {s: t for s, t in table.items() if s.lower() not in known or t.lower() not in known}
    if gone:
        raise SystemExit(f'parts the game does not have: {gone}')
    bodies = sorted(n for n in base + dlc if BODIES.match(n))
    # Without their cloaks: the icons from the part, the rules to the copy.
    carriers = cloak_carriers(table)
    listed = json.load(open(CLOAKLESS))
    shared = open(SHARED_TABLE, 'rb').read()
    in_table = {n for n, _, _ in pappt.records(shared)[0]}
    absent = [c for c in carriers.values() if c not in in_table]
    if carriers != listed or absent:
        raise SystemExit(f'run --list, build_data.py and make_release first: not in the shared table {absent}')
    free_files, free_failed = cloak_free_files(carriers)
    made = {p for p, c in carriers.items() if any(f.rsplit('/', 1)[1] == c + '.prefab' for f in free_files)}
    NO_CLOAK.update(p.lower() for p in made)
    icons_table = dict(table)
    # An item's other men's variants: rules only (their icon files may be other items').
    extra = fam_sets.siblings(table)
    table.update(extra)
    print(f'{len(extra)} other variants of items take the same swap', flush=True)
    table = {s: carriers[t2] if (t2 := {p.lower(): p for p in made}.get(t.lower())) else t for s, t in table.items()}
    games = {e['path']: G.read(e).decode('utf-8-sig').replace('\r\n', '\n') for e in G.entries('^' + FOLDER + r'[^/]+\.xml$')}
    changed, added = rules_of(table, bodies, games)
    icons = fam_match.icon_entries()
    pictures, no_icon, failed = icons_for(icons_table, icons)
    fixes = {k: v for k, v in json.load(open(fam_match.CHOICES))['old_fixes'].items() if v}
    print('review sheets for', review(new, fixes, icons), 'swaps', flush=True)

    ending = f' {sys.argv[2]}' if len(sys.argv) > 2 else ''
    out = os.path.join(ROOT, 'dist', f'{NAME} {version}{ending}.zip')
    dye_header, dye_body, dyes = fam_dyes.build({*icons_table.values()}, NO_CLOAK)
    print(f"dyes: {dyes['made']} models get rows; parts {dict(dyes['parts'])}; none: {dyes['none'][:30]}; some: {dyes['some'][:12]}", flush=True)
    info = {'modinfo': {'title': NAME, 'version': version, 'author': 'Khione95',
                        'description': 'On female characters, men\'s armor becomes a women\'s armor of the game that looks like it, with item icons to match.',
                        'note': 'Use instead of Female Armor Fit, not with it: both change the same parts. Needs Character Creator 9.1.25 or later: it hides the built-in cloaks.'}}
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr(f'{NAME}/mod.json', json.dumps(info, indent=2))
        for path, text in sorted(changed.items()):
            z.writestr(f'{NAME}/0009/{path}', ('﻿' + text).encode('utf-8'))
        for path, data in sorted(pictures.items()):
            z.writestr(f'{NAME}/0012/{path}', data)
        for path, data in sorted(free_files.items()):
            z.writestr(f'{NAME}/0009/{path}', data)
        z.writestr(f'{NAME}/0009/{TABLE}', shared)
        dye_info = {'modinfo': {'title': NAME + ' Dyes', 'version': version, 'author': 'Khione95',
                                'description': 'Lets the armor of Female Armor Module be dyed.', 'note': 'Use with Female Armor Module, not with Female Armor Fit Dyes.'}}
        z.writestr(f'{NAME} Dyes/mod.json', json.dumps(dye_info, indent=2))
        z.writestr(f'{NAME} Dyes/0008/{DYE_TABLE}.staticinfoheader', dye_header)
        z.writestr(f'{NAME} Dyes/0008/{DYE_TABLE}.staticinfobody', dye_body)
    kinds = collections.Counter(fam_plan.slot(s) or 'other' for s in table)
    print(f'{len(table)} swaps {dict(kinds)}: {added} in the common rules, {len(table) - added} in the game\'s rules; {len(pictures)} icons; '
          f'no icon file: {no_icon[:40]}; no picture: {failed}')
    print(f'{len(made)} chests without their cloaks, could not: {free_failed}')
    print(f'{out} {os.path.getsize(out) / 1e6:.1f} MB')


if __name__ == '__main__':
    main()
