"""Blender side of the armor pictures (fam_render.py writes what it reads): a part
alone on a transparent background, lit and framed as the game's item icons.

Usage: blender -b -P fam_render_blender.py -- <jobs.json>
jobs.json: {"meshes": dir, "threads": n, "samples": n, "size": n,
            "jobs": [{"out": png, "models": [names], "yaw": degrees, "pitch": degrees}]}
"""
import json
import math
import os
import sys

import bmesh
import bpy
import numpy as np
from mathutils import Vector


VIEWS = {
    '': {'yaw': 12, 'pitch': 4},
    'ub': {'yaw': 8, 'pitch': 3},
    'hel': {'yaw': 28, 'pitch': 5},
    'foot': {'yaw': 32, 'pitch': 12},
    'hand': {'yaw': 25, 'pitch': 6},
    'cloak': {'yaw': 10, 'pitch': 3},
}


def foot_gap(points):
    """How far each foot moves so that a small gap is left between them."""
    inner = min(points[points[:, 0] >= 0][:, 0].min(initial=0.2), (-points[points[:, 0] < 0][:, 0]).min(initial=0.2))
    return max(inner - 0.015, 0.0)


def material(sub, meshes, cache={}):
    key = sub['base'] + sub['normal'] + str(sub['metal']) + str(sub['rough'])
    if key in cache:
        return cache[key]
    m = bpy.data.materials.new(sub['name'] or 'part')
    m.use_nodes = True
    n = m.node_tree
    b = n.nodes['Principled BSDF']
    b.inputs['Metallic'].default_value = sub['metal']
    b.inputs['Roughness'].default_value = sub['rough']
    b.inputs['Specular IOR Level'].default_value = 0.5
    if sub['base']:
        tex = n.nodes.new('ShaderNodeTexImage')
        tex.image = bpy.data.images.load(os.path.join(meshes, sub['base']))
        tex.image.colorspace_settings.name = 'sRGB'
        n.links.new(tex.outputs['Color'], b.inputs['Base Color'])
        n.links.new(tex.outputs['Alpha'], b.inputs['Alpha'])
        m.surface_render_method = 'BLENDED'
    if sub['normal']:
        tex = n.nodes.new('ShaderNodeTexImage')
        tex.image = bpy.data.images.load(os.path.join(meshes, sub['normal']))
        tex.image.colorspace_settings.name = 'Non-Color'
        bump = n.nodes.new('ShaderNodeNormalMap')
        bump.uv_map = 'uv'
        bump.inputs['Strength'].default_value = 1.0
        n.links.new(tex.outputs['Color'], bump.inputs['Color'])
        n.links.new(bump.outputs['Normal'], b.inputs['Normal'])
    cache[key] = m
    return m


def add_model(name, meshes, made):
    subs = json.load(open(os.path.join(meshes, name + '.json')))
    data = np.load(os.path.join(meshes, name + '.npz'))
    for i, sub in enumerate(subs):
        tris = data[f'tris{i}']
        if not len(tris):
            continue
        pos = data[f'pos{i}']
        points = np.stack([pos[:, 0], pos[:, 2], pos[:, 1]], 1)
        normals = data[f'normal{i}']
        normals = np.stack([normals[:, 0], normals[:, 2], normals[:, 1]], 1)
        mesh = bpy.data.meshes.new(sub['name'] or 'part')
        # The swap of y and z mirrors the model: the triangles turn over with it.
        mesh.from_pydata(points.tolist(), [], tris[:, ::-1].tolist())
        uv = data[f'uv{i}']
        layer = mesh.uv_layers.new(name='uv')
        loops = np.zeros(len(mesh.loops), dtype=np.int32)
        mesh.loops.foreach_get('vertex_index', loops)
        layer.data.foreach_set('uv', np.stack([uv[loops, 0], 1 - uv[loops, 1]], 1).ravel())
        mesh.polygons.foreach_set('use_smooth', [True] * len(mesh.polygons))
        mesh.normals_split_custom_set_from_vertices(normals.tolist())
        mesh.update()
        mesh.materials.append(material(sub, meshes))
        obj = bpy.data.objects.new(sub['name'] or 'part', mesh)
        bpy.context.collection.objects.link(obj)
        made.append((obj, points))


