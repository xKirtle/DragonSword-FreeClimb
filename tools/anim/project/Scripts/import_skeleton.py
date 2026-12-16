"""Run in UnrealEditor-Cmd (-run=pythonscript). Env FC_FBX: skeleton FBX; FC_JSON: the game skeleton's json.
Imports the FBX as a skeletal mesh at the game's own path so its skeleton has the game skeleton's path and name,
then compares the imported reference skeleton (bone order, parents, local pose) with the game's."""
import json, os, unreal

fbx, info = os.environ['FC_FBX'], json.load(open(os.environ['FC_JSON']))
sk_path = info['skeleton'].split('.')[0]                      # /Game/Art/Character/Player/DS_Dana/Meshs/ch_dana_mesh_body_Skeleton
folder, sk_name = sk_path.rsplit('/', 1)
mesh_name = sk_name[:-len('_Skeleton')]

task = unreal.AssetImportTask()
task.filename = fbx
task.destination_path = folder
task.destination_name = mesh_name
task.automated = True
task.replace_existing = True
task.save = True
ui = unreal.FbxImportUI()
ui.import_mesh = True
ui.import_as_skeletal = True
ui.import_animations = False
ui.import_materials = False
ui.import_textures = False
ui.create_physics_asset = False
ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_SKELETAL_MESH
ui.skeletal_mesh_import_data.set_editor_property('import_morph_targets', False)
ui.skeletal_mesh_import_data.set_editor_property('convert_scene', True)
ui.skeletal_mesh_import_data.set_editor_property('use_t0_as_ref_pose', False)
task.options = ui
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])

mesh = unreal.load_asset(folder + '/' + mesh_name)
skel = mesh.skeleton
made = skel.get_path_name().split('.')[0]
if made != sk_path:
    unreal.EditorAssetLibrary.rename_asset(made, sk_path)
    skel = unreal.load_asset(sk_path)
print('FC skeleton', skel.get_path_name())

pose = unreal.AnimPoseExtensions.get_reference_pose(skel)
names = [str(n) for n in unreal.AnimPoseExtensions.get_bone_names(pose)]
want = [b['name'] for b in info['bones']]
print('FC bones', len(names), 'game', len(want), 'same order as the game\'s first', len(names), ':', names == want[:len(names)])
for i, (a, b) in enumerate(zip(names, want)):
    if a != b:
        print('FC first order difference at', i, a, b); break
worst_p = worst_r = 0
for b in info['bones']:
    if b['name'] not in names: continue
    t = unreal.AnimPoseExtensions.get_bone_pose(pose, b['name'], unreal.AnimPoseSpaces.LOCAL)
    p, q = t.translation, t.rotation
    dp = max(abs(p.x - b['pos'][0]), abs(p.y - b['pos'][1]), abs(p.z - b['pos'][2]))
    gq = b['rot']
    dot = abs(q.x * gq[0] + q.y * gq[1] + q.z * gq[2] + q.w * gq[3])
    if dp > worst_p: worst_p, wp = dp, (b['name'], (p.x, p.y, p.z), b['pos'])
    if 1 - dot > worst_r: worst_r, wr = 1 - dot, (b['name'], (q.x, q.y, q.z, q.w), gq)
print('FC worst position difference', worst_p, wp if worst_p else '')
print('FC worst rotation difference', worst_r, wr if worst_r else '')
unreal.EditorAssetLibrary.save_directory('/Game', only_if_is_dirty=True, recursive=True)
