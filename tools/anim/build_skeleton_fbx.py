"""Blender (run with -b --python ... -- <skeleton.json> <out.fbx>): build an armature matching a game skeleton
(bone order, hierarchy, reference pose) and export it as a skinned FBX that Unreal imports as that skeleton.
Each bone gets a tiny triangle skinned to it so Unreal keeps every bone."""
import bpy, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fcskel
from mathutils import Vector

src, out = sys.argv[sys.argv.index('--') + 1:][:2]
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
arm, bones, world, mesh_name = fcskel.build(src, scene)

# One small triangle per bone, at the bone's head, weighted fully to it.
verts, faces = [], []
for i, m in enumerate(world):
    h = m.translation
    verts += [h + Vector((0.5, 0, 0)), h + Vector((0, 0.5, 0)), h + Vector((0, 0, 0.5))]
    faces.append((3 * i, 3 * i + 1, 3 * i + 2))
me = bpy.data.meshes.new(mesh_name)
me.from_pydata(verts, [], faces)
obj = bpy.data.objects.new(mesh_name, me)
scene.collection.objects.link(obj)
obj.parent = arm
for i, b in enumerate(bones):
    vg = obj.vertex_groups.new(name=b['name'])
    vg.add([3 * i, 3 * i + 1, 3 * i + 2], 1.0, 'REPLACE')
mod = obj.modifiers.new('Armature', 'ARMATURE')
mod.object = arm

fcskel.export_fbx(out)
print('EXPORTED', out, len(bones), 'bones')
