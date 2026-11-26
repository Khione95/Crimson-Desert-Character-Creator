"""Female Armor Module's image: women's armor sets the mod uses, standing in a row,
under the title in the style of Character Creator's and Seasons of Pywel's.

Usage: python make_fam_banner.py [out.png]
"""
import json
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fam_render as R
import icon_meshes as M

ROOT = os.path.join(HERE, '..')
FONTS = r'C:\Windows\Fonts'
CACHE = os.path.join(ROOT, 'cache', 'fam_banner')
OUT = os.path.join(ROOT, 'release', 'images', 'female_armor_module.png')
WIDTH, HEIGHT = 1920, 1080
TITLE = 'Female Armor Module'
# Set name: its parts. The middle one first, then outwards.
SETS = {
    'azuretide': ['cd_phw_00_ub_00_0218', 'cd_phw_00_hand_00_0218', 'cd_phw_00_foot_00_0218', 'cd_phw_00_hel_00_0218_d'],
    'gown': ['cd_phw_00_ub_00_0020', 'cd_phw_00_hand_00_0020', 'cd_phw_00_foot_00_0020'],
    'dress': ['cd_phw_00_ub_00_0205_u'],
    'blades': ['cd_phw_00_ub_00_0166', 'cd_phw_00_hand_00_0166', 'cd_phw_00_foot_00_0166'],
    'bone': ['cd_phw_m0001_00_skullknight_ub_0003'],
    'coat': ['cd_phw_00_ub_00_0215'],
    'robe': ['cd_phw_01_ub_00_0376', 'cd_phw_01_hand_00_0376'],
}
PLACES = [  # set, centre x, height of the figure, how far it is from the viewer
    ('robe', 0.09, 0.58, 0.55), ('coat', 0.91, 0.58, 0.55),
    ('blades', 0.23, 0.66, 0.68), ('bone', 0.77, 0.66, 0.68),
    ('gown', 0.36, 0.74, 0.84), ('dress', 0.64, 0.74, 0.84),
    ('azuretide', 0.50, 0.84, 1.0),
]


