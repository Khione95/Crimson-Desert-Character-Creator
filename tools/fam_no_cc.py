"""Female Armor Module's optional download for players without Character Creator: what
hides the built-in cloaks, which Character Creator otherwise ships (build_data.py
hidden_cloak_part): the game's player descriptions and part definition with Cvoak.
Separate, not a mod in the main zip: on top of Character Creator these would replace
its own descriptions.

Usage: python fam_no_cc.py <version>   writes dist/Female Armor Module - Hide Cloaks Without CC <version>.zip
"""
import json
import os
import re
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import game_files as G

ROOT = os.path.join(HERE, '..')
NAME = 'Female Armor Module - Hide Cloaks Without CC'
LINE = '<PartInOutSocket PartName="Cvoak" Visible="Out"/>'
FOLDER = 'character/descriptors/characterdescription/'
DESCRIPTIONS = ('phm_description_player_001.xml', 'phm_description_player_kliff.xml', 'phw_description_player_001.xml')
DEFINITION = 'character/descriptors/characterpartdefinition.xml'


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    version = sys.argv[1]
    out = os.path.join(ROOT, 'dist', f'{NAME} {version}.zip')
    info = {'modinfo': {'title': NAME, 'version': version, 'author': 'Khione95',
                        'description': 'Hides the built-in cloaks of Female Armor Module for players without Character Creator.',
                        'note': 'Only without Character Creator: with it, this would replace its files.'}}
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr(f'{NAME}/mod.json', json.dumps(info, indent=2))
        for name in DESCRIPTIONS:
            text = G.read(next(G.entries('^' + FOLDER + re.escape(name) + '$'))).decode('utf-8-sig')
            new, done = re.subn(r'(<PartInOutSocketInfo>\r?\n)', lambda m: m.group(1) + '\t' + LINE + m.group(1)[len('<PartInOutSocketInfo>'):], text, count=1)
            if not done:
                raise SystemExit(f'{name}: no socket list')
            z.writestr(f'{NAME}/0009/{FOLDER}{name}', ('﻿' + new).encode('utf-8'))
        text = G.read(next(G.entries('^' + DEFINITION + '$'))).decode('utf-8-sig')
        end = '\r\n' if '\r' in text else '\n'
        z.writestr(f'{NAME}/0009/{DEFINITION}', ('﻿' + text.rstrip() + end + end + '<PartName>Cvoak</PartName>' + end).encode('utf-8'))
    z = zipfile.ZipFile(out)
    print(out, os.path.getsize(out), z.namelist())
    for n in z.namelist():
        if n.endswith('.xml'):
            t = z.read(n).decode('utf-8-sig')
            print(' ', n.rsplit('/', 1)[1], 'Cvoak', t.count('Cvoak'), 'lines', len(t.splitlines()))


if __name__ == '__main__':
    main()
