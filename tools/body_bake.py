"""Body Shape slider values written into a body shape file (.pabc), the way the game's own body types are
written: each bone's stored world (its own size on its rows, placed by its parent's rigid world), its local
matrix, rotation, position, shape scale (the size) and inverse (one over the parent's). Animations follow a
shape the game reads from its file; sizes and places written into a loaded shape in memory they do not (in
game 2026-11-02: the head bobbed while walking after Neck length, the shoulders dropped after Shoulders, also
after a restart).

Usage: python body_bake.py <in.pabc> <out.pabc> <men|women> <slider>=<value> ...   (values -100..100)
"""
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import body_sliders  # noqa: E402

RECORD = 196


def rodrigues(w):
    angle = np.linalg.norm(w)
    if angle < 1e-12:
        return np.eye(3)
    k = w / angle
    K = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
    return np.eye(3) + np.sin(angle) * K + (1 - np.cos(angle)) * K @ K


def quaternion(rows):
    """x, y, z, w of a row-form rotation (the rows are the quaternion's matrix transposed)."""
    m = rows.T
    t = np.trace(m)
    if t > 0:
        s = np.sqrt(t + 1) * 2
        q = [(m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, s / 4]
    else:
        i = int(np.argmax(np.diag(m)))
        j, k = (i + 1) % 3, (i + 2) % 3
        s = np.sqrt(1 + m[i, i] - m[j, j] - m[k, k]) * 2
        q = [0, 0, 0, 0]
        q[i] = s / 4
        q[j] = (m[j, i] + m[i, j]) / s
        q[k] = (m[k, i] + m[i, k]) / s
        q[3] = (m[k, j] - m[j, k]) / s
    q = np.array(q)
    return q / np.linalg.norm(q)


def wanted(gender, names, values):
    """{bone: (pos, log size, turn vector)}: several sliders added up, as the plugin does."""
    out = {}
    for slider, v in values.items():
        if not v:
            continue
        _, _, plus, minus = body_sliders.SLIDERS[slider]
        k = abs(v) / 100
        for n, (p, ls, rv) in body_sliders.end_moves(gender, names, plus, minus, 1 if v > 0 else -1).items():
            a, b, c = out.get(n, (np.zeros(3), np.zeros(3), np.zeros(3)))
            out[n] = (a + p * k, b + ls * k, c + rv * k)
    return {n: (p, np.clip(ls, -1.2, 1.2), rv) for n, (p, ls, rv) in out.items()}


def bake(data, gender, values):
    """Version 4 has one table of records, version 5 a second one after it (u32, u32 count, records)."""
    count = struct.unpack_from('<I', data, 16)[0]
    out = bytearray(data)
    bake_table(data, out, 20, count, gender, values)
    if data[4] == 0x35:
        second = 20 + RECORD * count + 8
        bake_table(data, out, second, struct.unpack_from('<I', data, second - 4)[0], gender, values)
    elif data[4] != 0x34:
        raise SystemExit('a shape version CC does not know')
    return bytes(out)


def bake_table(data, out, first, count, gender, values):
    bones = body_sliders.skeleton(gender)
    names = [b['name'] for b in bones]
    at = {struct.unpack_from('<I', data, first + RECORD * i)[0]: first + RECORD * i for i in range(count)}
    moves = wanted(gender, names, values)
    dirty = {}
    rest = [np.array(b['mats'][:16]).reshape(4, 4) for b in bones]
    old_rigid, new_rigid, new_shape = {}, {}, {}

    def fields(i):
        a = at.get(bones[i]['hash'])
        return None if a is None else np.array(struct.unpack_from('<48f', data, a + 4))

    for i, b in enumerate(bones):
        r = fields(i)
        world = r[:16].reshape(4, 4) if r is not None else rest[i]
        size = np.linalg.norm(world[:3, :3], axis=1)
        rigid = world.copy()
        rigid[:3, :3] = world[:3, :3] / size[:, None]
        old_rigid[i] = rigid
        p = b['parent']
        local = rigid @ (np.linalg.inv(old_rigid[p]) if p >= 0 else np.eye(4))
        pos, ls, rv = moves.get(b['name'], (np.zeros(3), np.zeros(3), np.zeros(3)))
        local = local.copy()
        turn = rodrigues(rv).T
        local[:3, :3] = turn @ local[:3, :3]
        local[3, :3] += pos
        new_rigid[i] = local @ new_rigid[p] if p >= 0 else local
        new_shape[i] = size * np.exp(ls)
        dirty[i] = pos.any() or ls.any() or rv.any() or (p >= 0 and dirty.get(p, False))
        if r is None or not dirty[i] or b['name'] == body_sliders.MARK_BONE:
            continue
        r = r.copy()
        world = new_rigid[i].copy()
        world[:3, :3] = np.diag(new_shape[i]) @ world[:3, :3]
        r[:16] = world.ravel()
        file_local = r[16:32].reshape(4, 4).copy()
        if pos.any() or rv.any():
            file_local[:3, :3] = turn @ file_local[:3, :3]
            file_local[3, :3] += pos
            r[35:39] = quaternion(file_local[:3, :3] / np.linalg.norm(file_local[:3, :3], axis=1)[:, None])
        r[16:32] = file_local.ravel()
        r[39:42] = file_local[3, :3]
        r[42:45] = new_shape[i]
        if p >= 0 and np.allclose(r[45:48], 1 / np.maximum(np.linalg.norm(fields(p)[:16].reshape(4, 4)[:3, :3], axis=1), 1e-9)
                                  if fields(p) is not None else r[45:48], atol=1e-3):
            r[45:48] = 1 / new_shape[p]
        struct.pack_into('<48f', out, at[b['hash']] + 4, *r)


def main():
    src, dst, gender = sys.argv[1:4]
    values = {}
    for arg in sys.argv[4:]:
        name, v = arg.rsplit('=', 1)
        values[[s[0] for s in body_sliders.SLIDERS].index(name)] = int(v)
    open(dst, 'wb').write(bake(open(src, 'rb').read(), gender, values))
    print('baked', values, '->', dst)


if __name__ == '__main__':
    main()
