"""Run in UnrealEditor-Cmd (-run=pythonscript). Env FC_MANIFEST: json written by build.ps1:
  {"items": [{"json": skeleton.json, "fbx": skeleton.fbx}]}
For each game skeleton: import its rebuilt FBX at the game's path (so the skeleton asset has the game's path and
name), verify its bone order against the game's, and make its post-process blueprint FC_IK under
/Game/Mods/FreeClimb/<skeleton name>/: one Modify Bone node for each bone the mod poses."""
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
    # (a blueprint only refers to bones by name and order, so the rest pose needn't match exactly)
    ok = names == want
    print('FC skeleton', sk_name, len(names), 'bones', 'OK' if ok else 'MISMATCH (bone order)')
    if not ok: problems.append(sk_name); continue

    # Post-process blueprint, driven by FreeClimb at runtime: the body's bones for the hold climbing
    dest = '/Game/Mods/FreeClimb/' + sk_name
    real = {n.lower(): n for n in names}
    pose_bones = [real[b] for b in POSE_BONES if b in real]
    missing = [b for b in POSE_BONES if b not in real]
    if missing: print('FC   no bones', missing)
    # (the tool can also add a climbing animation with limb IK and a leg rig; unused since v0.87)
    res = unreal.FCAnimToolsLibrary.build_climb_ik(skel, dest, 'FC_IK', [], None, None, None, None, pose_bones)
    bp, err = res if isinstance(res, tuple) else (res, '')
    if bp:
        lib.save_asset(dest + '/FC_IK')
        print('FC   FC_IK:', len(pose_bones), 'posed bones')
    else:
        print('FC   FC_IK FAILED', err); problems.append(sk_name + '/FC_IK')

print('FC done;', 'problems: ' + ', '.join(problems) if problems else 'all OK')
