"""Blender: retarget a Mixamo animation onto a game skeleton and export it as FBX for Unreal.
    blender -b --python retarget_blender.py -- <skeleton.json> <mixamo anim.fbx> <out.fbx> [<check.json>]

Each mapped bone follows its Mixamo counterpart's world rotation, measured from the source's rest pose:
    target(t) = source(t) * source_rest^-1 * target_rest_aligned
where target_rest_aligned is the game bone's rest rotation turned so it points where the Mixamo bone points in
its T-pose (the game skeletons rest in an A-pose). Unmapped bones (twists, hair, accessories) keep their rest
pose relative to their parent. The pelvis moves like the Mixamo hips, scaled by the hip height ratio.
check.json (optional) records a few bones' expected local transforms, in Unreal space, to verify the import."""
import bpy, json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fcskel
from mathutils import Matrix, Quaternion, Vector

args = sys.argv[sys.argv.index('--') + 1:]
skel_json, anim_fbx, out_fbx = args[:3]
check_json = args[3] if len(args) > 3 else None

# game bone -> Mixamo bone (without the 'mixamorig:' prefix)
MAP = {'pelvis': 'Hips', 'spine_01': 'Spine', 'spine_02': 'Spine1', 'spine_03': 'Spine2', 'neck_01': 'Neck', 'head': 'Head'}
for s, S in (('l', 'Left'), ('r', 'Right')):
    MAP.update({f'clavicle_{s}': f'{S}Shoulder', f'upperarm_{s}': f'{S}Arm', f'lowerarm_{s}': f'{S}ForeArm', f'hand_{s}': f'{S}Hand',
                f'thigh_{s}': f'{S}UpLeg', f'calf_{s}': f'{S}Leg', f'foot_{s}': f'{S}Foot', f'ball_{s}': f'{S}ToeBase'})
    for f, F in (('thumb', 'Thumb'), ('index', 'Index'), ('middle', 'Middle'), ('ring', 'Ring'), ('pinky', 'Pinky')):
        for i in (1, 2, 3):
            MAP[f'{f}_0{i}_{s}'] = f'{S}Hand{F}{i}'
# which mapped child a bone's direction is measured to (for the A-pose to T-pose alignment)
AIM = {'pelvis': 'spine_01', 'spine_01': 'spine_02', 'spine_02': 'spine_03', 'spine_03': 'neck_01', 'neck_01': 'head'}
for s in 'lr':
    AIM.update({f'clavicle_{s}': f'upperarm_{s}', f'upperarm_{s}': f'lowerarm_{s}', f'lowerarm_{s}': f'hand_{s}',
                f'hand_{s}': f'middle_01_{s}', f'thigh_{s}': f'calf_{s}', f'calf_{s}': f'foot_{s}', f'foot_{s}': f'ball_{s}'})
    for f in ('thumb', 'index', 'middle', 'ring', 'pinky'):
        AIM[f'{f}_01_{s}'] = f'{f}_02_{s}'
        AIM[f'{f}_02_{s}'] = f'{f}_03_{s}'

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
arm, bones, world, mesh_name = fcskel.build(skel_json, scene)
names = [b['name'] for b in bones]
parent = {b['name']: b['parent'] for b in bones}
rest = dict(zip(names, world))                                        # game rest, world (= armature) space
# bone names are case-insensitive in Unreal (Othello has 'Pelvis'): use each skeleton's own spelling
real = {n.lower(): n for n in names}
MAP = {real[g.lower()]: m for g, m in MAP.items() if g.lower() in real}
AIM = {real[g.lower()]: real[c.lower()] for g, c in AIM.items() if g.lower() in real and c.lower() in real}
PELVIS = real['pelvis']

bpy.ops.import_scene.fbx(filepath=anim_fbx)
src = [o for o in bpy.context.selected_objects if o.type == 'ARMATURE'][0]
act = src.animation_data.action
f0, f1 = (int(round(x)) for x in act.frame_range)
prefix = src.data.bones[0].name.split(':')[0] + ':'
sb = lambda n: prefix + n

def src_rest(n): return src.matrix_world @ src.data.bones[sb(n)].matrix_local
def rot(m): return m.to_3x3().normalized().to_quaternion()