def area(name, rig, offset, power, size):
    light = bpy.data.lights.new(name, 'AREA')
    light.size = size
    obj = bpy.data.objects.new(name, light)
    bpy.context.collection.objects.link(obj)
    obj['energy'] = power
    obj.parent = rig
    obj.location = offset
    obj.rotation_euler = (-Vector(offset)).to_track_quat('-Z', 'Y').to_euler()


def main():
    config = json.load(open(sys.argv[sys.argv.index('--') + 1]))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = config.get('samples', 32)
    scene.cycles.use_denoising = True
    scene.cycles.transparent_max_bounces = 16
    scene.cycles.max_bounces = 4
    scene.render.threads_mode = 'FIXED'
    scene.render.threads = config.get('threads', 6)
    scene.render.film_transparent = True
    scene.render.resolution_x = scene.render.resolution_y = config.get('size', 256)
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGBA'
    scene.view_settings.view_transform = 'Standard'
    scene.world = bpy.data.worlds.new('world')
    scene.world.use_nodes = True
    scene.world.node_tree.nodes['Background'].inputs['Color'].default_value = (1, 1, 1, 1)
    # Metal shows what is around it: a bright world, not seen (the film is transparent).
    scene.world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.55
    camera = bpy.data.objects.new('camera', bpy.data.cameras.new('camera'))
    camera.data.type = 'ORTHO'
    bpy.context.collection.objects.link(camera)
    scene.camera = camera
    rig = bpy.data.objects.new('lights', None)
    bpy.context.collection.objects.link(rig)
    area('key', rig, (0.8, -2.2, 1.6), 55, 1.6)
    area('fill', rig, (-1.8, -1.2, 0.3), 18, 2.2)
    area('rim', rig, (-0.6, 1.8, 1.2), 22, 1.4)
    for job in config['jobs']:
        made = []
        for name in job['models']:
            add_model(name, config['meshes'], made)
        if not made:
            continue
        slot = job.get('slot', '')
        view = VIEWS.get(slot, VIEWS[''])
        if slot == 'foot':
            # The bind pose holds the feet apart: side by side in the game's icons.
            together = foot_gap(np.vstack([q for _, q in made]))
            for obj, p in made:
                shift = np.where(p[:, 0] >= 0, -1.0, 1.0)
                pts = p.copy()
                pts[:, 0] += shift * together
                obj.data.vertices.foreach_set('co', pts.ravel())
                obj.data.update()
                p[:] = pts
        elif slot == 'hand':
            # One glove, as the game's icons show.
            for obj, p in made:
                b = bmesh.new()
                b.from_mesh(obj.data)
                bmesh.ops.delete(b, geom=[v for v in b.verts if v.co.x < 0], context='VERTS')
                b.to_mesh(obj.data)
                b.free()
                obj.data.update()
        points = np.vstack([np.array([v.co[:] for v in obj.data.vertices]) for obj, _ in made if len(obj.data.vertices)])
        lo, hi = points.min(0), points.max(0)
        center = Vector(((lo + hi) / 2).tolist())
        yaw, pitch = math.radians(view['yaw']), math.radians(view['pitch'])
        direction = Vector((math.sin(yaw) * math.cos(pitch), -math.cos(yaw) * math.cos(pitch), math.sin(pitch)))
        right = np.array([math.cos(yaw), math.sin(yaw), 0.0])
        up = np.cross(right, -np.array(direction))
        rel = points - np.array(center)
        extent = max(np.ptp(rel @ right), np.ptp(rel @ up)) * 1.06
        if slot == 'ub':
            # The game's chest icons: from the neck to the thighs, the arms cut off.
            extent = np.ptp(rel @ up) * 0.68
            center = center + Vector(up.tolist()) * ((rel @ up).max() - extent / 2 + 0.01)
        camera.location = center + direction * 5
        camera.rotation_euler = (center - camera.location).to_track_quat('-Z', 'Y').to_euler()
        camera.data.ortho_scale = extent
        rig.location = center
        for child in rig.children:
            child.data.energy = child['energy']
        scene.render.filepath = job['out']
        bpy.ops.render.render(write_still=True)
        for obj, _ in made:
            mesh = obj.data
            bpy.data.objects.remove(obj)
            bpy.data.meshes.remove(mesh)
        print('ICON', job['out'], flush=True)


main()
