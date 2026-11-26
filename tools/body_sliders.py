"""Body Shape sliders made from the game's own body types (face_sliders.py writes them into faceshape_data.inc).

The game's nude body shapes (.pabc) differ from the plain body (phm_00_nude_00_0001 / phw_00_nude_00_0001)
by each bone's place, turn and own size: heavy (10_0001), thin (20_0001) and muscular (01_0001). A slider
takes one of them on some regions of the skeleton, at a strength; a region's weight below 1 fades it into
the parts around it, so a slider has no hard edge. Per bone the change is
  pos    added to the bone's local position (its parent's frame), metres
  scale  the log of the factor on the bone's own size, along its axes
  turn   a rotation vector (axis x angle, radians) in the bone's own frame, column form
at the slider's +100 or -100 end; the plugin takes the share of the slider's value.

How the game builds bones from a loaded shape (in game 2026-11-02: research "bodyrule" and the first
two builds of these sliders): a bone is its matrix rows times its parent's whole matrix, so a size
written to a bone reaches its children along the parent's axes, places included; the turn is read from
the rows (not the rotation at +0x4C). The sliders were tuned on each bone's own size and turn, the
children's places unscaled (session scratchpad, bodyview.py); the plugin makes up for the parents
(parents()).

An end: [(body type, {region: weight}, strength)], ('-', k) for the + end reversed at k of its strength;
('size', {region: weight}, log factor) adds a plain size after the body types (list it last);
(No neck length: animations set the neck's joints every frame, so a moved head, a moved neck base and a
longer neck bone all failed in play, even read from the file, 2026-11-02/03.)
{'women': end, 'men': end} where they differ (a gender left out has nothing).
"""
import os
import re
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import game_files  # noqa: E402
import pab  # noqa: E402

SKELETONS = {'men': 'character/model/1_pc/1_phm/phm_01.pab', 'women': 'character/model/1_pc/2_phw/phw_01.pab'}
SHAPES = {'men': 'character/binary/skeletonvariation/1_pc/1_phm/nude/', 'women': 'character/binary/skeletonvariation/1_pc/2_phw/nude/'}
PLAIN = {'men': 'phm_00_nude_00_0001', 'women': 'phw_00_nude_00_0001'}
TYPES = {
    'women': {'heavy': 'phw_00_nude_10_0001', 'thin': 'phw_00_nude_20_0001', 'muscle': 'phw_00_nude_01_0001'},
    'men': {'heavy': 'phm_00_nude_10_0001', 'thin': 'phm_00_nude_20_0001', 'muscle': 'phm_00_nude_01_0001'},
}