mapped = [g for g in names if g in MAP and sb(MAP[g]) in src.data.bones]
# alignment: turn each mapped game bone so it aims like its Mixamo bone; bones without an aim follow their parent's turn
align = {}
for g in names:
    if g in mapped and g in AIM and AIM[g] in rest and AIM[g] in MAP:
        dt = rest[AIM[g]].translation - rest[g].translation
        ds = src_rest(MAP[AIM[g]]).translation - src_rest(MAP[g]).translation
        align[g] = dt.rotation_difference(ds) if dt.length > 1e-4 and ds.length > 1e-4 else Quaternion()
    else:
        align[g] = align.get(parent[g], Quaternion())
offset = {g: rot(src_rest(MAP[g])).inverted() @ (align[g] @ rot(rest[g])) for g in mapped}
hip_ratio = rest[PELVIS].translation.z / max(src_rest('Hips').translation.z, 1e-3)
hips_rest = src_rest('Hips').translation.copy()
# Centre the body sideways: Mixamo's in-place loops keep the hips off to one side of the root (a climb by ~15 cm),
# which would put the body beside the capsule and make the left and right reaches uneven.
# FC_HIPS_TARGET="y,z" (game cm) also moves the hips so their average height and depth match another animation's
# (the shimmies hang from a ledge ~1.3 m up; they must sit where the climbing loop holds the body).
sums = Vector((0.0, 0.0, 0.0))
for fr in range(f0, f1 + 1):
    scene.frame_set(fr)
    sums += (src.matrix_world @ src.pose.bones[sb('Hips')].matrix).translation - hips_rest
mean = sums / (f1 - f0 + 1)
hips_rest.x += mean.x
target = os.environ.get('FC_HIPS_TARGET')
if target:
    ty, tz = (float(v) for v in target.split(','))
    hips_rest.y += mean.y - ty / hip_ratio
    hips_rest.z += mean.z - tz / hip_ratio
    print('RETARGET moved the hips to y %.1f z %.1f' % (ty, tz))
print('RETARGET centred the hips sideways by %.1f' % mean.x)
print('RETARGET hips mean %.2f,%.2f' % (mean.y * hip_ratio, mean.z * hip_ratio) if not target else 'RETARGET hips mean %s' % target)
print('RETARGET', os.path.basename(anim_fbx), 'frames', f0, f1, 'mapped', len(mapped), 'of', len(names), 'hip ratio %.3f' % hip_ratio)

# bake
for pb in arm.pose.bones: pb.rotation_mode = 'QUATERNION'
rest_local = {g: (rest[parent[g]].inverted() @ rest[g]) if parent[g] in rest else rest[g] for g in names}
action = bpy.data.actions.new(os.path.splitext(os.path.basename(out_fbx))[0])
arm.animation_data_create()
arm.animation_data.action = action
checks = []
sticks = []
# per frame, component-space (Unreal) positions of the limbs FreeClimb IKs: the mod reads these to know where each
# hand and foot sits at the current animation time
LIMBS = [real[n] for n in ('hand_l', 'hand_r', 'foot_l', 'foot_r', 'lowerarm_l', 'lowerarm_r', 'calf_l', 'calf_r',
                           'thigh_l', 'thigh_r')]
limb_rows = []
# Leg phase: the climbing loop's legs play half a loop later than its arms, so each hand reaches while the opposite
# leg pushes (Mixamo's reaches with the same-side leg). Leg rotations are taken relative to the hips of their own
# frame, then put on this frame's hips. FC_LEG_SHIFT (fraction of the loop) overrides.
LEG_BONES = {g for g in mapped if any(g.startswith(b) for b in ('thigh_', 'calf_', 'foot_', 'ball_'))}
leg_shift = float(os.environ.get('FC_LEG_SHIFT', '0'))   # experiment, off: 0.5 on 'Climbing Up Wall' pairs each hand with the opposite leg
loop_n = f1 - f0
print('RETARGET leg phase shift %.2f of the loop' % leg_shift)
def hips_q(): return rot(src.matrix_world @ src.pose.bones[sb('Hips')].matrix)
def pose_world(fr):
    scene.frame_set(fr)
    gw = {}
    for g in names:
        p = parent[g]
        pw = gw[p] if p in gw else Matrix.Identity(4)
        if g in mapped:
            q = rot(src.matrix_world @ src.pose.bones[sb(MAP[g])].matrix) @ offset[g]
            if g == PELVIS:
                hips = (src.matrix_world @ src.pose.bones[sb('Hips')].matrix).translation
                pos = rest[PELVIS].translation + (hips - hips_rest) * hip_ratio
            else:
                pos = (pw @ rest_local[g]).translation
            gw[g] = Matrix.Translation(pos) @ q.to_matrix().to_4x4()
        else:
            gw[g] = pw @ rest_local[g]
    return gw
