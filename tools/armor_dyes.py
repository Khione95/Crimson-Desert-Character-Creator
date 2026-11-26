"""Dye slots for Female Armor Fit's reshaped models.

The game's dye slots per model (gamedata/binarystaticinfo__/bin/
partprefabdyeslotinfo.staticinfoheader / .staticinfobody):

  header: u16 count, then per entry: u32 key, the model's name (u32 length and
          text: its file name without .pac), u32 offset and u32 size in the body
  body:   per entry u32 key, u32 its index, u8 0, u32 count, the meshes' names, their
          dye slots (materials), and the model path the entry belongs to
  key:    hashlittle(model path, 810718), as the archive paths are hashed
  (Since the game update of 2026-11-26. 2026-11-13 to 2026-11-19 the header was
  (u32 key, u32 offset) per entry and a record began with the model's name and its
  key; before that the name was empty.)

The reshaped models are copies named zz_... (same length as cd_...), so they
had no entry and women could not dye the armor. Each gets a copy of its
original's entry, keyed and pointing at the copy.

Usage: python armor_dyes.py <Female Armor Fit group folder> <out folder>
       (writes <out>/gamedata/binarystaticinfo__/bin/partprefabdyeslotinfo.*)
"""
import os
import re
import struct
import sys

import game_dlc
import game_files
from paz_add import read_group

SEED = 810718
BASE = 'gamedata/binarystaticinfo__/bin/partprefabdyeslotinfo'


# Each entry's model name (the header holds them): key -> bytes.
NAMES = {}


def entries(header, body):
    """{key: record}, [(key, offset)] in the header's order."""
    count, = struct.unpack_from('<H', header, 0)
    at, rows, out = 2, [], {}
    for _ in range(count):
        key, n = struct.unpack_from('<II', header, at)
        NAMES[key] = header[at + 8:at + 8 + n]
        at += 8 + n
        offset, size = struct.unpack_from('<II', header, at)
        at += 8
        rows.append((key, offset))
        out[key] = body[offset:offset + size]
    if at != len(header):
        raise SystemExit('the dye table header is not as expected')
    return out, rows


def header_bytes(rows, body_size):
    """The header for rows [(key, offset)] (each record running to the next one's offset)."""
    ends = sorted({o for _, o in rows} | {body_size})
    following = {o: ends[ends.index(o) + 1] for o in ends[:-1]}
    out = bytearray(struct.pack('<H', len(rows)))
    for key, offset in rows:
        out += struct.pack('<I', key) + text(NAMES[key]) + struct.pack('<II', offset, following[offset] - offset)
    return bytes(out)


def model_name_size(record):
    """Bytes before the record's u8 0 and mesh count: its key and index."""
    return 8


def meshes(record):
    """A record's meshes as {lower name: bytes}: the model's name, u32 key, u8 0, u32 count,
    then per mesh a name, 3 slots, a look, u32 count and that many more looks (a look: 3
    kinds, 12 bytes, u8 model property or ff); the model path ends the record. None if not so."""
    def look(at):
        for _ in range(3):
            at += 4 + struct.unpack_from('<I', record, at)[0]
        return at + 12 + 1

    head = model_name_size(record)
    count, = struct.unpack_from('<I', record, head + 1)
    at, out = head + 5, {}
    for _ in range(count):
        start = at
        n, = struct.unpack_from('<I', record, at)
        name = record[at + 4:at + 4 + n].decode('latin-1').lower()
        at = look(at + 4 + n + 3)
        more, = struct.unpack_from('<I', record, at)
        at += 4
        for _ in range(more):
            at = look(at)
        out[name] = record[start:at]
    n, = struct.unpack_from('<I', record, at)
    return out if at + 4 + n == len(record) else None


def text(s):
    return struct.pack('<I', len(s)) + s


def build(group, out):
    header = game_files.read(next(game_files.entries('^' + BASE + r'\.staticinfoheader$')))
    body = game_files.read(next(game_files.entries('^' + BASE + r'\.staticinfobody$')))
    by_key, rows = entries(header, body)
    known = {}
    for record in by_key.values():
        parsed = meshes(record)
        if parsed is None:
            raise SystemExit('a dye record is not as expected: ' + record[-80:].decode('latin-1'))
        for name, mesh in parsed.items():
            known.setdefault(name, mesh)
    property_files = {e['path'].rsplit('/', 1)[1].lower(): e
                      for e in game_files.entries(r'^character/modelproperty/.*\.pac_xml$')}
    property_files.update({e['path'].rsplit('/', 1)[1].lower(): e
                           for e in game_dlc.entries(r'^character/modelproperty/.*\.pac_xml$')})

    # A loose folder (DMM 4.5 prefers those) or a packed group.
    if os.path.exists(os.path.join(group, '0.pamt')):
        paths = read_group(group)
    else:
        paths = [os.path.relpath(os.path.join(d, f), group).replace(os.sep, '/') for d, _, fs in os.walk(group) for f in fs]
    models = sorted(p for p in paths if p.startswith('character/model/') and
                    p.rsplit('/', 1)[1].startswith('zz_') and p.endswith('.pac'))
    new_body = bytearray(body)
    new_rows = list(rows)
    added = made = missing = 0
    for copy in models:
        folder, name = copy.rsplit('/', 1)
        original = f'{folder}/cd_{name[3:]}'
        key = game_files._hash_little(original.encode(), SEED)
        record = by_key.get(key)
        copy_key = game_files._hash_little(copy.encode(), SEED)
        if copy_key in by_key:
            continue
        if record is None or original.encode() not in record:
            # The game has no row for many pieces, and the dye shop still offers them, with
            # three parts, while on a copy no colour shows. A row of our own lets it show,
            # after the game's pattern (fam_dyes.py, tested with Female Armor Module).
            import fam_dyes
            found = fam_dyes.part_rows([original], property_files, known, by_key).get(original)
            if not found:
                missing += 1    # nothing on it takes a colour
                continue
            _, new = fam_dyes.record(copy, found, len(new_rows))
            NAMES[copy_key] = name[:-4].encode()   # run as a script, fam_dyes fills its own copy of this module's names
            new_rows.append((copy_key, len(new_body)))
            new_body += new
            made += 1
            continue
        clone = bytearray(record.replace(original.encode(), copy.encode()))
        # The model's name (in the header) is the copy's file name (zz_..., the same length).
        original_name = NAMES.get(key, b'').decode('latin-1')
        if original_name and original_name.lower() != ('cd_' + name[3:-4]).lower():
            raise SystemExit(f'a dye record names another model: {original_name} for {original}')
        NAMES[copy_key] = name[:-4].encode()
        struct.pack_into('<II', clone, 0, copy_key, len(new_rows))
        # The names in a record are the meshes in the model, which the copies
        # keep (CD_...): renamed, the first mesh had no dye, and a piece with one
        # mesh (most gloves and boots) could not be dyed at all.
        new_rows.append((copy_key, len(new_body)))
        new_body += clone
        added += 1

    if len(new_rows) > 0xFFFF:
        raise SystemExit(f'{len(new_rows)} entries, more than the header can count')
    new_header = header_bytes(new_rows, len(new_body))
    target = os.path.join(out, *BASE.split('/'))
    os.makedirs(os.path.dirname(target), exist_ok=True)
    open(target + '.staticinfoheader', 'wb').write(new_header)
    open(target + '.staticinfobody', 'wb').write(new_body)
    print(f'{len(models)} reshaped models: {added} dye entries added, {made} made, {missing} without dye slots')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    build(sys.argv[1], sys.argv[2])