REGIONS = {
    'neck': r'^Bip01 (Neck_Sub|Neck_Twist|[LR] Neck Back)$',
    'shoulder_caps': r'^Bip01 [LR] (Clavicle|ClavicleTwist|ClavicleTwist_Dummy|Clavicle_Front|Clavicle_Sub)$',
    'clavicle_up': r'^Bip01 [LR] Clavicle_Up$',
    'back': r'^Bip01 [LR] (Clavicle_Back|Clavicle_Back2|ClavicleTwist_Back)$',
    'bust': r'^Bip01 [LR] (Chest|Chest_sub)$',
    'bust_front': r'^Bip01 [LR] Chest_sub$',
    'bust_sides': r'^Bip01 [LR] Chest Side$',
    'upper_chest': r'^Bip01 ([LR] Chest_Muscle|Spine2_Sub|[LR] Clavicle_Body|[LR] Clavicle_Body sub)$',
    'belly': r'^Bip01 (Spine_Front|Spine1_Front)$',
    'waist': r'^Bip01 (Spine_Sub|Spine1_Sub|Spine_Side.*|Spine1_Side.*)$',
    'hips': r'^Bip01 (Pelvis_Sub|[LR] Pelvis_Sub|Pelvis_Cloak_Sub)$',
    'glutes': r'^Bip01 [LR] Hip$',
    'upper_arm': r'^Bip01 [LR] (UpperArm|UpArmTwist.*|UpperBMuscle.*|UpperFMuscle.*)$',
    'elbow': r'^Bip01 [LR] (Elbow|Elbow_Dummy|Elbow In.*|Elbow_In.*)$',
    'biceps': r'^Bip01 [LR] UpperFMuscle.*$',
    'triceps': r'^Bip01 [LR] UpperBMuscle.*$',
    'forearm': r'^Bip01 [LR] (Forearm|Forearm_sub|ForearmTwist_Side|ForeTwist.*)$',
    'wrist': r'^Bip01 [LR] HandTwist$',
    'hand': r'^Bip01 [LR] (Hand|Finger.*)$',
    'thigh': r'^Bip01 [LR] (Thigh|ThighTwist|Thigh_Front.*|Thigh_Side.*|Thigh_In.*)$',
    'knee': r'^Bip01 [LR] (Knee|Knee_Dummy|Knee_back.*|Knee_Sub.*)$',
    'quads': r'^Bip01 [LR] Thigh_Front.*$',
    'outer_thigh': r'^Bip01 [LR] Thigh_Side.*$',
    'inner_thigh': r'^Bip01 [LR] Thigh_In.*$',
    'calf': r'^Bip01 [LR] (Calf|Calf_Sub|Calf_Back.*|Ankle|Ankle_Dummy)$',
    'foot': r'^Bip01 [LR] (Foot|Toe_Sub|Ankle_Front)$',
    'weapons': r'^Bip_Weapon',
}
REGIONS['shoulders'] = r'^Bip01 [LR] (Clavicle|ClavicleTwist|ClavicleTwist_Dummy|Clavicle_Up|Clavicle_Front|Clavicle_Sub)$'
# The limbs' and spine's own joints: a slider of one part only resizes them, so the pose stays.
MAIN = r'^Bip01( [LR] (Clavicle|UpperArm|Forearm|Hand|Thigh|Calf|Foot|Toe0)| Spine[0-9]?| Pelvis| Neck| Head)$'
# CC finds a character's body copy by this bone's position (private_shapes.BODY_TAG_BONE): never moved.
MARK_BONE = 'Bip_Weapon_Attach_In_Pelvis'
# The whole body, as the game's body types change it (weapon places too, so they stay off the body).
WHOLE = {r: 1.0 for r in ['neck', 'shoulders', 'back', 'bust', 'bust_sides', 'upper_chest', 'belly', 'waist', 'hips', 'glutes', 'upper_arm',
                           'elbow', 'forearm', 'wrist', 'hand', 'thigh', 'knee', 'calf', 'foot', 'weapons']}


def r(**w):
    return w


