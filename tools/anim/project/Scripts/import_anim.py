"""Run in UnrealEditor-Cmd (-run=pythonscript). Imports a retargeted animation FBX onto a rebuilt game skeleton.
Env: FC_ANIM_FBX, FC_SKELETON (/Game/... skeleton path), FC_DEST (folder), FC_NAME, FC_CHECK (optional check.json:
expected local bone transforms per frame, compared after import)."""
import json, os, unreal

skel = unreal.load_asset(os.environ['FC_SKELETON'])
dest, name = os.environ['FC_DEST'], os.environ['FC_NAME']
t = unreal.AssetImportTask()
t.filename, t.destination_path, t.destination_name = os.environ['FC_ANIM_FBX'], dest, name
t.automated = t.replace_existing = t.save = True
ui = unreal.FbxImportUI()
ui.import_mesh, ui.import_animations, ui.import_as_skeletal = False, True, True
ui.skeleton = skel
ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_ANIMATION
ui.import_materials = ui.import_textures = False
ad = ui.anim_sequence_import_data
ad.set_editor_property('animation_length', unreal.FBXAnimationLengthImportType.FBXALIT_EXPORTED_TIME)
ad.set_editor_property('import_bone_tracks', True)
ad.set_editor_property('remove_redundant_keys', False)
ad.set_editor_property('convert_scene', True)
t.options = ui
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([t])
path = dest + '/' + name
anim = unreal.load_asset(path)
anim.set_editor_property('enable_root_motion', False)
unreal.EditorAssetLibrary.save_asset(path)
print('FC imported', anim.get_path_name(), 'length %.3f s' % anim.get_play_length(), 'skeleton', anim.get_editor_property('skeleton').get_path_name())

chk = os.environ.get('FC_CHECK')
if chk:
    d = json.load(open(chk))
    opts = unreal.AnimPoseEvaluationOptions()
    worst_p = worst_r = 0
    for c in d['checks']:
        pose = unreal.AnimPoseExtensions.get_anim_pose_at_frame(anim, c['frame'], opts)
        tr = unreal.AnimPoseExtensions.get_bone_pose(pose, c['bone'], unreal.AnimPoseSpaces.LOCAL)
        p, q = tr.translation, tr.rotation
        dp = max(abs(p.x - c['pos'][0]), abs(p.y - c['pos'][1]), abs(p.z - c['pos'][2]))
        g = c['rot']
        dr = 1 - abs(q.x * g[0] + q.y * g[1] + q.z * g[2] + q.w * g[3])
        if dp > worst_p: worst_p, wp = dp, (c, (p.x, p.y, p.z))
        if dr > worst_r: worst_r, wr = dr, (c, (q.x, q.y, q.z, q.w))
    print('FC check', len(d['checks']), 'samples; worst position diff', worst_p, wp if worst_p > 0.5 else '')
    print('FC worst rotation diff (1-|dot|)', worst_r, wr if worst_r > 1e-4 else '')