HANDS = [real['hand_l'], real['hand_r'], real['lowerarm_l'], real['lowerarm_r']]
orig_hands = {}
if leg_shift and loop_n > 0:
    for fr in range(f0, f1 + 1):
        gw = pose_world(fr)
        orig_hands[fr] = [gw[n].translation.copy() for n in HANDS]
for fr in range(f0, f1 + 1):
    leg_q = {}
    if leg_shift and loop_n > 0:
        scene.frame_set(f0 + (fr - f0 + int(round(leg_shift * loop_n))) % loop_n)
        for g in LEG_BONES | {PELVIS}:
            leg_q[g] = rot(src.matrix_world @ src.pose.bones[sb(MAP[g])].matrix)
        hips_shift = (src.matrix_world @ src.pose.bones[sb('Hips')].matrix).translation.copy()
    scene.frame_set(fr)
    hq_now = hips_q()
    g_world = {}
    for g in names:
        p = parent[g]
        pw = g_world[p] if p in g_world else Matrix.Identity(4)
        if g in mapped:
            q = (leg_q[g] if g in leg_q else rot(src.matrix_world @ src.pose.bones[sb(MAP[g])].matrix)) @ offset[g]
            if g == PELVIS:
                hips = hips_shift if leg_q else (src.matrix_world @ src.pose.bones[sb('Hips')].matrix).translation
                pos = rest[PELVIS].translation + (hips - hips_rest) * hip_ratio
            else:
                pos = (pw @ rest_local[g]).translation
            g_world[g] = Matrix.Translation(pos) @ q.to_matrix().to_4x4()
        else:
            g_world[g] = pw @ rest_local[g]
    def limb_pos(n):
        if orig_hands and n in HANDS:
            return orig_hands[fr][HANDS.index(n)]
        return g_world[n].translation
    limb_rows.append(' '.join('%.2f %.2f %.2f' % (limb_pos(n).x, -limb_pos(n).y, limb_pos(n).z) for n in LIMBS))
    if check_json and (fr - f0) % 10 == 0:
        sticks.append({'frame': fr - f0,
                       'game': {g: list(g_world[g].translation) for g in mapped},
                       'src': {g: list((src.matrix_world @ src.pose.bones[sb(MAP[g])].matrix).translation) for g in mapped}})
    for g in names:
        p = parent[g]
        local = (g_world[p].inverted() @ g_world[g]) if p in g_world else g_world[g]
        basis = rest_local[g].inverted() @ local
        pb = arm.pose.bones[g]
        loc, q, _ = basis.decompose()
        pb.location, pb.rotation_quaternion = loc, q
        pb.keyframe_insert('location', frame=fr - f0)
        pb.keyframe_insert('rotation_quaternion', frame=fr - f0)
        if check_json and g in (PELVIS, 'upperarm_l', 'calf_r', 'hand_r'):
            lt, lq, _ = local.decompose()
            checks.append({'frame': fr - f0, 'bone': g, 'pos': [lt.x, -lt.y, lt.z], 'rot': [-lq.x, lq.y, -lq.z, lq.w]})

# drop the Mixamo rig, keep only the game armature
for o in list(scene.objects):
    if o != arm: bpy.data.objects.remove(o, do_unlink=True)
scene.frame_start, scene.frame_end = 0, f1 - f0
scene.render.fps = int(round(scene.render.fps)) or 30
fcskel.export_fbx(out_fbx, bake_anim=True)
with open(os.path.splitext(out_fbx)[0] + '.limbs.txt', 'w') as fh:
    fh.write('%d %d hand_l hand_r foot_l foot_r lowerarm_l lowerarm_r calf_l calf_r thigh_l thigh_r\n' % (scene.render.fps, len(limb_rows)))
    fh.write('\n'.join(limb_rows) + '\n')
if check_json: json.dump({'fps': scene.render.fps, 'checks': checks, 'sticks': sticks, 'parent': parent}, open(check_json, 'w'))
print('EXPORTED', out_fbx, f1 - f0 + 1, 'frames at', scene.render.fps, 'fps')