# (name, page, + end, - end). New sliders go at the end: profiles and saves keep sliders by number.
SLIDERS = [
    ('Chest / bust size', 'Chest',
     {'women': [('heavy', r(bust=1, bust_sides=0.5, upper_chest=0.4), 0.6), ('size', r(bust=1, bust_sides=0.5), 0.35)],
      'men': [('muscle', r(upper_chest=1, bust=0.45, bust_sides=0.35), 1.1)]},
     {'women': [('thin', r(bust=1, bust_sides=0.5, upper_chest=0.3), 1.0)], 'men': [('thin', r(bust=1, upper_chest=0.5), 1.0)]}),
    ('Bust shape (women)', 'Chest', {'women': [('heavy', r(bust_front=1, bust=0.3), 1.0)]}, ('-', 0.7)),
    ('Bust sides (women)', 'Chest', {'women': [('heavy', r(bust_sides=1, bust=0.2), 1.4)]}, {'women': [('thin', r(bust_sides=1, bust=0.2), 1.4)]}),
    ('Upper chest', 'Chest', [('muscle', r(upper_chest=1, bust=0.3, shoulder_caps=0.15), 1.6)], ('-', 0.7)),
    ('Shoulders', 'Arms', [('muscle', r(shoulder_caps=1, clavicle_up=0.35, back=0.3, upper_arm=0.25, upper_chest=0.15), 1.8)], ('-', 0.7)),
    ('Upper arms', 'Arms', [('heavy', r(upper_arm=1, elbow=0.4, shoulder_caps=0.15), 0.8)], [('thin', r(upper_arm=1, elbow=0.4), 1.1)]),
    ('Neck', 'Arms', {'women': [('heavy', r(neck=1, clavicle_up=0.2), 0.8)], 'men': [('muscle', r(neck=1, clavicle_up=0.3), 1.2)]}, ('-', 0.8)),
    ('Waist', 'Torso', {'women': [('heavy', r(waist=1, belly=0.35, hips=0.2), 0.8)], 'men': [('heavy', r(waist=1, belly=0.35, hips=0.2), 0.5)]},
     [('thin', r(waist=1, belly=0.3), 1.1)]),
    ('Belly', 'Torso', [('heavy', r(belly=1, waist=0.35), 0.7)], [('muscle', r(belly=1, waist=0.2), 1.3)]),
    ('Hips', 'Torso', [('heavy', r(hips=1, glutes=0.5, waist=0.35, thigh=0.35), 0.45)], [('thin', r(hips=1, glutes=0.4, thigh=0.2), 1.0)]),
    ('Glutes', 'Torso', [('heavy', r(glutes=1, hips=0.25, thigh=0.15), 0.7)], [('thin', r(glutes=1, hips=0.2), 1.1)]),
    ('Thighs', 'Legs', [('heavy', r(thigh=1, knee=0.2, hips=0.2, glutes=0.15), 0.8)], [('thin', r(thigh=1, knee=0.2), 1.1)]),
    ('Calves', 'Legs', [('heavy', r(calf=1, knee=0.35, foot=0.15), 0.8)], [('thin', r(calf=1, knee=0.35), 1.1)]),
    ('Biceps', 'Arms', [('muscle', r(biceps=1, upper_arm=0.25), 2.4)], ('-', 0.5)),
    ('Triceps', 'Arms', [('muscle', r(triceps=1, upper_arm=0.25), 2.4)], ('-', 0.5)),
    ('Forearms', 'Arms', [('heavy', r(forearm=1, elbow=0.4, wrist=0.3), 0.8)], [('thin', r(forearm=1, elbow=0.4, wrist=0.2), 1.1)]),
    ('Quads', 'Legs', [('muscle', r(quads=1, thigh=0.2, knee=0.15), 1.7)], ('-', 0.5)),
    ('Outer thighs', 'Legs', [('heavy', r(outer_thigh=1, hips=0.25, glutes=0.15), 1.4)], [('thin', r(outer_thigh=1, hips=0.15), 1.4)]),
    ('Inner thighs', 'Legs', [('heavy', r(inner_thigh=1, thigh=0.15), 1.4)], [('thin', r(inner_thigh=1), 1.4)]),
    ('Weight', 'Body', [('heavy', WHOLE, 1.0)], [('thin', WHOLE, 1.0)]),
    ('Muscle', 'Body', {'women': [('muscle', WHOLE, 1.5)], 'men': [('muscle', WHOLE, 1.0)]}, ('-', 0.8)),
    ('Back', 'Torso', [('muscle', r(back=1, shoulder_caps=0.3, upper_chest=0.15), 1.8)], ('-', 0.7)),
]


def read_one(path):
    return game_files.read(next(game_files.entries('(?i)^' + re.escape(path) + '$')))


def skeleton(gender):
    return pab.read_pab(read_one(SKELETONS[gender]))[1]


def shape_worlds(bones, name):
    """Each bone's rigid world (row vectors) and own size, from a shape's stored worlds (the skeleton's
    rest for bones the shape leaves out)."""
    data = read_one(name)
    records = {}
    for i in range(struct.unpack_from('<I', data, 16)[0]):
        at = 20 + 196 * i
        records[struct.unpack_from('<I', data, at)[0]] = np.array(struct.unpack_from('<16f', data, at + 4)).reshape(4, 4)
    rigid = np.zeros((len(bones), 4, 4))
    size = np.ones((len(bones), 3))
    for i, b in enumerate(bones):
        w = records.get(b['hash'])
        if w is None:
            w = np.array(b['mats'][:16]).reshape(4, 4)
        n = np.linalg.norm(w[:3, :3], axis=1)
        rigid[i] = w
        rigid[i][:3, :3] = w[:3, :3] / n[:, None]
        size[i] = n
    return rigid, size


def shape_locals(bones, name):
    """Each bone's local rigid transform (its parent's rigid frame, row vectors) and own size."""
    rigid, size = shape_worlds(bones, name)
    out = {}
    for i, b in enumerate(bones):
        p = b['parent']
        out[b['name']] = (rigid[i] @ (np.linalg.inv(rigid[p]) if p >= 0 else np.eye(4)), size[i])
    return out


_deltas = {}