def render():
    os.makedirs(R.MESHES, exist_ok=True)
    os.makedirs(CACHE, exist_ok=True)
    jobs = []
    for name, parts in SETS.items():
        out = os.path.join(CACHE, name + '.png')
        if os.path.exists(out):
            continue
        models = []
        for part in parts:
            try:
                models += [R.export(p, R.MESHES) for p in M.part_models(part)]
            except Exception as x:
                print('left out', part, repr(x)[:80])
        jobs.append({'out': os.path.abspath(out), 'models': [m for m in dict.fromkeys(models) if m], 'slot': ''})
    if jobs:
        config = os.path.join(CACHE, 'jobs.json')
        json.dump({'meshes': os.path.abspath(R.MESHES), 'threads': 14, 'samples': 96, 'size': 1400, 'jobs': jobs}, open(config, 'w'))
        subprocess.call([R.BLENDER, '-b', '-P', R.SCRIPT, '--', os.path.abspath(config)], creationflags=R.BELOW_NORMAL,
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def background():
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH].astype(np.float32)
    dx, dy = (x - WIDTH / 2) / WIDTH, (y - HEIGHT * 0.42) / HEIGHT
    glow = np.exp(-(dx * dx * 5 + dy * dy * 7))
    base = np.array((14, 11, 13), dtype=np.float32)
    warm = np.array((92, 58, 38), dtype=np.float32)
    im = base + warm[None, None] * glow[..., None]
    rng = np.random.default_rng(7)
    # Soft smoke and a little grain.
    smoke = Image.fromarray((rng.random((HEIGHT // 8, WIDTH // 8)) * 255).astype(np.uint8)).resize((WIDTH, HEIGHT), Image.BICUBIC).filter(ImageFilter.GaussianBlur(26))
    smoke = (np.asarray(smoke, dtype=np.float32) - 127) / 127
    im = im * (1 + smoke[..., None] * 0.55)
    im += rng.normal(0, 1.6, (HEIGHT, WIDTH, 1))
    return Image.fromarray(np.clip(im, 0, 255).astype(np.uint8), 'RGB')


def trimmed(path):
    im = Image.open(path).convert('RGBA')
    return im.crop(im.getchannel('A').getbbox())


def spaced_width(draw, text, font, spacing):
    return sum(draw.textlength(c, font=font) for c in text) + spacing * (len(text) - 1)


def spaced(draw, cx, y, text, font, spacing, fill):
    x = cx - spaced_width(draw, text, font, spacing) / 2
    for c in text:
        draw.text((x, y), c, font=font, fill=fill)
        x += draw.textlength(c, font=font) + spacing


def main():
    render()
    out = sys.argv[1] if len(sys.argv) > 1 else OUT
    canvas = background().convert('RGBA')
    floor = HEIGHT * 0.90
    for name, cx, height, near in PLACES:
        path = os.path.join(CACHE, name + '.png')
        if not os.path.exists(path):
            print('no picture', name)
            continue
        im = trimmed(path)
        h = round(HEIGHT * height)
        w = round(im.width * h / im.height)
        im = im.resize((w, h), Image.LANCZOS)
        # Further back: darker and warmer, into the smoke.
        rgb = ImageEnhance.Brightness(im.convert('RGB')).enhance(0.45 + 0.65 * near)
        rgb = ImageEnhance.Color(rgb).enhance(0.75 + 0.3 * near)
        im = Image.merge('RGBA', (*rgb.split(), im.getchannel('A')))
        x, y = round(WIDTH * cx - w / 2), round(floor - h - (1 - near) * HEIGHT * 0.05)
        shadow = Image.new('RGBA', canvas.size, (0, 0, 0, 0))
        shadow.paste((0, 0, 0, 170), (x, y), im.getchannel('A'))
        canvas = Image.alpha_composite(canvas, shadow.filter(ImageFilter.GaussianBlur(26)))
        canvas.alpha_composite(im, (x, y))

    # The feet fade into the dark, where the title stands.
    y = np.linspace(0, 1, HEIGHT, dtype=np.float32)
    fade = np.clip((y - 0.60) / 0.28, 0, 1) ** 1.4 * 245 + np.clip((0.12 - y) / 0.12, 0, 1) * 110
    x = np.linspace(-1, 1, WIDTH, dtype=np.float32)
    edges = np.clip((np.abs(x) - 0.62) / 0.38, 0, 1) ** 2 * 175
    shade = np.clip(fade[:, None] + edges[None, :], 0, 255).astype(np.uint8)
    canvas = Image.composite(Image.new('RGBA', canvas.size, (8, 6, 9, 255)), canvas, Image.fromarray(shade, 'L'))

    title_font = ImageFont.truetype(FONTS + r'\palab.ttf', 128)
    cx, ty = WIDTH / 2, HEIGHT * 0.80
    mask = Image.new('L', canvas.size, 0)
    spaced(ImageDraw.Draw(mask), cx, ty, TITLE, title_font, 3, 255)
    box = mask.getbbox()
    # Dark halo, soft glow, then gold going pale at the top.
    halo = Image.new('RGBA', canvas.size, (5, 3, 6, 0))
    halo.putalpha(ImageChops.multiply(mask.filter(ImageFilter.GaussianBlur(16)).point(lambda v: min(255, v * 3)), Image.new('L', canvas.size, 220)))
    canvas = Image.alpha_composite(canvas, halo)
    glow = Image.new('RGBA', canvas.size, (214, 150, 72, 0))
    glow.putalpha(mask.filter(ImageFilter.GaussianBlur(9)).point(lambda v: v // 3))
    canvas = Image.alpha_composite(canvas, glow)
    top, bottom = np.array((255, 238, 200), dtype=np.float32), np.array((206, 148, 72), dtype=np.float32)
    t = np.clip((np.arange(HEIGHT, dtype=np.float32) - box[1]) / max(box[3] - box[1], 1), 0, 1)[:, None, None]
    colour = (top * (1 - t) + bottom * t) * np.ones((HEIGHT, WIDTH, 3), dtype=np.float32)
    canvas = Image.composite(Image.fromarray(colour.astype(np.uint8), 'RGB').convert('RGBA'), canvas, mask)

    os.makedirs(os.path.dirname(out), exist_ok=True)
    canvas.convert('RGB').save(out, optimize=True)
    print(out, canvas.size, round(os.path.getsize(out) / 1e6, 1), 'MB')


if __name__ == '__main__':
    main()
