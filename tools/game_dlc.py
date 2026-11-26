"""The DLC's own archives (dlc/dlc_01/<group>), which the tools' index leaves
out: its entries in game_files' form, so game_files.read reads them. DLC armor
is here: 0008 its tables, 0009 its part table, prefabs, models and materials,
0020 its English strings.
"""
import os
import re

import game_files
import game_index

FOLDER = os.path.join('dlc', 'dlc_01')


def entries(pattern, group='0009'):
    rx = re.compile(pattern, re.I)
    game = game_index.GAME
    game_index.GAME = os.path.join(game_files.GAME, FOLDER)
    try:
        for i, path, offset, stored, real, paz, flags in game_index.group_entries(group):
            if rx.search(path):
                yield {'archive': os.path.join(FOLDER, group), 'path': path, 'packed': stored, 'size': real,
                       'offset': offset, 'paz': paz, 'compression': game_index.COMPRESSION.get(flags & 0xF, '?'),
                       'encryption': game_index.ENCRYPTION.get(flags >> 4, '?')}
    finally:
        game_index.GAME = game


def part_table():
    return game_files.read(next(entries(r'partprefabtable_dlc_01\.pappt$')))