def delta(gender, kind):
    """{bone: (position change, size ratio, turn as a row-form matrix)} of a body type against the plain body."""
    key = (gender, kind)
    if key not in _deltas:
        bones = skeleton(gender)
        a = shape_locals(bones, SHAPES[gender] + PLAIN[gender] + '.pabc')
        b = shape_locals(bones, SHAPES[gender] + TYPES[gender][kind] + '.pabc')
        out = {}
        for name, (la, sa) in a.items():
            lb, sb = b[name]
            dp = lb[3, :3] - la[3, :3]
            ratio = sb / np.maximum(sa, 1e-6)
            turn = lb[:3, :3] @ np.linalg.inv(la[:3, :3])
            if np.linalg.norm(dp) > 1e-4 or np.abs(ratio - 1).max() > 1e-3 or np.abs(turn - np.eye(3)).max() > 1e-3:
                out[name] = (dp, ratio, turn)
        _deltas[key] = out
    return _deltas[key]


def rotation_vector(turn):
    """A row-form turn as the rotation vector of its column form (the transpose)."""
    angle = np.arccos(np.clip((np.trace(turn) - 1) / 2, -1, 1))
    if angle < 1e-6:
        return np.zeros(3)
    axis = np.array([turn[1, 2] - turn[2, 1], turn[2, 0] - turn[0, 2], turn[0, 1] - turn[1, 0]]) / (2 * np.sin(angle))
    return axis * angle


def region_weights(names, regions):
    """Bone -> weight: the highest of the regions it is in."""
    out = {}
    for region, w in regions.items():
        for n in names:
            if re.match(REGIONS[region], n):
                out[n] = max(out.get(n, 0), w)
    return out


def end_moves(gender, names, plus, minus, sign):
    """{bone: (pos, log scale, turn vector)} of a slider's end (+1 or -1) at full strength."""
    end = plus if sign > 0 else minus
    reverse = 0
    if isinstance(end, tuple) and end[0] == '-':
        reverse, end = end[1], plus
    if isinstance(end, dict):
        end = end.get(gender, [])
    out = {}
    for kind, regions, k in end:
        k = -k * reverse if reverse else k
        whole = regions is WHOLE
        for name, w in region_weights(names, regions).items():
            if kind == 'size':
                # a plain size (log of the factor, every axis) on top of a body type's change
                pos, ls, rv = out.get(name, (np.zeros(3), np.zeros(3), np.zeros(3)))
                if name != MARK_BONE and w:
                    out[name] = (pos, ls + k * w, rv)
                continue
            d = delta(gender, kind).get(name)
            if d is None or name == MARK_BONE or not w:
                continue
            dp, ratio, turn = d
            t = k * w
            pos, rv = dp * t, rotation_vector(turn) * t
            if not whole and re.match(MAIN, name):
                pos, rv = np.zeros(3), np.zeros(3)
            out[name] = (pos, np.log(np.maximum(ratio, 1e-6)) * t, rv)
    return out


def moves(gender):
    """[(slider, end 0 + / 1 -, bone hash, pos, log size, turn)] for the plugin: each bone's own
    wanted change. The plugin makes up for the parents' sizes (see parents())."""
    bones = skeleton(gender)
    names = [b['name'] for b in bones]
    hashes = {b['name']: b['hash'] for b in bones}
    rows = []
    for slider, (_, _, plus, minus) in enumerate(SLIDERS):
        for end, sign in ((0, 1), (1, -1)):
            for name, (pos, ls, rv) in sorted(end_moves(gender, names, plus, minus, sign).items()):
                if np.abs(pos).max() < 1e-5 and np.abs(ls).max() < 1e-4 and np.abs(rv).max() < 1e-4:
                    continue
                rows.append((slider, end, hashes[name], pos, ls, rv))
    return rows


def parents(gender):
    """[(bone hash, parent hash)] of the skeleton. The game builds a bone as its matrix rows times its
    parent's whole matrix, sizes included (Muscle at +100 made women's arms long in game, 2026-11-02:
    the collarbone's size went along the upper arm). So the plugin writes a bone's rows as
    size x turn x rest rows x 1 / parent's size (on the parent's axes, the columns), and its place
    over the parent's size, for every bone whose parent is sized."""
    bones = skeleton(gender)
    return [(b['hash'], bones[b['parent']]['hash'] if b['parent'] >= 0 else 0) for b in bones]
