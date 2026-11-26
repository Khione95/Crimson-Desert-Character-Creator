"""Spare heads for a new eye colour without another face.

A new eye colour shows once the game reads a character's eye files again,
which it does only after no head wears them. The plugin used to switch the
head to another one for a second; now each character's head list has hidden
spares, one per kind of head record, which the plugin makes the head worn
now, with a second copy of its eyes, just before switching to one
(headspare.cpp): the same face, its eyes read anew in the new colour, and the
head's own eyes free to be read anew when it comes back. A spare is the kind
of the head it is made: the game takes a head's parts (Head, EyeLeft, ...)
from its record in the part table, and a record of another kind crashed the
game (its parts not in the prefab).

  second eye copies   yk_... / phm_q0_...  (Kliff; yd_ / r Damiane, yo_ / u Oongka):
                      the same files as the private eyes (private_eyes.py), so the
                      plugin's iris marks inside them still say whose they are
  spares              a head copy under the second mark, in the part table, its
                      prefab and face shape file loose (the plugin writes both)
  eye_spares.txt      for the plugin: per character the eye pairs, each head
                      option's prefab, face shape and spare, the spares

Run at the end of build_data.py, on the finished lists (after private_shapes.py
and face_sliders.py, which then never see the spares).
"""
import os
import re

import names
import pappt

TABLE = 'character/bin__/partprefabtable.pappt'
SHAPES = 'character/binary/skeletonvariation/'
CHARACTERS = (('zk_', 'yk_', 'meshparam_example_kliff.xml'), ('zd_', 'yd_', 'meshparam_example_damian.xml'),
              ('zo_', 'yo_', 'meshparam_example_oongka.xml'))
SECOND_LETTERS = {'yk_': 'q', 'yd_': 'r', 'yo_': 'u'}


def marked(name, prefix):
    """Whether a file or part name carries this character's mark."""
    return name.startswith(prefix) or (bool(re.match(r'(?i)p[a-z]{2}_[a-z]\d', name)) and name[4] == names.LETTERS[prefix])


def second(name, prefix, other):
    """The name under the second mark (same length)."""
    if name.startswith(prefix):
        return other + name[len(prefix):]
    return name[:4] + SECOND_LETTERS[other] + name[5:]


def read(out_dir, path):
    return open(os.path.join(out_dir, *path.split('/')), 'rb').read()


def write(out_dir, path, data):
    full = os.path.join(out_dir, *path.split('/'))
    os.makedirs(os.path.dirname(full), exist_ok=True)
    open(full, 'wb').write(data)


