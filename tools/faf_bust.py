"""Female Armor Fit: a reshaped chest piece covers the female bust.

The released fitter moves each armor vertex by how the body changes near it and pushes
vertices out of the skin, but loose garments (robes, coats) have big triangles: their
vertices stay outside while the faces between them cut through the bust, and the piece
keeps a man's flat chest (116 of 180 chest pieces in 1.0.11, the Martial Monk's Cloth Robe
among them). This pass only moves armor outward where the female chest would show through:

  for each front chest point of the female body, a ray along the skin's normal: the armor
  surface must be at least GAP outside it. Where it is inside (or too close), the armor
  there needs to come out by that much.
  Every armor vertex moves out along the skin's normal by the largest of those needs near
  it, weighted by distance (a smooth bump, never more than the chest needs), on every LOD.
  Repeated a few times, as moving the surface changes what the rays meet.

Positions and normals only: bone weights stay (the parked bust rework's changed weights
made arms wobble), and nothing moves where the armor already covers the chest.
Usage: python faf_bust.py <in.pac> <out.pac>
       python faf_bust.py --package <package zip> <new zip> [version]
"""
import struct
import sys

import numpy as np

import armor_fit_released as A
import game_files
import pac

BODY = 'character/model/1_pc/2_phw/nude/phw_00_nude_00_0001.pac'
GAP = 0.005             # armor kept this far outside the skin (m)
SIGMA = 0.035           # how far a need spreads over the armor (m)
REACH = 0.05            # rays look this far behind the skin for the armor (a bust needs no more:
                        # further, a ray at the chest's side met the sleeve and pulled it off the shoulder)
ROUNDS = 12
CHEST = dict(y=(1.18, 1.48), x=0.19)
# Armor vertices move only over the chest: fully within |x| 0.15 and y 1.17-1.43, fading to
# nothing at |x| 0.21 and y 1.12 / 1.49 (the shoulders and sleeves stay where they are).
FADE_X = (0.15, 0.21)
FADE_Y = ((1.12, 1.17), (1.43, 1.49))


def _over_chest(v):
    fx = np.clip((FADE_X[1] - np.abs(v[:, 0])) / (FADE_X[1] - FADE_X[0]), 0, 1)
    (y0, y1), (y2, y3) = FADE_Y
    fy = np.clip((v[:, 1] - y0) / (y1 - y0), 0, 1) * np.clip((y3 - v[:, 1]) / (y3 - y2), 0, 1)
    front = (v[:, 2] < 0.04).astype(float)
    return fx * fy * front


def _mesh(model, lod=0):
    pts, tris, base = [], [], 0
    for s in model.geometry(lod):
        if not len(s['pos']):
            continue
        pts.append(s['pos'])
        tris.append(s['tris'] + base)
        base += len(s['pos'])
    return np.concatenate(pts), np.concatenate(tris)


def _normals(pts, tris):
    n = np.zeros_like(pts)
    a, b, c = pts[tris[:, 0]], pts[tris[:, 1]], pts[tris[:, 2]]
    f = np.cross(b - a, c - a)
    for k in range(3):
        np.add.at(n, tris[:, k], f)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)


def _first_hit(origins, dirs, tri, max_t):
    """Distance along each ray to the nearest triangle within (0, max_t), inf if none."""
    a, b, c = tri[:, 0], tri[:, 1], tri[:, 2]
    e1, e2 = b - a, c - a
    out = np.full(len(origins), np.inf)
    for i in range(0, len(origins), 192):
        o, d = origins[i:i + 192, None, :], dirs[i:i + 192, None, :]
        p = np.cross(d, e2[None])
        det = (e1[None] * p).sum(-1)
        ok = np.abs(det) > 1e-10
        inv = np.where(ok, 1.0 / np.where(ok, det, 1), 0)
        s = o - a[None]
        u = (s * p).sum(-1) * inv
        q = np.cross(s, e1[None])
        v = (d * q).sum(-1) * inv
        t = (e2[None] * q).sum(-1) * inv
        h = ok & (u >= 0) & (v >= 0) & (u + v <= 1) & (t > 0) & (t < max_t)
        out[i:i + 192] = np.where(h, t, np.inf).min(1)
    return out


