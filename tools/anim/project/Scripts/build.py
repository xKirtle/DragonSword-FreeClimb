"""Run in UnrealEditor-Cmd (-run=pythonscript). Env FC_MANIFEST: json written by build.ps1:
  {"items": [{"json": skeleton.json, "fbx": skeleton.fbx, "anims": [{"fbx": ..., "name": "FC_ClimbUp", "check": ...}]}]}
For each game skeleton: import its rebuilt FBX at the game's path (so the skeleton asset has the game's path and
name), verify bone order and rest pose against the game's, then import each retargeted animation onto it under
/Game/Mods/FreeClimb/<skeleton name>/ and verify it against the values Blender baked."""
import json, os, unreal

lib = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
manifest = json.load(open(os.environ['FC_MANIFEST'], encoding='utf-8-sig'))
problems = []
# parents first
POSE_BONES = ['pelvis', 'spine_01', 'spine_02', 'spine_03', 'neck_01', 'head'] + [b + s for s in ('_l', '_r') for b in (
    'clavicle', 'upperarm', 'lowerarm', 'lowerarm_twist_01', 'hand', 'thigh', 'calf', 'foot')]

def import_task(fbx, dest, name, ui):
    t = unreal.AssetImportTask()
    t.filename, t.destination_path, t.destination_name = fbx, dest, name
    t.automated = t.replace_existing = t.save = True
    t.options = ui
    tools.import_asset_tasks([t])
    return unreal.load_asset(dest + '/' + name)

def quat_diff(q, g): return 1 - abs(q.x * g[0] + q.y * g[1] + q.z * g[2] + q.w * g[3])

