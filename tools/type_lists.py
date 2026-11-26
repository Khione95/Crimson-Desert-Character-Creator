"""Longer tattoo and makeup lists for the characters, in the game's
customizationtexturepalette.xml.

The barber's tattoo lists for the player are short: men's face tattoos 12
(list 50) and body tattoos 27 (54), women's 17 (100) and 12 (104), of the 36
and 66 in all the game's lists (its NPCs' lists 0 and 4 have most). Each player
list gets the rest after its own, so a save's choice keeps its number; men get
the freckles that way. The game also hides 44 of its makeup, tattoo and
freckle textures at the barber (ShowInGame="False"): they are shown.
"""
import re

FACE = r'(?i)(_head_tattoo_|_head_makeup_freckle_)\d+\.dds$'
BODY = r'(?i)_nude_tattoo_\d+\.dds$'
MORE = {50: FACE, 100: FACE, 54: BODY, 104: BODY}

PALETTE = re.compile(r'<TexturePalette\s+Index="(\d+)"[^>]*>(.*?)</TexturePalette>', re.S)
HIDDEN = re.compile(r'\s*ShowInGame\s*=\s*"False"', re.I)


def files(body):
    return [f for f in re.findall(r'<Texture\b[^>]*\bFile="([^"]*)"', body) if f]


def order(path):
    """The human tattoos by number, then the other races', then the freckles."""
    name = path.split('/')[-1].lower()
    return 'freckle' in name, not name.startswith('cd_phm'), name


def extend(text):
    """The palette file's text with the longer lists and nothing hidden; how
    many textures were added to each list, and how many were shown."""
    # Comments blanked to the same length: positions in it are the text's.
    masked = re.sub(r'<!--.*?-->', lambda m: ' ' * len(m.group(0)), text, flags=re.S)
    palettes = {int(m.group(1)): m for m in PALETTE.finditer(masked)}
    every = {}
    for m in palettes.values():
        for f in files(m.group(2)):
            every.setdefault(f.lower(), f)

    edits, added = [], {}
    for i, kind in MORE.items():
        m = palettes.get(i)
        if not m:
            continue
        have = {f.lower() for f in files(m.group(2))}
        new = sorted((f for f in every.values() if re.search(kind, f) and f.lower() not in have), key=order)
        if new:
            edits.append((m.end(2), m.end(2), ''.join(f'\t<Texture IsTiling="false" File="{f}" IconPath="{f}"/>\n' for f in new)))
            added[i] = len(new)
    for m in palettes.values():
        for t in re.finditer(r'<Texture\b[^>]*>', m.group(2)):
            if HIDDEN.search(t.group(0)):
                at = m.start(2) + t.start()
                edits.append((at, at + len(t.group(0)), HIDDEN.sub('', t.group(0))))
    for start, end, new in sorted(edits, reverse=True):
        text = text[:start] + new + text[end:]
    return text, added, sum(1 for e in edits if e[0] != e[1])
