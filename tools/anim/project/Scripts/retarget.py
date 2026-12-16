"""Run in UnrealEditor-Cmd (-run=pythonscript) after import_skeleton.py.
Env: FC_MIXAMO   folder with Y Bot.fbx (with skin) and the animation FBXs
     FC_TARGET   the game character's mesh as rebuilt by import_skeleton.py (/Game/Art/.../ch_dana_mesh_body)
     FC_OUT      where the retargeted animations go (/Game/Mods/FreeClimb/Dana)
     FC_ANIMS    optional: '|'-separated FBX base names to do (default: all)
Imports Y Bot and the Mixamo animations (once), builds IK Rigs for both skeletons from Unreal's own
auto-characterization (it knows Mixamo and the UE mannequin layout the game uses), aligns the two rest poses,
and retargets every animation onto the game skeleton."""
import glob, os, unreal

src = os.environ['FC_MIXAMO']
target_path = os.environ['FC_TARGET']
out = os.environ['FC_OUT']
only = [a for a in os.environ.get('FC_ANIMS', '').split('|') if a]
assets = unreal.AssetToolsHelpers.get_asset_tools()
lib = unreal.EditorAssetLibrary

def log(*a): print('FC', *a)

def fbx_task(path, dest, name, ui):
    t = unreal.AssetImportTask()
    t.filename, t.destination_path, t.destination_name = path, dest, name
    t.automated = t.replace_existing = t.save = True
    t.options = ui
    assets.import_asset_tasks([t])
    return dest + '/' + name

# --- Y Bot and its animations
ybot_path = '/Game/Mixamo/YBot'
if not lib.does_asset_exist(ybot_path):
    ui = unreal.FbxImportUI()
    ui.import_mesh, ui.import_as_skeletal, ui.import_animations = True, True, False
    ui.import_materials = ui.import_textures = ui.create_physics_asset = False
    ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_SKELETAL_MESH
    fbx_task(os.path.join(src, 'Y Bot.fbx'), '/Game/Mixamo', 'YBot', ui)
ybot = unreal.load_asset(ybot_path)
log('source mesh', ybot.get_path_name(), 'skeleton', ybot.skeleton.get_path_name())

def asset_name(f): return os.path.splitext(os.path.basename(f))[0].replace(' ', '_').replace('(', '').replace(')', '')
anims = []
for f in sorted(glob.glob(os.path.join(src, '*.fbx'))):
    base = os.path.splitext(os.path.basename(f))[0]
    if base == 'Y Bot' or (only and base not in only): continue
    path = '/Game/Mixamo/Anims/' + asset_name(f)
    if not lib.does_asset_exist(path):
        ui = unreal.FbxImportUI()
        ui.import_mesh, ui.import_animations, ui.import_as_skeletal = False, True, True
        ui.skeleton = ybot.skeleton
        ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_ANIMATION
        ui.import_materials = ui.import_textures = False
        ui.anim_sequence_import_data.set_editor_property('import_bone_tracks', True)
        ui.anim_sequence_import_data.set_editor_property('animation_length', unreal.FBXAnimationLengthImportType.FBXALIT_EXPORTED_TIME)
        fbx_task(f, '/Game/Mixamo/Anims', asset_name(f), ui)
    a = unreal.load_asset(path)
    if a: anims.append(a)
log('animations', [a.get_name() for a in anims])

# --- IK Rigs
def make_rig(mesh, path):
    folder, name = path.rsplit('/', 1)
    rig = unreal.load_asset(path) if lib.does_asset_exist(path) else assets.create_asset(name, folder, unreal.IKRigDefinition, unreal.IKRigDefinitionFactory())
    c = unreal.IKRigController.get_controller(rig)
    c.set_skeletal_mesh(mesh)
    c.apply_auto_generated_retarget_definition()
    log('rig', name, 'root', c.get_retarget_root(), 'chains', [str(ch.chain_name) for ch in c.get_retarget_chains()])
    lib.save_asset(path)
    return rig

target = unreal.load_asset(target_path)
src_rig = make_rig(ybot, '/Game/Mixamo/IK_YBot')
tgt_rig = make_rig(target, out + '/IK_' + target.get_name())

# --- Retargeter: map chains, align the target's rest pose to the source's T-pose
rt_path = out + '/RTG_YBot_to_' + target.get_name()
folder, name = rt_path.rsplit('/', 1)
rtg = unreal.load_asset(rt_path) if lib.does_asset_exist(rt_path) else assets.create_asset(name, folder, unreal.IKRetargeter, unreal.IKRetargetFactory())
rc = unreal.IKRetargeterController.get_controller(rtg)
rc.set_ik_rig(unreal.RetargetSourceOrTarget.SOURCE, src_rig)
rc.set_ik_rig(unreal.RetargetSourceOrTarget.TARGET, tgt_rig)
rc.auto_map_chains(unreal.AutoMapChainType.FUZZY, True)
rc.auto_align_all_bones(unreal.RetargetSourceOrTarget.TARGET)
lib.save_asset(rt_path)
log('retargeter', rt_path)

# --- Retarget every animation, then move the results into FC_OUT
made = unreal.IKRetargetBatchOperation.duplicate_and_retarget(anims, ybot, target, rtg, '', '', '', '_' + target.get_name(), False)
for m in made:
    if not isinstance(m, unreal.AnimSequence): continue
    dst = out + '/' + m.get_name().replace('_' + target.get_name(), '')
    if lib.does_asset_exist(dst): lib.delete_asset(dst)
    lib.rename_asset(m.get_path_name().split('.')[0], dst)
    a = unreal.load_asset(dst)
    a.set_editor_property('enable_root_motion', False)
    lib.save_asset(dst)
    log('retargeted', dst, 'length %.2f s' % a.get_play_length())