for item in manifest['items']:
    info = json.load(open(item['json'], encoding='utf-8-sig'))
    sk_path = info['skeleton'].split('.')[0]
    folder, sk_name = sk_path.rsplit('/', 1)
    ui = unreal.FbxImportUI()
    ui.import_mesh, ui.import_as_skeletal, ui.import_animations = True, True, False
    ui.import_materials = ui.import_textures = ui.create_physics_asset = False
    ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_SKELETAL_MESH
    ui.skeletal_mesh_import_data.set_editor_property('import_morph_targets', False)
    mesh = import_task(item['fbx'], folder, sk_name[:-len('_Skeleton')], ui)
    skel = mesh.skeleton
    if skel.get_path_name().split('.')[0] != sk_path:
        lib.rename_asset(skel.get_path_name().split('.')[0], sk_path)
        skel = unreal.load_asset(sk_path)
    lib.save_directory('/Game/Art', only_if_is_dirty=True, recursive=True)
    pose = unreal.AnimPoseExtensions.get_reference_pose(skel)
    names = [str(n) for n in unreal.AnimPoseExtensions.get_bone_names(pose)]
    want = [b['name'] for b in info['bones']][:len(names)]
    worst = 0
    for b in info['bones'][:len(names)]:
        t = unreal.AnimPoseExtensions.get_bone_pose(pose, b['name'], unreal.AnimPoseSpaces.LOCAL)
        worst = max(worst, abs(t.translation.x - b['pos'][0]), abs(t.translation.y - b['pos'][1]), abs(t.translation.z - b['pos'][2]))
    # (a blueprint only refers to bones by name and order, so without animations the rest pose needn't match exactly)
    ok = names == want and (worst < 0.01 or not item['anims'])
    print('FC skeleton', sk_name, len(names), 'bones', 'OK' if ok else 'MISMATCH (order %s, worst %.4f)' % (names == want, worst))
    if not ok: problems.append(sk_name); continue

    for a in item['anims']:
        aui = unreal.FbxImportUI()
        aui.import_mesh, aui.import_animations, aui.import_as_skeletal = False, True, True
        aui.skeleton = skel
        aui.mesh_type_to_import = unreal.FBXImportType.FBXIT_ANIMATION
        aui.import_materials = aui.import_textures = False
        ad = aui.anim_sequence_import_data
        ad.set_editor_property('animation_length', unreal.FBXAnimationLengthImportType.FBXALIT_EXPORTED_TIME)
        ad.set_editor_property('remove_redundant_keys', False)
        dest = '/Game/Mods/FreeClimb/' + sk_name
        anim = import_task(a['fbx'], dest, a['name'], aui)
        if not anim:
            print('FC   FAILED', a['name']); problems.append(sk_name + '/' + a['name']); continue
        anim.set_editor_property('enable_root_motion', False)
        lib.save_asset(dest + '/' + a['name'])
        worst_p = worst_r = 0
        if a.get('check'):
            opts = unreal.AnimPoseEvaluationOptions()
            for c in json.load(open(a['check']))['checks']:
                p = unreal.AnimPoseExtensions.get_anim_pose_at_frame(anim, c['frame'], opts)
                tr = unreal.AnimPoseExtensions.get_bone_pose(p, c['bone'], unreal.AnimPoseSpaces.LOCAL)
                worst_p = max(worst_p, abs(tr.translation.x - c['pos'][0]), abs(tr.translation.y - c['pos'][1]), abs(tr.translation.z - c['pos'][2]))
                worst_r = max(worst_r, quat_diff(tr.rotation, c['rot']))
        good = worst_p < 0.05 and worst_r < 1e-5
        print('FC   anim', a['name'], '%.2f s' % anim.get_play_length(), 'OK' if good else 'MISMATCH (pos %.3f, rot %.2e)' % (worst_p, worst_r))
        if not good: problems.append(sk_name + '/' + a['name'])
    # Post-process blueprint, driven by FreeClimb at runtime: the body's bones for the hold-based climbing, and for the
    # characters with the retargeted animations also the older animation-led climbing (Two Bone IK, leg rig)
    dest = '/Game/Mods/FreeClimb/' + sk_name
    real = {n.lower(): n for n in names}
    pose_bones = [real[b] for b in POSE_BONES if b in real]
    missing = [b for b in POSE_BONES if b not in real]
    if missing: print('FC   no bones', missing)
    climb = shim_l = shim_r = leg_rig = None
    bones = []
    if item['anims']:
        bones = [real[b] for b in ('hand_l', 'hand_r', 'foot_l', 'foot_r') if b in real]
        climb = unreal.load_asset(dest + '/FC_ClimbUp')
        shim_l = unreal.load_asset(dest + '/FC_ShimmyL')
        shim_r = unreal.load_asset(dest + '/FC_ShimmyR')
        # Full-body IK for the legs: knees as one-way hinges (degrees of change allowed from the animated pose)
        rr = unreal.FCAnimToolsLibrary.build_leg_rig(mesh, dest, 'FC_LegRig', -40.0, 110.0)
        leg_rig, rerr = rr if isinstance(rr, tuple) else (rr, '')
        if leg_rig:
            lib.save_asset(dest + '/FC_LegRig')
            print('FC   leg rig FC_LegRig')
        else:
            print('FC   leg rig FAILED', rerr); problems.append(sk_name + '/FC_LegRig')
    res = unreal.FCAnimToolsLibrary.build_climb_ik(skel, dest, 'FC_IK', bones, climb, shim_l, shim_r, leg_rig, pose_bones)
    bp, err = res if isinstance(res, tuple) else (res, '')
    if bp and (len(bones) == 4 or not item['anims']):
        lib.save_asset(dest + '/FC_IK')
        print('FC   FC_IK:', len(pose_bones), 'posed bones', '+ climbing animation, limb IK' if climb else '', '+ leg rig' if leg_rig else '', '+ shimmies' if shim_l and shim_r else '')
    else:
        print('FC   FC_IK FAILED', err, bones); problems.append(sk_name + '/FC_IK')

print('FC done;', 'problems: ' + ', '.join(problems) if problems else 'all OK')