def build(out_dir, meshparam_dir, info_file):
    prefabs = {}
    for folder, _, files in os.walk(os.path.join(out_dir, 'character', 'bin__', 'prefab')):
        for f in files:
            if f.endswith('.prefab'):
                path = os.path.relpath(os.path.join(folder, f), out_dir).replace(os.sep, '/')
                prefabs[f[:-len('.prefab')].lower()] = path

    table = read(out_dir, TABLE)
    lines = []
    for ch, (prefix, other, list_name) in enumerate(CHARACTERS):
        path = os.path.join(meshparam_dir, list_name)
        raw = open(path, 'rb').read()
        text = raw.decode('utf-8-sig')
        pd = re.search(r'<ParamDesc\s+Index="1".*?</ParamDesc>', text, re.S)
        sets = list(re.finditer(r'<MeshSet\b([^>]*)>(.*?)</MeshSet>', pd.group(0), re.S))

        # Each head option the character's own copy of, with its face shape.
        heads = []
        for i, ms in enumerate(sets):
            part = re.search(r'MeshFileName="([^"]+)"', ms.group(2))
            shape = re.search(r'SkeletonVariation="([^"]+)"', ms.group(1))
            prefab = prefabs.get(part.group(1).lower()) if part else None
            if not (part and shape and prefab and marked(part.group(1), prefix)):
                continue
            if not os.path.exists(os.path.join(out_dir, *(SHAPES + shape.group(1)).split('/'))):
                continue
            heads.append((i, part.group(1), prefab, SHAPES + shape.group(1)))

        # The character's eye models in those heads, and their second copies.
        pairs = {}
        for _, _, prefab, _ in heads:
            for m in re.findall(rb'character/model/[ -~]+?\.pac', read(out_dir, prefab)):
                model = m.decode()
                folder, file = model.rsplit('/', 1)
                if marked(file, prefix) and model not in pairs:
                    pairs[model] = f'{folder}/{second(file, prefix, other)}'
        for model, copy in pairs.items():
            write(out_dir, copy, read(out_dir, model))
            prop = 'character/modelproperty/' + model[len('character/model/'):-len('.pac')] + '.pac_xml'
            write(out_dir, 'character/modelproperty/' + copy[len('character/model/'):-len('.pac')] + '.pac_xml',
                  read(out_dir, prop))

        def with_second_eyes(data):
            for model, copy in pairs.items():
                data = data.replace(model.encode(), copy.encode())
            return data

        # The spares: one per kind of head record (its folder and parts - the
        # game takes a head's parts from its record, which must fit the prefab
        # the plugin writes), a copy of the first head of that kind under the
        # second mark, hidden at the end of the list. The barber's copy and the
        # character share them (headspare.cpp).
        records = {n: table[s:e] for n, s, e in pappt.records(table)[0]}
        kinds = {}
        for i, part, prefab, shape in heads:
            record = records[part]
            kinds.setdefault(record[1 + record[0]:], []).append((i, part, prefab, shape))
        added = ''
        spares = {}
        for n, group in enumerate(kinds.values()):
            _, part, prefab, shape = group[0]
            name = second(part, prefix, other)
            spare_prefab = prefab.rsplit('/', 1)[0] + f'/{name}.prefab'
            spare_shape = shape.rsplit('/', 1)[0] + f'/cc_spare_head_{prefix[1]}{n:02d}.pabc'
            write(out_dir, spare_prefab, with_second_eyes(read(out_dir, prefab)))
            write(out_dir, spare_shape, read(out_dir, shape))
            table, added_one = pappt.add_copies(table, {part: name})
            if added_one != 1:
                raise SystemExit(f'eye spares: {name} not added to the part table')
            option = len(sets) + n
            added += (f'\t\t<MeshSet Index="{option}" ShowInGame="False" SkeletonVariation="{spare_shape[len(SHAPES):]}" '
                      f'UseSkeletonVariation="True">\n\t\t\t<MeshList MeshFileName="{name}"/>\n\t\t</MeshSet>\n')
            lines.append(f'spare {ch} {option} {spare_prefab} {spare_shape}')
            for i, _, _, _ in group:
                spares[i] = option
        if len(sets) + len(kinds) > 255:
            raise SystemExit(f'eye spares: {list_name} has {len(sets)} heads, no room for {len(kinds)} spares')

        block = pd.group(0)
        end = block.rindex('</ParamDesc>')
        block = block[:end].rstrip() + '\n' + added + '\t' + block[end:]
        text = text[:pd.start()] + block + text[pd.end():]
        open(path, 'wb').write((b'\xef\xbb\xbf' if raw[:3] == b'\xef\xbb\xbf' else b'') + text.encode('utf-8'))

        lines += [f'eye {ch} {a} {b}' for a, b in sorted(pairs.items())]
        lines += [f'head {ch} {i} {prefab} {shape} {spares[i]}' for i, _, prefab, shape in heads]
        print(f'  {list_name}: {len(heads)} heads, {len(pairs)} eye models copied, {len(kinds)} spares at {len(sets)}..{len(sets) + len(kinds) - 1}')

    write(out_dir, TABLE, table)
    with open(info_file, 'w', encoding='utf-8') as f:
        f.write(''.join(line + chr(10) for line in lines))
