"""Private eyes for the player characters, so a chosen eye colour does not
reach NPCs.

The eye colour swaps the iris texture while the game reads an eye model's
material file (eyes.cpp). The game reads each file once and shares it, and
NPC heads use the same eye files as the player heads: they got the colour
too. Each player character gets copies of the eye models under its own
prefix, and copies of the heads that use them:

  zk_... Kliff    zd_... Damiane    zo_... Oongka     (instead of cd_...)
  phm_k0_... / phm_d0_... / phm_o0_...   (for a name without the prefix,
  phm_00_..., since the 2026-10-30 update: the first digit; names.copy_name)

Per head:        character/bin__/prefab/<dir>/<prefix><name>.prefab
                 (the eye models' paths replaced by the character's copies)
Per eye model:   character/model/<dir>/<prefix><name>.pac
                 character/modelproperty/<dir>/<prefix><name>.pac_xml
                 ("eye" in the name written "eie", see model_copy_name)
Part table:      character/bin__/partprefabtable.pappt with the head copies

The copies' iris texture paths are marked with the prefix (zk_phm_00_eye_iris_
... instead of cd_phm_00_eye_iris_...): the plugin points them at the chosen
colour's texture, or back at the original, while the game reads them - only
these files, NPC eyes are never touched. It also gives each character the
copy of their head.

Also rewrites each character's head lists (slots 1 and 5 of
meshparam_example_kliff/damian/oongka.xml in <meshparam dir>) to their copies, and writes the copied heads to
<list file> for the plugin.

Usage: python private_eyes.py <out dir> <meshparam dir> <list file> [head name ...]
       (default: every head the editor offers, see build/bin64/CharacterCreator/menu.txt)
"""
import os
import re
import sys

import game_files
import names
import pappt

HERE = os.path.dirname(os.path.abspath(__file__))
MENU = os.path.join(HERE, '..', 'build', 'bin64', 'CharacterCreator', 'menu.txt')
TABLE = 'character/bin__/partprefabtable.pappt'
# An iris texture path: character/texture/<name>.dds, the name cd_phm_00_eye_iris_...
# or (since the 2026-10-30 update) phm_00_eye_iris_... / PHM_00_Eye_iris_...
IRIS = re.compile(rb'character/texture/((?:cd_)?[A-Za-z]{3}_0\d_[Ee]ye_iris_[A-Za-z0-9_]*\.dds)')
# Room for the longest colour's path (eyes.cpp EYE_COLOURS, 54 characters).
IRIS_ROOM = 72
PREFIXES = {'zk_': 'Kliff', 'zd_': 'Damiane', 'zo_': 'Oongka'}
HEAD_LISTS = {'zk_': 'meshparam_example_kliff.xml', 'zd_': 'meshparam_example_damian.xml',
              'zo_': 'meshparam_example_oongka.xml'}
HEAD_SLOTS = (1, 5)


def copy_name(path, prefix):
    folder, name = path.rsplit('/', 1)
    copy = names.copy_name(name, prefix)
    return f'{folder}/{copy}' if copy else None


def model_copy_name(path, prefix):
    """An eye model's copy: DMM sends loose files named ...eye... down its
    own eye route, where the game then fails to load them (a crash), so the
    copies say "eie" instead (same length)."""
    name = copy_name(path, prefix)
    folder, file = name.rsplit('/', 1)
    return f'{folder}/{file.replace("eye", "eie")}'


def write(out_dir, path, data):
    full = os.path.join(out_dir, path)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    open(full, 'wb').write(data)


def offered_heads(menu=MENU):
    return sorted({line.split()[6] for line in open(menu, encoding='utf-8') if line.startswith('mesh 1 ')})


