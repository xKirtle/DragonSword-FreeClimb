"""Shared by the Blender scripts: rebuild a game skeleton (from its json) as a Blender armature.

Unreal is left-handed (X forward, Y right, Z up), Blender right-handed: positions mirror Y, quaternions (x,y,z,w)
become (-x, y, -z, w). Bone matrices are set directly, so each bone's local frame is the game's.
Units: centimetres (scene unit scale 0.01)."""
import bpy, json
from mathutils import Matrix, Quaternion, Vector

def local(b):
    x, y, z, w = b['rot']
    q = Quaternion((w, -x, y, -z))
    px, py, pz = b['pos']
    sx, sy, sz = b['scale']
    return Matrix.Translation(Vector((px, -py, pz))) @ q.to_matrix().to_4x4() @ Matrix.Diagonal((sx, sy, sz, 1))

def build(json_path, scene):
    """Returns (armature object, kept bone dicts, world rest matrices)."""
    data = json.load(open(json_path))
    bones = data['bones']
    name = data['skeleton'].split('.')[-1]
    mesh_name = name[:-len('_Skeleton')] if name.endswith('_Skeleton') else name
    scene.unit_settings.system = 'METRIC'
    scene.unit_settings.scale_length = 0.01
    # Unreal numbers a skeleton's bones in hierarchy order (each bone's subtree right after it), and the game's cooked
    # animations address bones by that number. Skeletons whose extra bones (hair, accessories) were appended later
    # break that order part way; keep only the leading part that follows it, which holds all the body bones.
    def hierarchy_prefix(bones):
        idx = {b['name']: i for i, b in enumerate(bones)}
        par = [idx.get(b['parent'], -1) for b in bones]
        best = 1
        for k in range(1, len(bones) + 1):
            kids = {i: [] for i in range(k)}
            for i in range(1, k): kids[par[i]].append(i)
            order, stack = [], [0]
            while stack:
                n = stack.pop(); order.append(n); stack.extend(reversed(kids[n]))
            if order == list(range(k)): best = k
        return best
    keep = hierarchy_prefix(bones)
    if keep < len(bones): print('KEEPING', keep, 'of', len(bones), 'bones (the rest break hierarchy order)')
    bones = bones[:keep]

    index = {b['name']: i for i, b in enumerate(bones)}
    world = []
    for b in bones:
        m = local(b)
        p = b['parent']
        world.append(world[index[p]] @ m if p in index else m)

    arm_data = bpy.data.armatures.new(mesh_name)
    arm = bpy.data.objects.new('Armature', arm_data)
    scene.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode='EDIT')
    for b, m in zip(bones, world):
        eb = arm_data.edit_bones.new(b['name'])
        eb.head = (0, 0, 0)
        eb.tail = (0, 2, 0)
        eb.matrix = m.normalized()
        if b['parent'] in index:
            eb.parent = arm_data.edit_bones[b['parent']]
    bpy.ops.object.mode_set(mode='OBJECT')
    return arm, bones, world, mesh_name

def export_fbx(path, bake_anim=False):
    bpy.ops.export_scene.fbx(filepath=path, use_selection=False, object_types={'ARMATURE', 'MESH'},
                             apply_unit_scale=True, global_scale=1.0, apply_scale_options='FBX_SCALE_UNITS',
                             axis_forward='-Y', axis_up='Z', primary_bone_axis='Y', secondary_bone_axis='X',
                             add_leaf_bones=False, use_armature_deform_only=False, mesh_smooth_type='FACE',
                             bake_anim=bake_anim, bake_anim_use_all_bones=True, bake_anim_use_nla_strips=False,
                             bake_anim_use_all_actions=False, bake_anim_force_startend_keying=True,
                             bake_anim_simplify_factor=0.0)