class Bust:
    def __init__(self):
        body = pac.Model(game_files.read(next(game_files.entries('^' + BODY + '$'))))
        pts, tris = _mesh(body)
        nrm = _normals(pts, tris)
        sel = (pts[:, 1] > CHEST['y'][0]) & (pts[:, 1] < CHEST['y'][1]) & (np.abs(pts[:, 0]) < CHEST['x']) & (nrm[:, 2] < -0.2)
        self.points, self.normals = pts[sel], nrm[sel]

    def needs(self, pts, tris):
        """(where on the armor, how far out, which way) for every chest point the armor
        does not clear by GAP."""
        c = pts[tris].mean(1)
        near = (c[:, 1] > 1.05) & (c[:, 1] < 1.6) & (c[:, 2] < 0.15) & (np.abs(c[:, 0]) < 0.35)
        tri = pts[tris[near]]
        if not len(tri):
            return None
        front = _first_hit(self.points, self.normals, tri, 0.25)
        behind = _first_hit(self.points, -self.normals, tri, REACH)
        # Covered where something is in front; the armor's inner layers behind the skin
        # don't count then. Poking: nothing in front, armor just behind.
        need = np.where(np.isfinite(front), np.maximum(GAP - front, 0), np.where(np.isfinite(behind), behind + GAP, 0))
        m = need > 1e-4
        if not m.any():
            return None
        f, bh = np.nan_to_num(front, posinf=0.0), np.nan_to_num(behind, posinf=0.0)
        where = np.where(np.isfinite(front[:, None]), self.points + self.normals * f[:, None],
                         self.points - self.normals * bh[:, None])
        return where[m], need[m], self.normals[m]

    def moves(self, verts, need):
        """Each vertex's move: the largest nearby need, by distance, along its direction."""
        where, amount, dirs = need
        out = np.zeros_like(verts)
        for i in range(0, len(verts), 2048):
            v = verts[i:i + 2048]
            d2 = ((v[:, None, :] - where[None]) ** 2).sum(-1)
            w = amount[None] * np.exp(-d2 / (2 * SIGMA ** 2))
            k = w.argmax(1)
            out[i:i + 2048] = dirs[k] * (w[np.arange(len(v)), k] * _over_chest(v))[:, None]
        return out

    def cover(self, data):
        """The model with its chest covering the female bust; (data, largest move in m, rounds)."""
        model = pac.Model(bytearray(data))
        lods = len(model.descs[0]['vcounts'])
        largest, rounds = 0.0, 0
        for _ in range(ROUNDS):
            pts, tris = _mesh(model, 0)
            need = self.needs(pts, tris)
            if need is None:
                break
            rounds += 1
            by_offset = {}
            for lod in range(lods):
                for s in model.geometry(lod):
                    if not len(s['pos']):
                        continue
                    move = self.moves(s['pos'], need)
                    largest = max(largest, float(np.linalg.norm(move, axis=1).max()))
                    by_offset.setdefault(s['desc']['offset'], []).append((s, s['pos'] + move))
            for offset, parts in by_offset.items():
                allp = np.concatenate([p for _, p in parts])
                mn = allp.min(0)
                ext = np.maximum(allp.max(0) - mn, 1e-6)
                struct.pack_into('<3f', model.data, offset + 3 + 8, *mn)
                struct.pack_into('<3f', model.data, offset + 3 + 20, *ext)
                for s, p in parts:
                    s['desc']['bbox_min'], s['desc']['bbox_ext'] = tuple(mn), tuple(ext)
                    before = s['pos']
                    model.set_positions(s, p)
                    if len(s['tris']):
                        model.set_normals(s, A.turn(s['normal'], A.vertex_normals(before, s['tris']),
                                                    A.vertex_normals(p, s['tris'])))
            model = pac.Model(bytearray(model.data))
        return bytes(model.data), largest, rounds


def is_chest(path):
    name = path.rsplit('/', 1)[1]
    return name.startswith('zz_') and name.endswith('.pac') and ('/9_upperbody/' in path or '_ub_' in name)


def package(source_zip, out, version=None):
    """Every reshaped chest model of a Female Armor Fit package through the pass."""
    import json
    import zipfile
    bust = Bust()
    z = zipfile.ZipFile(source_zip)
    changed, moves = {}, []
    for name in z.namelist():
        if not is_chest(name):
            continue
        data = z.read(name)
        try:
            new, largest, rounds = bust.cover(data)
        except Exception as e:
            print('left as it is:', name.rsplit('/', 1)[1], '-', e)
            continue
        if new != data:
            changed[name] = new
            moves.append((largest, name.rsplit('/', 1)[1]))
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as new_zip:
        for item in z.infolist():
            data = changed.get(item.filename) or z.read(item.filename)
            if version and item.filename.endswith('mod.json'):
                info = json.loads(data.decode('utf-8'))
                info['modinfo']['version'] = version
                data = json.dumps(info, indent=2).encode('utf-8')
            new_zip.writestr(item, data)
    moves.sort(reverse=True)
    print(f'{len(changed)} chest models now cover the bust; largest moves: ' +
          ', '.join(f'{n} {m * 100:.1f} cm' for m, n in moves[:8]))
    return moves


def main():
    if len(sys.argv) >= 4 and sys.argv[1] == '--package':
        package(sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else None)
        return
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    out, largest, rounds = Bust().cover(open(sys.argv[1], 'rb').read())
    open(sys.argv[2], 'wb').write(out)
    print(f'written {sys.argv[2]}: largest move {largest * 100:.1f} cm in {rounds} rounds')


if __name__ == '__main__':
    main()