def build(out_dir, meshparam_dir, list_file, heads=None, menu=MENU, table_path=None):
    """table_path: the part table to add the copies to (default the game's).
    Female Armor Fit's table (the game's with its armor copies) makes one
    table both packages can ship."""
    heads = heads or offered_heads(menu)
    index = {e['path']: e for e in game_files.entries(
        r'^character/(bin__/prefab/.*/head/.*\.prefab|modelproperty/.*/head/.*\.pac_xml)$')}
    prefab_of = {p.rsplit('/', 1)[1][:-len('.prefab')]: p for p in index if p.endswith('.prefab')}

    has_iris = {}
    copies = {}
    eye_models = set()
    for head in heads:
        path = prefab_of.get(head)
        if not path or not names.can_copy(head):
            print('skipped', head, '(no prefab)')
            continue
        data = game_files.read(index[path])
        models = sorted(set(m.decode() for m in re.findall(rb'character/model/[ -~]+?\.pac', data)))
        eyes = []
        for m in models:
            prop = 'character/modelproperty/' + m[len('character/model/'):-len('.pac')] + '.pac_xml'
            if m not in has_iris:
                has_iris[m] = prop in index and IRIS.search(game_files.read(index[prop])) is not None
            if has_iris[m] and names.can_copy(m.rsplit('/', 1)[1]):
                eyes.append((m, prop))
        if not eyes:
            print('skipped', head, '(no eyes with an iris)')
            continue
        for prefix in PREFIXES:
            new = data
            for m, prop in eyes:
                new = new.replace(m.encode(), model_copy_name(m, prefix).encode())
                eye_models.add((m, prop, prefix))
            write(out_dir, copy_name(path, prefix), new)
            copies[head] = copies.get(head, []) + [names.copy_name(head, prefix)]

    models = {}
    for m, prop, prefix in sorted(eye_models):
        if m not in models:
            models[m] = next(game_files.entries('^' + re.escape(m) + '$'))
        write(out_dir, model_copy_name(m, prefix), game_files.read(models[m]))
        # The iris paths are marked with the character's prefix (same length)
        # and padded after the name: the plugin writes the chosen colour's
        # path, or the original texture's, into the game's own text (a value
        # pointed at the plugin's text crashed the game when freed) - these
        # copies need the plugin.
        marked = IRIS.sub(lambda t: (b'character/texture/' + names.copy_name(t.group(1).decode(), prefix).encode()).ljust(IRIS_ROOM, b'_'),
                          game_files.read(index[prop]))
        write(out_dir, model_copy_name(prop, prefix), marked)

    table = (open(table_path, 'rb').read() if table_path else
             game_files.read(next(game_files.entries('^' + re.escape(TABLE) + '$'))))
    added_total = 0
    for prefix in PREFIXES:
        table, added = pappt.add_copies(table, {h: names.copy_name(h, prefix) for h in copies})
        added_total += added
    write(out_dir, TABLE, table)

    # Each character's head lists name their own copies: the Head entry
    # (ParamDesc Index="1") and slot 5, which the plugin sets to match the
    # head (menu.cpp) - the head the character is finally built with.
    for prefix, name in HEAD_LISTS.items():
        path = os.path.join(meshparam_dir, name)
        raw = open(path, 'rb').read()
        text = raw.decode('utf-8-sig')
        for index in HEAD_SLOTS:
            head = re.search(rf'<ParamDesc Index="{index}".*?</ParamDesc>', text, re.S)
            block = re.sub(r'MeshFileName="([^"]+)"',
                           lambda m: f'MeshFileName="{names.copy_name(m.group(1), prefix)}"' if m.group(1) in copies else m.group(0),
                           head.group(0))
            text = text[:head.start()] + block + text[head.end():]
        open(path, 'wb').write((b'\xef\xbb\xbf' if raw[:3] == b'\xef\xbb\xbf' else b'') + text.encode('utf-8'))
    open(list_file, 'w', encoding='utf-8').write(''.join(h + chr(10) for h in sorted(copies)))
    print(f'{len(copies)} heads x {len(PREFIXES)} characters ({added_total} added to the part table), '
          f'{len(models)} eye models x {len(PREFIXES)}')


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    build(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:])


if __name__ == '__main__':
    main()
