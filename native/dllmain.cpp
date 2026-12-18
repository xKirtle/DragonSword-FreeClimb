// FreeClimb native part: lets the character you control on foot climb walls on their own, at the cost of stamina.
//
// The game's own climbing is native code in UDVehicleMovementComponent, a subclass only familiars use; the player's
// UDBaseCharacterMovementComponent has none of it, and the mount code can't run on the player's component. So this
// DLL climbs by itself, once per frame on the game thread (UEngine::Tick pre-callback):
//
//   * Attach: on foot (walking, falling or in the game's jump, custom mode 6/1), pushing the stick or WASD into a
//     wall that is steeper than walkable floor and at least as tall as the character (low obstacles are left to the
//     game's own vaulting). Airborne, it grabs at once; walking, after holding into the wall for AttachDelay.
//   * Climb: the movement component is put in MOVE_None (no gravity, no input of its own) and the DLL moves the
//     actor along the wall with sweeps, facing it, re-tracing the wall each frame so it follows curved rock.
//     Forward = up, back = down, left/right = sideways, relative to the wall.
//   * Exits: reaching the top pulls the character over the edge; climbing down onto floor stands up; the drop key
//     lets go; jump does a climb jump (holding back: jumps off); no wall, out of stamina or the game taking over
//     the movement mode (a hit, death, a cutscene) ends the climb.
//   * Stamina: StaminaMode 1 drains the character's own stamina (UDsStaminaComponent on the player controller,
//     CurrentCharacterStamina_SyncValue, refreshed through its OnRep); 2 only tells the component the action
//     state is CLIMB (to see what the game's stamina table does with it); 0 is free.
//
// No byte patterns: every function is a reflected UFunction called through ProcessEvent, every field is found by
// its reflected name. Animation is not handled yet: while climbing the character holds its idle pose.
//
// Lua functions, registered into the FreeClimb Lua mod:
//   FC_Ready() -> bool, FC_Status() -> string, FC_Set(name, number) -> bool, FC_Get(name) -> number,
//   FC_Probe() -> string (call on the game thread)

#include <Mod/CppUserModBase.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <LuaMadeSimple/LuaMadeSimple.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include <Unreal/UClass.hpp>
#include <Unreal/UFunction.hpp>
#include <Unreal/UScriptStruct.hpp>
#include <Unreal/UEngine.hpp>
#include <Unreal/FProperty.hpp>
#include <Unreal/NameTypes.hpp>
#include <Unreal/Hooks/Hooks.hpp>
#include <Unreal/UAssetRegistry.hpp>
#include <Unreal/UAssetRegistryHelpers.hpp>
#include <Unreal/FAssetData.hpp>
#include <Unreal/SoftObjectPtr.hpp>
#include <Unreal/Property/FStructProperty.hpp>
#include <Unreal/Property/FBoolProperty.hpp>
#include <mutex>
#include <unordered_map>
#include <polyhook2/Detour/x64Detour.hpp>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <memory>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <map>
#include <utility>
#include <vector>

#undef far    // old Windows macros, in the way of ordinary names
#undef near
#include "climb_pose.h"
#include "rock.h"

using namespace RC;
using namespace RC::Unreal;

namespace
{
    // ------------------------------------------------------------------ settings (FC_Set / FC_Get)
#define FREECLIMB_VERSION "0.86"
    constexpr const char* kVersion = FREECLIMB_VERSION;
    struct Setting
    {
        const char* name;
        double value;
    };
    Setting g_settings[] = {
        {"Enabled", 1},
        {"Debug", 0},              // log state once a second
        {"ClimbReplay", 0},        // keys to record a climb and replay it (film.h); in settings.txt
        {"HoldClimbing", 1},       // 1: hands and feet stay on their holds (solver.h), 0: the animation-led climbing of v0.61.
                                   // Its own settings are hold::SETTINGS, in settings.txt
        {"ClimbTempo", 1.45},      // climbing speed as a multiple of the character's own climbing animation's (Dana 51,
                                   // Othello 69 cm/s): how fast the animation plays, the same for everyone. 0: use ClimbSpeed
        {"ClimbSpeed", 100},       // cm/s along the wall with ClimbTempo 0, or for a character without the animation
        {"ClimbSideSpeed", 95},    // cm/s sideways (the shimmy); never faster than climbing up
        {"ShimmyStride", 90},      // cm the hands move per shimmy step (the leading hand reaches, the other meets it)
        {"ShimmyPhase", 0.14},     // share of a step the shimmy animation runs behind the hands' steps (lines their reaches up)
        {"ShimmyHandGap", 35},     // cm between the hands when they meet
        {"ShimmyFootGap", 30},     // cm between the feet when they gather while shimmying (a stride more when wide)
        {"ClimbJumpSpeed", 520},   // cm/s during a climb jump
        {"ClimbJumpTime", 0.35},   // s
        {"LeapHeight", 2.6},       // leg lengths a jump goes straight up with HoldClimbing (to the side: the two above)
        {"LeapFar", 1.3},          // times both of those: how long a jump is. It takes the root of this longer
        {"LeapTime", 0.9},         // s it takes (with LeapFar 1); 6 to watch it slowly
        {"LeapCoil", 0.2},         // s more for the crouch before it (on an overhang up to 0.75 more of this)
        {"LeapHang", 0.6},         // s more hanging from the hands and swinging, landing on an overhang
        {"AttachDelay", 0.2},      // s of pushing into a wall from the ground before grabbing it
        {"ReachDistance", 45},     // cm beyond the capsule radius a wall is grabbed from
        {"WallGap", 8},            // cm between capsule and wall while climbing
        {"ClimbRadius", 14},       // cm capsule radius while climbing: the body hugs the wall (0: keep the game's)
        {"MaxWallNormalZ", -1},    // surfaces flatter than this are floor, not wall; -1: what the character can't walk on
        {"MinWallNormalZ", -0.9},  // overhangs steeper than this (about 65 degrees past vertical) can't be climbed
        {"TiltToWall", 1},         // 1: lean the body parallel to the wall (needed for overhangs and slopes)
        {"DiagReach", 50},         // cm hands reach sideways toward a diagonal (feet 60% of it)
        {"FootLead", 0},           // s the feet run ahead of the arms in the loop (0: as the animation has them)
        {"DiagRoll", 0},           // degrees the body rolls toward a diagonal (0: blend gaits instead)
        {"DiagRollRate", 6},       // how fast it rolls (1/s)
        {"DiagRollSign", 1},       // flips the roll direction (engine convention check)
        {"NoVault", 1},            // 1: the game's own vault over a low edge is off while climbing
        {"StandQuiet", 1},         // 1: stop the game's landing animation after the move over the top (2: whatever it plays then)
        {"StandQuietBlend", 0.1},  // s it blends out over
        {"RegrabDelay", 0.5},      // s after letting go before grabbing again
        {"ClimbInvisible", 0},     // 1: also climb what isn't drawn (sight.h); in settings.txt
        {"GrabWhileBusy", 0},      // 1: grab walls also while pushing, carrying or escorting (to see what was grabbed then)
        {"UphillLimit", 0.35},     // a slope where the game cuts uphill walking speed to this or less is climbable
        {"StaminaMode", 1},        // 0 free, 1 climbing costs stamina (the game's CLIMB rows, see state_hook)
        // The server charges climbing from CharacterStaminaData.xml (CLIMB 8/s, CLIMB_STAND 0, CLIMB_JUMP 16 once);
        // these only mirror it, so the mod knows when stamina runs out between the server's updates.
        {"StaminaJump", 16},       // stamina a climb jump needs (the game's CLIMB_JUMP row charges it)
        {"StaminaToStart", 12},    // stamina needed to grab a wall
        {"IncludeDynamic", 0},     // 1: also climb WorldDynamic objects (moving platforms...)
        // Animation: the character's own parkour climb-up animation (ch_*_parkour_test_02_ani), played in a montage
        // slot. On the wall it's held at one frame (PoseTime, a share of its length) and rocked around it while
        // moving (PoseSwing); climbing over the top plays it through, from MantleStart, in MantleTime seconds.
        {"Animate", 1},
        {"IK", 1},                 // hands and feet reach for the rock (FreeClimb's post-process IK blueprint, from the pak)
        {"IKTest", 0},             // debug: 1 = raise the left hand above the head (proves the IK runs)
        {"IKReach", 45},           // cm a hand or foot may move off its animated spot to reach the rock
        {"IKHandGap", 4},          // cm between the rock and the hand / foot bone
        {"IKFootGap", 12},         // cm between the rock and the foot bone
        {"IKElbowOut", 30},        // cm the elbows are aimed out to the side, below the hands
        {"IKSideSlip", 20},        // cm a planted hand may lag sideways before it re-plants
        {"IKFootSlip", 30},        // cm a planted foot may fall behind before it steps (half that sideways)
        {"IKHandSpread", 17},      // cm from the body's middle to each hand (about shoulder width)
        {"IKHandNarrow", 0.8},     // 0..1: how far the hands are moved to that spread
        {"IKFootLift", 22},        // cm the feet are raised toward the hips (bends the legs)
        {"IKFootNarrow", 0.3},     // 0..1: how far the feet are pulled in toward the body's middle
        {"IKFootLiftOff", 8},      // cm a foot between holds comes off the rock
        {"IKLegMax", 0.85},        // 0..1: how far of its full length a leg may stretch (keeps the knees bent)
        {"IKArmMax", 0.85},        // 0..1: how far of its full length an arm may stretch (0: no limit)
        {"Gait", 0},               // 1 procedural climbing (holds placed by the mod, any direction), 0 the older animation-led one
        {"GaitStride", 60},        // cm each hand / foot moves per step (scaled by the character's leg length)
        {"GaitFootGap", 40},       // cm between the feet at rest
        {"GaitStepTime", 0.4},     // a step's duration as a share of the time the body takes to cover a stride
        {"GaitPoseTime", -1},      // s into the climbing loop held as the posture; -1: pick it (even limbs, hips close in)
        {"GaitHandReach", 0.95},   // a planted hand steps before its arm is stretched past this share of its length
        {"GaitSymmetric", 1},      // rest spots: hands level, feet level
        {"GaitFootReach", 0.85},   // the same for a foot and its leg
        {"BenchFreeStamina", 1},   // test bench: climbing costs no stamina while it runs
        {"GaitBodyRate", 1.0},     // body sways per stride climbed (1: one drift each way per two strides)
        {"GaitBodySway", 0.12},    // s of the climbing loop the body drifts either side of its posture frame
        {"GaitHandLift", 8},       // cm a hand comes off the rock while it moves
        {"GaitFootLift", 10},      // cm a foot comes off the rock while it moves
        {"GaitSettle", 12},        // cm off its rest spot a limb may be when still before it re-places
        {"ClothGravity", 30000},   // how strongly cloth hangs down while climbing; 0: as the game has it
        {"ClothAway", 0.5},        // ... and how far from straight down it hangs away from the wall (0.5: 27 degrees)
        {"ClothTrail", 1},         // ... 1: it lags behind when a limb swings, 0: it swings round with it
        {"ClothCalm", 0},          // ... 1/s: how quickly its swinging is taken out of it, on top of what the game does
        {"Sheathe", 1},            // 1: put a drawn weapon away when a climb starts
        {"BenchPlan", 0},          // test bench: 0 every direction, 1 to the top, 2 jumps, 3 stop and go, 4 hang still for a minute
        {"BenchCam", 0},           // test bench: degrees the camera is turned from looking straight at the wall
        {"BenchKeys", 0},          // test: 1 also tells the game about the bench's stick, as real keys do
        {"BenchRide", 0},          // test: 1 calls the familiar 2 s into the next climb, and gets off it 5 s later
        {"BenchGo", 0},            // test bench: set to 1 (F11, or a file named bench.go in the mod folder) to run it
        {"LegSolver", 1},          // 1 legs through the full-body leg rig (one-way knees), 0 the older two-bone IK
        {"KneeMode", 0},           // 0 aim from the animation's knee, 1 above the leg's middle, 2 no leg IK, 3 KneeSplay
        {"KneeSplay", 40},         // KneeMode 3: degrees the knees point out from straight at the wall (90: sideways)
        {"KneeSplayMax", 80},      // KneeMode 3: the widest splay used to keep a knee off the rock
        {"KneeClear", 4},          // cm a knee keeps off the rock
        {"IKKneeIn", 15},          // cm the knee aim point sits toward the rock from the animated knee
        {"IKKneeOut", 10},         // cm the knee aim point sits out to that leg's side
        {"ClimbAnimRate", 1.0},    // FreeClimb's own climbing loop (pak): animation speed at full climbing speed
        {"AnimSlot", 0},           // 0 FullBody, 1 DefaultSlot
        {"PoseTime", 0.3},
        {"PoseSwing", 0.04},
        {"PoseRate", 1.2},         // swings a second at full climbing speed
        {"MantleStart", 0.0},
        {"MantleTime", 0.8},
    };
    hold::Params g_hold;   // the hold-based climbing's settings
    auto find_setting(const char* name) -> double*
    {
        for (auto& s : g_settings)
            if (strcmp(s.name, name) == 0) return &s.value;
        for (auto& s : hold::SETTINGS)
            if (strcmp(s.name, name) == 0) return &(g_hold.*s.value);
        return nullptr;
    }
    auto setting(const char* name) -> double&
    {
        if (double* v = find_setting(name)) return *v;
        static double dummy = 0;
        return dummy;
    }
#define CFG(n) setting(#n)

    bool g_ready = false;
    std::string g_status = "not set up yet";

    auto log(const std::string& s) -> void
    {
        Output::send<LogLevel::Normal>(STR("[FreeClimb native] {}\n"), std::wstring(s.begin(), s.end()));
    }

    // ------------------------------------------------------------------ math (UE 5 vectors are doubles)
    struct V3
    {
        double x{}, y{}, z{};
        V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
        V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
        V3 operator*(double s) const { return {x * s, y * s, z * s}; }
        V3 operator-() const { return {-x, -y, -z}; }
    };
    struct Rot
    {
        double pitch{}, yaw{}, roll{};
    };
    auto dot(const V3& a, const V3& b) -> double { return a.x * b.x + a.y * b.y + a.z * b.z; }
    auto cross(const V3& a, const V3& b) -> V3 { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
    auto len(const V3& a) -> double { return std::sqrt(dot(a, a)); }
    auto norm(const V3& a) -> V3
    {
        double l = len(a);
        return l > 1e-6 ? a * (1.0 / l) : V3{};
    }
    auto flat(const V3& a) -> V3 { return norm(V3{a.x, a.y, 0}); }
    const V3 kUp{0, 0, 1};
    constexpr double kPi = 3.14159265358979323846;

    // ------------------------------------------------------------------ reflection helpers
    template <typename T>
    auto at(void* base, int off) -> T&
    {
        return *reinterpret_cast<T*>(static_cast<uint8_t*>(base) + off);
    }

    auto offset_in(UStruct* s, const wchar_t* name) -> int
    {
        if (!s) return -1;
        for (FProperty* p : s->ForEachPropertyInChain())
            if (p->GetName() == name) return p->GetOffset_Internal();
        return -1;
    }

    std::vector<std::wstring> g_missing;

    auto need_offset(UStruct* s, const wchar_t* name) -> int
    {
        int o = offset_in(s, name);
        if (o < 0) g_missing.push_back(std::wstring(s ? s->GetName() : STR("?")) + STR(".") + name);
        return o;
    }

    template <typename T>
    auto need_object(const wchar_t* path) -> T
    {
        auto o = UObjectGlobals::StaticFindObject<T>(nullptr, nullptr, path);
        if (!o) g_missing.push_back(path);
        return o;
    }

    // A reflected function with its parameter offsets looked up once.
    struct Fn
    {
        UFunction* f{};
        std::vector<std::pair<std::wstring, int>> offs;

        auto bind(const wchar_t* path, std::initializer_list<const wchar_t*> params) -> void
        {
            f = need_object<UFunction*>(path);
            if (!f) return;
            if (f->GetParmsSize() > 1024) g_missing.push_back(std::wstring(path) + STR(" (parameters too large)"));
            for (auto p : params) offs.emplace_back(p, need_offset(f, p));
        }
        auto off(const wchar_t* name) const -> int
        {
            for (auto& [n, o] : offs)
                if (n == name) return o;
            return -1;
        }
    };

    struct Call
    {
        alignas(16) uint8_t buf[1024]{};
        uint8_t scratch[64]{};
        const Fn& fn;
        explicit Call(const Fn& f) : fn(f) {}
        template <typename T>
        auto p(const wchar_t* name) -> T&
        {
            int o = fn.off(name);
            return o < 0 ? *reinterpret_cast<T*>(scratch) : at<T>(buf, o);
        }
        auto run(UObject* target) -> void { target->ProcessEvent(fn.f, buf); }
    };

    // ------------------------------------------------------------------ what the DLL uses from the game
    struct Game
    {
        UObject* statics{};   // Default__GameplayStatics
        UObject* kismet{};    // Default__KismetSystemLibrary
        UClass* player_character{};
        UClass* player_controller{};
        UClass* ds_player_controller{};

        int engine_viewport = -1;
        int char_movement = -1, char_capsule = -1, pawn_controller = -1;
        int cmc_mode = -1, cmc_custom = -1, cmc_velocity = -1, cmc_walkable_z = -1, cmc_accel = -1;
        // The game's slope speed limits (UDBaseCharacterMovementComponent); optional.
        int limit_enable = -1, limit_angle[3] = {-1, -1, -1}, limit_up[3] = {-1, -1, -1};
        int pc_stamina = -1;
        int st_max = -1, st_cur = -1, st_state = -1;
        int hit_point = -1, hit_normal = -1, hit_distance = -1, hit_time = -1, hit_plane = -1;


        Fn get_player_character, line_trace, get_location, set_location, set_rotation, control_rotation;
        Fn key_down, key_analog, capsule_radius, capsule_half_height, set_movement_mode, stamina_onrep, set_capsule_radius;
        // Animation (optional: without these the climbing still works, unanimated).
        bool anim_ok = false;
        int char_mesh = -1, seq_length = -1;
        int motion_data = -1, motion_wait = -1;
        int ch_action = -1;
        // weapons (optional): which one hangs where, now and out of combat
        int ch_weapons = -1, ch_weapon_tags = -1, weapon_now = -1, weapons_rest = -1;
        int wd_id = -1, wd_socket = -1, wd_hide = -1, wd_size = 0;
        Fn active_montage;
        Fn get_anim_instance, play_slot, montage_set_position, montage_set_rate, montage_stop, montage_is_playing;
        Fn num_bones, bone_name, parent_bone, ref_pose, load_asset, actor_forward, set_disable_pp, comp_to_world;
        Fn socket_location, socket_transform;
        int linked_instances = -1;
        int mesh_asset = -1, mesh_pp = -1, comp_pp_inst = -1;   // SkeletalMeshComponent.SkeletalMeshAsset,
                                                                 // SkeletalMesh.PostProcessAnimBlueprint, ...PostProcessAnimInstance
        UClass* skeletal_mesh{};
    } G;

    auto setup_anim() -> void
    {
        size_t before = g_missing.size();
        auto character = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.Character"));
        G.char_mesh = need_offset(character, STR("Mesh"));
        G.get_anim_instance.bind(STR("/Script/Engine.SkeletalMeshComponent:GetAnimInstance"), {STR("ReturnValue")});
        G.play_slot.bind(STR("/Script/Engine.AnimInstance:PlaySlotAnimationAsDynamicMontage"),
                         {STR("Asset"), STR("SlotNodeName"), STR("BlendInTime"), STR("BlendOutTime"), STR("InPlayRate"),
                          STR("LoopCount"), STR("BlendOutTriggerTime"), STR("InTimeToStartMontageAt"), STR("ReturnValue")});
        G.montage_set_position.bind(STR("/Script/Engine.AnimInstance:Montage_SetPosition"), {STR("Montage"), STR("NewPosition")});
        G.montage_set_rate.bind(STR("/Script/Engine.AnimInstance:Montage_SetPlayRate"), {STR("Montage"), STR("NewPlayRate")});
        G.montage_stop.bind(STR("/Script/Engine.AnimInstance:Montage_Stop"), {STR("InBlendOutTime"), STR("Montage")});
        G.montage_is_playing.bind(STR("/Script/Engine.AnimInstance:Montage_IsPlaying"), {STR("Montage"), STR("ReturnValue")});
        G.seq_length = need_offset(UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.AnimSequenceBase")),
                                   STR("SequenceLength"));
        G.num_bones.bind(STR("/Script/Engine.SkinnedMeshComponent:GetNumBones"), {STR("ReturnValue")});
        G.bone_name.bind(STR("/Script/Engine.SkinnedMeshComponent:GetBoneName"), {STR("BoneIndex"), STR("ReturnValue")});
        G.parent_bone.bind(STR("/Script/Engine.SkinnedMeshComponent:GetParentBone"), {STR("BoneName"), STR("ReturnValue")});
        G.ref_pose.bind(STR("/Script/Engine.SkinnedMeshComponent:GetRefPoseTransform"), {STR("BoneIndex"), STR("ReturnValue")});
        G.load_asset.bind(STR("/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking"), {STR("Asset"), STR("ReturnValue")});
        G.actor_forward.bind(STR("/Script/Engine.Actor:GetActorForwardVector"), {STR("ReturnValue")});
        G.comp_to_world.bind(STR("/Script/Engine.SceneComponent:K2_GetComponentToWorld"), {STR("ReturnValue")});
        G.socket_location.bind(STR("/Script/Engine.SceneComponent:GetSocketLocation"), {STR("InSocketName"), STR("ReturnValue")});
        G.socket_transform.bind(STR("/Script/Engine.SceneComponent:GetSocketTransform"), {STR("InSocketName"), STR("TransformSpace"), STR("ReturnValue")});
        G.set_disable_pp.bind(STR("/Script/Engine.SkeletalMeshComponent:SetDisablePostProcessBlueprint"),
                              {STR("bInDisablePostProcess")});
        // IK (optional: without these the climb just isn't IK'd)
        G.skeletal_mesh = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.SkeletalMesh"));
        auto smc = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/Engine.SkeletalMeshComponent"));
        G.mesh_asset = offset_in(smc, STR("SkeletalMeshAsset"));
        G.linked_instances = offset_in(smc, STR("LinkedInstances"));
        G.comp_pp_inst = offset_in(smc, STR("PostProcessAnimInstance"));
        G.mesh_pp = offset_in(G.skeletal_mesh, STR("PostProcessAnimBlueprint"));
        G.anim_ok = g_missing.size() == before;
        if (!G.anim_ok)
        {
            std::string m = "animation off, missing:";
            for (size_t i = before; i < g_missing.size(); ++i) m += " " + std::string(g_missing[i].begin(), g_missing[i].end());
            log(m);
            g_missing.resize(before);
        }
    }

    auto setup() -> bool
    {
        g_missing.clear();
        G.statics = need_object<UObject*>(STR("/Script/Engine.Default__GameplayStatics"));
        G.kismet = need_object<UObject*>(STR("/Script/Engine.Default__KismetSystemLibrary"));
        G.player_character = need_object<UClass*>(STR("/Script/DS.DsPlayerCharacter"));
        G.player_controller = need_object<UClass*>(STR("/Script/Engine.PlayerController"));
        G.ds_player_controller = need_object<UClass*>(STR("/Script/DS.DsPlayerController"));
        auto engine_cls = need_object<UClass*>(STR("/Script/Engine.Engine"));
        auto character = need_object<UClass*>(STR("/Script/Engine.Character"));
        auto pawn = need_object<UClass*>(STR("/Script/Engine.Pawn"));
        auto cmc = need_object<UClass*>(STR("/Script/Engine.CharacterMovementComponent"));
        auto stamina = need_object<UClass*>(STR("/Script/DS.DsStaminaComponent"));
        auto hit = need_object<UScriptStruct*>(STR("/Script/Engine.HitResult"));
        if (!g_missing.empty()) return false;

        G.engine_viewport = need_offset(engine_cls, STR("GameViewport"));
        G.char_movement = need_offset(character, STR("CharacterMovement"));
        G.char_capsule = need_offset(character, STR("CapsuleComponent"));
        G.pawn_controller = need_offset(pawn, STR("Controller"));
        G.cmc_mode = need_offset(cmc, STR("MovementMode"));
        G.cmc_custom = need_offset(cmc, STR("CustomMovementMode"));
        G.cmc_velocity = need_offset(cmc, STR("Velocity"));
        G.cmc_accel = need_offset(cmc, STR("MaxAcceleration"));
        G.cmc_walkable_z = need_offset(cmc, STR("WalkableFloorZ"));
        if (auto base_cmc = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/DS.DBaseCharacterMovementComponent")))
        {
            G.limit_enable = offset_in(base_cmc, STR("bEnableLimitSpeedAngle"));
            const wchar_t* an[3] = {STR("LimitSpeedAngle_1"), STR("LimitSpeedAngle_2"), STR("LimitSpeedAngle_3")};
            const wchar_t* un[3] = {STR("LimitUpSpeedValue_1"), STR("LimitUpSpeedValue_2"), STR("LimitUpSpeedValue_3")};
            for (int i = 0; i < 3; ++i) G.limit_angle[i] = offset_in(base_cmc, an[i]), G.limit_up[i] = offset_in(base_cmc, un[i]);
        }
        G.pc_stamina = need_offset(G.ds_player_controller, STR("StaminaComponent"));
        // (optional: without these the idle animations play on while climbing)
        G.motion_data = offset_in(G.player_character, STR("MotionDataAsset"));
        G.ch_action = offset_in(G.player_character, STR("ActionComponent"));
        G.ch_weapons = offset_in(G.player_character, STR("CharacterWeaponMap"));
        G.ch_weapon_tags = offset_in(G.player_character, STR("WeaponTagDataAsset"));
        if (auto c = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/DS.DsWeaponActor"))) G.weapon_now = offset_in(c, STR("CurWeaponData"));
        if (auto c = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/DS.DsWeaponTagDataAsset"))) G.weapons_rest = offset_in(c, STR("WeaponData_NoneCombat"));
        if (auto d = UObjectGlobals::StaticFindObject<UScriptStruct*>(nullptr, nullptr, STR("/Script/DS.DsWeaponData")))
        {
            G.wd_id = offset_in(d, STR("WeaponID")), G.wd_socket = offset_in(d, STR("AttachSocket")), G.wd_hide = offset_in(d, STR("bHide"));
            G.wd_size = d->GetStructureSize();
        }
        if (auto motions = UObjectGlobals::StaticFindObject<UClass*>(nullptr, nullptr, STR("/Script/DS.DsMotionDataAsset")))
            G.motion_wait = offset_in(motions, STR("WorldMotionWaitTime"));
        if (auto f = UObjectGlobals::StaticFindObject<UFunction*>(nullptr, nullptr, STR("/Script/Engine.AnimInstance:GetCurrentActiveMontage")); f)
            G.active_montage.bind(STR("/Script/Engine.AnimInstance:GetCurrentActiveMontage"), {STR("ReturnValue")});
        G.st_max = need_offset(stamina, STR("CharacterMaxStamina"));
        G.st_cur = need_offset(stamina, STR("CurrentCharacterStamina_SyncValue"));
        G.st_state = need_offset(stamina, STR("CurActionStateType"));
        G.hit_point = need_offset(hit, STR("ImpactPoint"));
        G.hit_normal = need_offset(hit, STR("ImpactNormal"));
        G.hit_distance = need_offset(hit, STR("Distance"));
        G.hit_time = need_offset(hit, STR("Time"));
        G.hit_plane = need_offset(hit, STR("Normal"));


        G.get_player_character.bind(STR("/Script/Engine.GameplayStatics:GetPlayerCharacter"),
                                    {STR("WorldContextObject"), STR("PlayerIndex"), STR("ReturnValue")});
        G.line_trace.bind(STR("/Script/Engine.KismetSystemLibrary:LineTraceSingleForObjects"),
                          {STR("WorldContextObject"), STR("Start"), STR("End"), STR("ObjectTypes"), STR("bTraceComplex"),
                           STR("DrawDebugType"), STR("OutHit"), STR("bIgnoreSelf"), STR("ReturnValue")});
        G.get_location.bind(STR("/Script/Engine.Actor:K2_GetActorLocation"), {STR("ReturnValue")});
        G.set_location.bind(STR("/Script/Engine.Actor:K2_SetActorLocation"),
                            {STR("NewLocation"), STR("bSweep"), STR("SweepHitResult"), STR("bTeleport"), STR("ReturnValue")});
        G.set_rotation.bind(STR("/Script/Engine.Actor:K2_SetActorRotation"), {STR("NewRotation"), STR("bTeleportPhysics")});
        G.control_rotation.bind(STR("/Script/Engine.Controller:GetControlRotation"), {STR("ReturnValue")});
        G.key_down.bind(STR("/Script/Engine.PlayerController:IsInputKeyDown"), {STR("Key"), STR("ReturnValue")});
        G.key_analog.bind(STR("/Script/Engine.PlayerController:GetInputAnalogKeyState"), {STR("Key"), STR("ReturnValue")});
        G.capsule_radius.bind(STR("/Script/Engine.CapsuleComponent:GetScaledCapsuleRadius"), {STR("ReturnValue")});
        G.capsule_half_height.bind(STR("/Script/Engine.CapsuleComponent:GetScaledCapsuleHalfHeight"), {STR("ReturnValue")});
        G.set_capsule_radius.bind(STR("/Script/Engine.CapsuleComponent:SetCapsuleRadius"), {STR("Radius"), STR("bUpdateOverlaps")});
        G.set_movement_mode.bind(STR("/Script/Engine.CharacterMovementComponent:SetMovementMode"),
                                 {STR("NewMovementMode"), STR("NewCustomMode")});
        G.stamina_onrep.bind(STR("/Script/DS.DsStaminaComponent:OnRep_CurrentCharacterStamina_Sync"), {});
        return g_missing.empty();
    }

    // ------------------------------------------------------------------ game calls
    enum : uint8_t
    {
        MOVE_None = 0,
        MOVE_Walking = 1,
        MOVE_Falling = 3,
        MOVE_Custom = 6
    };
    constexpr uint8_t kCustomLaunch = 1;     // DENM_MovementCustomMode::Launch: the game's jump
    constexpr uint8_t kActionStand = 1;       // EActionStateType::STAND
    constexpr uint8_t kActionClimbStand = 6;  // CLIMB_STAND (the server charges 0)
    constexpr uint8_t kActionClimb = 7;       // CLIMB (8 stamina a second)
    constexpr uint8_t kActionClimbJump = 8;   // CLIMB_JUMP (16 once)
    constexpr uint8_t kActionFalling = 17;    // FALLING

    struct Hit
    {
        bool hit{};
        V3 point, normal;
        double distance{};
    };

    uint8_t g_object_types[2] = {0, 1};   // ObjectTypeQuery1 = WorldStatic, ObjectTypeQuery2 = WorldDynamic

    auto trace(UObject* self, const V3& from, const V3& to) -> Hit
    {
        Call c(G.line_trace);
        c.p<UObject*>(STR("WorldContextObject")) = self;
        c.p<V3>(STR("Start")) = from;
        c.p<V3>(STR("End")) = to;
        struct
        {
            uint8_t* data;
            int32_t num, max;
        } types{g_object_types, CFG(IncludeDynamic) != 0 ? 2 : 1, 2};
        std::memcpy(&c.p<uint8_t>(STR("ObjectTypes")), &types, sizeof types);
        c.p<bool>(STR("bIgnoreSelf")) = true;
        c.run(G.kismet);
        Hit h;
        h.hit = c.p<bool>(STR("ReturnValue"));
        if (h.hit)
        {
            auto out = &c.p<uint8_t>(STR("OutHit"));
            h.point = at<V3>(out, G.hit_point);
            h.normal = at<V3>(out, G.hit_normal);
            h.distance = at<float>(out, G.hit_distance);
        }
        return h;
    }

    auto narrow(const std::wstring& w) -> std::string;
    #include "sight.h"
    bool g_sight_go = false, g_sight_there = false;
    V3 g_last_wish{};                                       // the way last pushed while not climbing: the rock recorder looks that way
    V3 g_sight_from;

    auto location(UObject* actor) -> V3
    {
        Call c(G.get_location);
        c.run(actor);
        return c.p<V3>(STR("ReturnValue"));
    }

    auto move_to(UObject* actor, const V3& to, bool sweep = true) -> bool
    {
        Call c(G.set_location);
        c.p<V3>(STR("NewLocation")) = to;
        c.p<bool>(STR("bSweep")) = sweep;
        c.run(actor);
        return c.p<bool>(STR("ReturnValue"));
    }

    // Turn to look along dir; the pitch follows dir's slope (0 for a flat direction).
    // Sweep by delta; when something blocks, slide along it (up to 3 times), the way character movement does.
    // A plain sweep stops dead on the crease where two slopes meet, which is where climbing got stuck.
    struct SlideResult
    {
        bool blocked = false;
        V3 normal;   // the last surface that blocked the move
    };

    auto slide(UObject* actor, V3 delta) -> SlideResult
    {
        SlideResult r;
        for (int i = 0; i < 3 && len(delta) > 0.01; ++i)
        {
            V3 from = location(actor);
            Call c(G.set_location);
            c.p<V3>(STR("NewLocation")) = from + delta;
            c.p<bool>(STR("bSweep")) = true;
            c.run(actor);
            auto hit = &c.p<uint8_t>(STR("SweepHitResult"));
            float time = at<float>(hit, G.hit_time);
            V3 n = norm(at<V3>(hit, G.hit_plane));
            if (len(n) < 0.5 || time >= 1.0f) return r;   // not blocked
            r.blocked = true;
            r.normal = n;
            V3 rest = delta * (1.0 - time);
            delta = rest - n * dot(rest, n) + n * 0.5;    // along the blocking surface, a hair off it
        }
        return r;
    }

    // Body roll on the wall, in degrees: + tilts the body's up toward its right (diagonal climbing)
    double g_roll = 0;

    auto face(UObject* actor, const V3& dir, double roll = 0) -> void
    {
        Call c(G.set_rotation);
        double pitch = std::atan2(dir.z, std::sqrt(dir.x * dir.x + dir.y * dir.y)) * 180.0 / kPi;
        c.p<Rot>(STR("NewRotation")) = Rot{pitch, std::atan2(dir.y, dir.x) * 180.0 / kPi, roll * CFG(DiagRollSign)};
        c.run(actor);
    }

    auto set_mode(UObject* cmc, uint8_t mode, uint8_t custom = 0) -> void
    {
        Call c(G.set_movement_mode);
        c.p<uint8_t>(STR("NewMovementMode")) = mode;
        c.p<uint8_t>(STR("NewCustomMode")) = custom;
        c.run(cmc);
    }

    auto float_call(const Fn& fn, UObject* self) -> double
    {
        Call c(fn);
        c.run(self);
        return c.p<float>(STR("ReturnValue"));
    }

    struct Key
    {
        const wchar_t* name;
        FName fname{};
        bool made = false;
        double stuck = 0;       // s the game has taken it for held though it isn't
        auto get() -> FName
        {
            if (!made) fname = FName(name, FNAME_Add), made = true;
            return fname;
        }
    };
    Key kW{STR("W")}, kA{STR("A")}, kS{STR("S")}, kD{STR("D")}, kSpace{STR("SpaceBar")}, kX{STR("X")};
    Key kPadX{STR("Gamepad_LeftX")}, kPadY{STR("Gamepad_LeftY")}, kPadA{STR("Gamepad_FaceButton_Bottom")},
        kPadB{STR("Gamepad_FaceButton_Right")};

    auto key_down(UObject* pc, Key& k) -> bool
    {
        Call c(G.key_down);
        c.p<FName>(STR("Key")) = k.get();   // FKey: KeyName, then a details pointer left null
        c.run(pc);
        return c.p<bool>(STR("ReturnValue"));
    }
    // Held down, as the game sees it and as the keyboard has it. When a menu or message takes the keyboard just as a key is let
    // go, the game never hears of it and goes on taking the key for held.
    auto key_held(UObject* pc, Key& k, int vk, double dt) -> bool
    {
        if (!key_down(pc, k)) return k.stuck = 0, false;
        if (GetAsyncKeyState(vk) & 0x8000) return k.stuck = 0, true;
        if (k.stuck < 0.25 && (k.stuck += dt) >= 0.25) log(std::string("input: the game takes ") + (vk == VK_SPACE ? std::string("Space") : std::string(1, static_cast<char>(vk))) + " for held, but it isn't");
        return false;
    }
    auto key_axis(UObject* pc, Key& k) -> double
    {
        Call c(G.key_analog);
        c.p<FName>(STR("Key")) = k.get();
        c.run(pc);
        return c.p<float>(STR("ReturnValue"));
    }

    // ------------------------------------------------------------------ stamina
    struct Stamina
    {
        UObject* comp{};
        auto valid() const -> bool { return comp != nullptr; }
        auto max() const -> float { return at<float>(comp, G.st_max); }
        auto cur() const -> float { return at<float>(comp, G.st_cur); }
        auto fraction() const -> double { return max() > 0 ? cur() / max() : 1.0; }
    };

    auto stamina_of(UObject* pc) -> Stamina
    {
        if (!pc || !pc->IsA(G.ds_player_controller)) return {};
        return {at<UObject*>(pc, G.pc_stamina)};
    }

    // Stamina is worked out on the client, by the character's UDsStaminaComponent (the built-in server only takes
    // the totals the client sends it). Each frame the component looks up the row for CurActionStateType (0xDB) in
    // its stamina rows (0xE0: CharacterStaminaData) and, for a USE row, takes LoopStamina * dt off its working
    // value (0xB0), which then shows in the HUD (CurrentCharacterStamina_SyncValue, 0xAC). A change of state also
    // charges the new row's OnceStamina. The rows already include the climbing ones: CLIMB 8 a second,
    // CLIMB_STAND 0, CLIMB_JUMP 16 once. The game sets the state through one function:
    //
    //   void SetActionState(UDsStaminaComponent*, ADsPlayerCharacter*, uint8 EActionStateType)
    //
    // While the character climbs, the hook below turns whatever state the game sets (MOVE, STAND: they heal) into
    // the climbing one, and the mod sets the climbing state itself when it changes (start, moving / still, climb
    // jump) and a normal one when the climb ends. Research notes: DEVELOPMENT.md, "Stamina".
    constexpr int kStaminaWorking = 0xB0;   // the component's working stamina (not reflected)

    auto pool_on() -> bool { return CFG(StaminaMode) == 1; }

    std::unique_ptr<PLH::x64Detour> g_state_detour;
    uint64_t g_state_tramp = 0;
    std::string g_state_status = "not hooked";

    double g_stood = 0;   // s left in which the game's landing animation is stopped: the mod has just stood the character up

    struct StateSwap
    {
        UObject* character{};
        uint8_t climb_state = 0;   // != 0: the state the character must have while it climbs
        uint8_t game_last = 0;     // last state the game tried to set for the character
        int swapped = 0;
        FWeakObjectPtr comp;       // the stamina component it was set on
    } R;

    auto state_hook(UObject* comp, UObject* character, uint8_t state) -> uint64_t
    {
        if (character && character == R.character)
        {
            R.game_last = state;
            if (R.climb_state != 0 && state != R.climb_state) state = R.climb_state, R.swapped++;
        }
        return PLH::FnCast(g_state_tramp, &state_hook)(comp, character, state);
    }

    auto set_state_now(UObject* comp, UObject* character, uint8_t state) -> void
    {
        if (g_state_detour && comp && character && state != 0) PLH::FnCast(g_state_tramp, &state_hook)(comp, character, state);
    }

    auto set_climb_state(const Stamina& st, UObject* character, uint8_t state) -> void
    {
        if (!pool_on() || !g_state_detour) return;
        R.climb_state = state;
        if (st.valid()) R.comp = FWeakObjectPtr(st.comp);
        if (st.valid() && at<uint8_t>(st.comp, G.st_state) != state) set_state_now(st.comp, character, state);
    }

    auto find_pattern(const int16_t* pat, size_t n, int& count) -> uint8_t*
    {
        auto base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        auto nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
        auto sec = IMAGE_FIRST_SECTION(nt);
        uint8_t* found = nullptr;
        count = 0;
        for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
        {
            if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
            uint8_t* p = base + sec->VirtualAddress;
            size_t size = sec->Misc.VirtualSize;
            for (size_t o = 0; o + n < size; ++o)
            {
                if (p[o] != pat[0]) continue;
                size_t k = 1;
                while (k < n && (pat[k] < 0 || p[o + k] == pat[k])) ++k;
                if (k == n) found = found ? found : p + o, ++count;
            }
        }
        return count == 1 ? found : nullptr;
    }

    // Find SetActionState by its first bytes and hook it.
    auto hook_state() -> void
    {
        static const int16_t pat[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
                                      0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x99, 0x90, 0x00, 0x00, 0x00, 0x41, 0x0F, 0xB6, 0xF8};
        int count = 0;
        uint8_t* found = find_pattern(pat, sizeof pat / sizeof pat[0], count);
        char buf[160];
        if (!found)
        {
            snprintf(buf, sizeof buf, "SetActionState not found (%d matches): climbing won't cost stamina", count);
            g_state_status = buf;
            return;
        }
        g_state_detour = std::make_unique<PLH::x64Detour>(reinterpret_cast<uint64_t>(found), reinterpret_cast<uint64_t>(&state_hook),
                                                          &g_state_tramp);
        if (!g_state_detour->hook())
        {
            g_state_detour.reset();
            g_state_status = "could not hook SetActionState: climbing won't cost stamina";
            return;
        }
        auto base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        snprintf(buf, sizeof buf, "SetActionState hooked at +%llX", static_cast<unsigned long long>(found - base));
        g_state_status = buf;
    }

    // ------------------------------------------------------------------ the game's actions
    // bool ForcePlayAction(UDsCharacterActionComponent*, const FDsActionSetTagContainer& {category, action}, int index)
    // The game sheathes a weapon with the action SWAP of the category Default (= out of combat). The one reflected way to
    // play an action, DETUtil:ETPCPlayActionSet, only looks in the category the character is in, and in combat has no such
    // action. So this is the function under it, found by its first bytes.
    using PlayActionFn = bool (*)(UObject*, const FName*, int);
    PlayActionFn g_play_action = nullptr;

    auto find_play_action() -> void
    {
        static const int16_t pat[] = {0x40, 0x53, 0x48, 0x81, 0xEC, 0x60, 0x01, 0x00, 0x00, 0x45, 0x8B, 0xC8, 0x48,
                                      0x8B, 0xD9, 0x4C, 0x8B, 0xC2, 0x48, 0x8D, 0x94, 0x24, 0xC0, 0x00, 0x00, 0x00};
        int count = 0;
        g_play_action = reinterpret_cast<PlayActionFn>(find_pattern(pat, sizeof pat / sizeof pat[0], count));
        if (!g_play_action) log("ForcePlayAction not found (" + std::to_string(count) + " matches): the weapon isn't put away for a climb");
    }

    auto play_action(UObject* ch, const wchar_t* category, const wchar_t* action) -> bool
    {
        UObject* comp = G.ch_action >= 0 ? at<UObject*>(ch, G.ch_action) : nullptr;
        if (!g_play_action || !comp) return false;
        FName tags[2] = {FName(category, FNAME_Add), FName(action, FNAME_Add)};   // FGameplayTag is its name
        return g_play_action(comp, tags, 0);
    }

    auto stamina_left(const Stamina& s) -> double
    {
        if (!s.valid() || !pool_on()) return 1e9;
        return at<float>(s.comp, kStaminaWorking);
    }

    // ------------------------------------------------------------------ climbing
    enum class State
    {
        Idle,
        Climbing,
        Mantling,  // climbing over the top, animated
        Holding    // climbing on holds (HoldClimbing)
    };
    struct Climb
    {
        State state = State::Idle;
        UObject* character{};      // compared only, never dereferenced once the climb is over
        FWeakObjectPtr ref;        // the same one, safe to look up later
        V3 normal;                 // wall normal, smoothed
        double hold = 0;           // s pushed into a wall from the ground
        double regrab = 0;         // s until a wall can be grabbed again
        double orig_radius = 0;    // the capsule radius before the climb shrank it (0: not shrunk)
        UObject* capsule{};
        double jump = 0;           // s left of a climb jump
        V3 jump_dir;
        bool prev_jump = false, prev_drop = false;
        double log_timer = 0;
        double stuck = 0;          // s spent pushing without getting anywhere
        double clear = 0;          // s left of keeping further off the wall, to get past the lip that blocked us
        double progress = 1;       // share of the last second's intended movement that happened
        double want_sum = 0, got_sum = 0;
        double block_z = 2;        // normal z of the last surface that blocked a move (2: none)
        // Mantling: from start up to high, over to above, down to stand, in mantle_time seconds.
        V3 m_start, m_high, m_above, m_stand;
        double m_t = 0, m_time = 0.8;
    } C;

    struct Frame
    {
        UObject* ch{};
        UObject* cmc{};
        UObject* capsule{};
        UObject* pc{};
        double radius{}, half_height{};
        V3 loc;
        double fwd{}, right{};   // stick / WASD, -1..1
        V3 wish;                 // input as a flat world direction (camera relative)
        bool jump{}, drop{};     // pressed this frame (edges)
        Stamina st;
    };


    auto narrow(const std::wstring& w) -> std::string { return std::string(w.begin(), w.end()); }

    auto anim_instance(UObject* ch) -> UObject*
    {
        UObject* mesh = at<UObject*>(ch, G.char_mesh);
        if (!mesh) return nullptr;
        Call c(G.get_anim_instance);
        c.run(mesh);
        return c.p<UObject*>(STR("ReturnValue"));
    }

    // ------------------------------------------------------------------ IK
    // FreeClimb's pak has, per skeleton, /Game/Mods/FreeClimb/<skeleton>/FC_IK: a post-process animation blueprint
    // (runs after the game's own animation) with a Two Bone IK node per hand and foot, effector and joint target in
    // world space, alpha 0. It's set as the PostProcessAnimBlueprint of the character's body mesh asset: the engine
    // then creates it whenever a character with that mesh is spawned. A mesh already in use when we first set it
    // gets it from its next spawn (switching characters), so the mesh asset is also given it the moment it's created
    // (a load after it was unloaded). The mod drives the nodes by writing their structs in the running instance.
    enum Limb { HandL, HandR, FootL, FootR, LimbCount };
    struct LimbNode
    {
        int alpha = -1, effector = -1, joint = -1;
    };
    struct PoseNode   // a bone the hold-based climbing sets: its Modify Bone node's fields
    {
        int alpha = -1, pos = -1, rot = -1;
    };
    struct IKState
    {
        UObject* ch{};
        UObject* cls{};          // FC_IK_C for this character, if the pak has one
        UObject* inst{};         // the running post-process instance we bound
        FWeakObjectPtr ref;      // the same one, safe to look up once the character may be gone
        LimbNode limb[LimbCount];
        PoseNode pose[hold::POSED];
        bool posable = false;    // every bone has its node, and the rest pose was read
        hold::Skeleton rest;
        bool driven = false;     // we wrote a nonzero alpha (so we must zero it again)
        double play_dir = 1;     // which way the climbing loop last played (-1: climbing down)
        double diag = 0;         // -1..1: how much of the climb heads to the character's right (diagonals)
        bool have_rock = false;  // the rock straight behind the capsule this frame (knee clearance)
        V3 rock_pt;
        uint64_t rock_frame = 0;
        bool made = false;       // we tried creating the instance ourselves
        std::wstring skeleton;
        double weight = 0;       // climbing IK blend, 0..1
        V3 target[LimbCount];    // smoothed effector targets
        bool have_target[LimbCount]{};
        int time_var = -1, weight_var = -1;   // the blueprint's ClimbTime / ClimbWeight (it plays the climb itself)
        int side_time_var = -1, side_weight_var = -1, side_dir_var = -1;   // SideTime / SideWeight / SideDir
        bool vars_double = false;
        bool locked[LimbCount]{};   // gripping: the target is pinned in the world
        V3 joint[LimbCount];        // smoothed elbow / knee aim points
        bool have_joint[LimbCount]{};
        V3 lock_pos[LimbCount];
        // the leg rig (full-body IK with one-way knees): its goals, by limb (FootL / FootR), as instance offsets
        // A leg-rig goal: the Goals array's place in the instance, the goal's index and size, and its fields' offsets
        // in the goal. The array's memory is looked up on every use: the game may rebuild it (a teleport did).
        struct RigGoal { int arr = -1, index = -1, size = 0, name = -1, pos = -1, alpha = -1, space = -1; } rig[LimbCount];
        double side_b = 0;          // sideways distance travelled on the wall (cm)
        // procedural gait: each limb's hold on the rock, and the step it's making to the next one
        V3 hold[LimbCount], from[LimbCount];
        double swing[LimbCount]{-1, -1, -1, -1};   // 0..1 while stepping, -1 planted
        double swing_len[LimbCount]{};              // s the current step takes
        bool have_hold[LimbCount]{};
        int last_step = -1;
        V3 vel;                                     // smoothed body velocity along the wall
        V3 gait_prev;
        bool have_gait_prev = false;
        V3 prev_loc;
        bool have_prev = false;
        V3 base[LimbCount];                         // each limb's spot in the animation last frame (world)
        bool have_base[LimbCount]{};
        double loose[LimbCount]{};                  // s since the limb let go (or changed gait)
        bool was_side = false;                      // shimmying last frame
    } K;

    uint64_t g_frame = 0;          // ticks so far
    double g_gait_pose_time = 0;   // s into the climbing animation held as the gait's posture
    double g_push_speed = 0;   // cm the climbing loop's gripping limbs move per animation second (0: unknown)
    double g_side_push[2]{}, g_side_len[2]{};   // the same for the shimmies (left, right), and their lengths in s
    std::mutex g_ik_mutex;
    std::unordered_map<std::wstring, UClass*> g_ik_by_mesh;   // mesh asset name -> FC_IK_C

    auto load_object(const std::wstring& path) -> UObject*
    {
        Call c(G.load_asset);
        new (&c.p<uint8_t>(STR("Asset"))) TSoftObjectPtr<UObject>(FSoftObjectPath(FString(path.c_str())));
        c.run(G.kismet);
        UObject* o = c.p<UObject*>(STR("ReturnValue"));
        if (o) o->SetRootSet();
        return o;
    }

    auto ik_lower(std::wstring s) -> std::wstring
    {
        for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
        return s;
    }

    // FName display strings keep whichever case was registered first: the game has "alpha", not "Alpha".
    auto offset_ci(UStruct* s, const wchar_t* name) -> int
    {
        if (!s) return -1;
        std::wstring want = ik_lower(name);
        for (FProperty* p : s->ForEachPropertyInChain())
            if (ik_lower(p->GetName()) == want) return p->GetOffset_Internal();
        return -1;
    }

    auto ik_bind(UObject* inst) -> int
    {
        int found = 0;
        for (auto& l : K.limb) l = LimbNode{};
        for (auto& g : K.rig) g = IKState::RigGoal{};
        for (auto& n : K.pose) n = PoseNode{};
        for (FProperty* p : inst->GetClassPrivate()->ForEachPropertyInChain())
        {
            auto* sp = CastField<FStructProperty>(p);
            if (sp && sp->GetStruct() && sp->GetStruct()->GetName() == STR("AnimNode_IKRig"))
            {
                // Leg rig: its goals live in the node's Goals array (FIKRigGoal), found by name
                UStruct* st = sp->GetStruct();
                int base = p->GetOffset_Internal();
                FArrayProperty* ap = nullptr;
                for (FProperty* q : st->ForEachPropertyInChain())
                    if (ik_lower(q->GetName()) == STR("goals")) ap = CastField<FArrayProperty>(q);
                auto* inner = ap ? CastField<FStructProperty>(ap->GetInner()) : nullptr;
                if (!inner || !inner->GetStruct()) continue;
                UStruct* gs = inner->GetStruct();
                int on = offset_ci(gs, STR("Name")), opos = offset_ci(gs, STR("Position")),
                    oal = offset_ci(gs, STR("PositionAlpha")), osp = offset_ci(gs, STR("PositionSpace"));
                int size = inner->GetElementSize();
                if (on < 0 || opos < 0 || oal < 0 || osp < 0 || size <= 0) continue;
                int arr = base + ap->GetOffset_Internal();
                uint8_t* data = at<uint8_t*>(inst, arr);
                int32_t num = at<int32_t>(inst, arr + 8);
                for (int g = 0; data && g < num; ++g)
                {
                    uint8_t* goal = data + static_cast<size_t>(g) * size;
                    std::wstring gn = ik_lower(reinterpret_cast<FName*>(goal + on)->ToString());
                    int l = gn == STR("fc_foot_l") ? FootL : gn == STR("fc_foot_r") ? FootR : -1;
                    if (l < 0) continue;
                    K.rig[l] = {arr, g, size, on, opos, oal, osp};
                    *reinterpret_cast<float*>(goal + oal) = 0.f;
                    log("ik: leg rig goal " + narrow(gn) + " bound");
                }
                continue;
            }
            if (sp && sp->GetStruct() && sp->GetStruct()->GetName() == STR("AnimNode_ModifyBone"))
            {
                UStruct* st = sp->GetStruct();
                int base = p->GetOffset_Internal(), ob = offset_ci(st, STR("BoneToModify")), oa = offset_ci(st, STR("Alpha")),
                    ot = offset_ci(st, STR("Translation")), orot = offset_ci(st, STR("Rotation"));
                if (ob < 0 || oa < 0 || ot < 0 || orot < 0) continue;
                std::string bone = narrow(ik_lower(at<FName>(inst, base + ob).ToString()));
                for (int i = 0; i < hold::POSED; ++i)
                    if (hold::boneName(i) == bone) K.pose[i] = {base + oa, base + ot, base + orot}, at<float>(inst, base + oa) = 0.f;
                continue;
            }
            if (!sp || !sp->GetStruct() || sp->GetStruct()->GetName() != STR("AnimNode_TwoBoneIK")) continue;
            UStruct* st = sp->GetStruct();
            int base = p->GetOffset_Internal();
            int bone = offset_ci(st, STR("IKBone"));   // FBoneReference starts with its FName BoneName
            if (bone < 0) continue;
            std::wstring name = ik_lower(at<FName>(inst, base + bone).ToString());
            int i = name == STR("hand_l") ? HandL : name == STR("hand_r") ? HandR : name == STR("foot_l") ? FootL
                  : name == STR("foot_r") ? FootR : -1;
            if (i < 0) continue;
            int oa = offset_ci(st, STR("Alpha")), oe = offset_ci(st, STR("EffectorLocation")),
                oj = offset_ci(st, STR("JointTargetLocation")), oin = offset_ci(st, STR("AlphaInputType")),
                oact = offset_ci(st, STR("ActualAlpha")), osp = offset_ci(st, STR("EffectorLocationSpace"));
            {
                char buf[320];
                V3 e = oe >= 0 ? at<V3>(inst, base + oe) : V3{};
                snprintf(buf, sizeof buf, "ik: node %s at +%X: alpha %.3f (input type %d, actual %.3f), effector %.0f,%.0f,%.0f space %d, link %d",
                         narrow(name).c_str(), base, oa >= 0 ? at<float>(inst, base + oa) : -1.f,
                         oin >= 0 ? at<uint8_t>(inst, base + oin) : -1, oact >= 0 ? at<float>(inst, base + oact) : -1.f,
                         e.x, e.y, e.z, osp >= 0 ? at<uint8_t>(inst, base + osp) : -1, at<int32_t>(inst, base + 0x18));
                log(buf);
            }
            if (oa < 0 || oe < 0 || oj < 0) continue;
            K.limb[i] = {base + oa, base + oe, base + oj};
            at<float>(inst, base + oa) = 0.f;   // start off, whatever the blueprint says
            ++found;
        }
        return found;
    }

    // The character's rest pose, for the hold-based climbing: bones in component space
    auto read_rest(UObject* mesh) -> void
    {
        using namespace hold;
        K.rest = Skeleton{};
        Call n(G.num_bones);
        n.run(mesh);
        int count = n.p<int32_t>(STR("ReturnValue"));
        std::unordered_map<std::wstring, std::pair<V, Quat>> done;
        for (int i = 0; i < count; ++i)
        {
            Call b(G.bone_name);
            b.p<int32_t>(STR("BoneIndex")) = i;
            b.run(mesh);
            FName name = b.p<FName>(STR("ReturnValue"));
            Call pb(G.parent_bone);
            pb.p<FName>(STR("BoneName")) = name;
            pb.run(mesh);
            Call r(G.ref_pose);
            r.p<int32_t>(STR("BoneIndex")) = i;
            r.run(mesh);
            const double* t = &r.p<double>(STR("ReturnValue"));   // relative to the parent: quat xyzw, translation
            Quat q{t[0], t[1], t[2], t[3]};
            V p{t[4], t[5], t[6]};
            auto up = done.find(ik_lower(pb.p<FName>(STR("ReturnValue")).ToString()));
            if (up != done.end()) p = add(up->second.first, turn(up->second.second, p)), q = unit(hold::mul(up->second.second, q));
            std::wstring low = ik_lower(name.ToString());
            done[low] = {p, q};
            std::string s = narrow(low);
            for (int k = 0; k < POSED; ++k)
                if (boneName(k) == s) K.rest.pos[k] = p, K.rest.rot[k] = q, K.rest.has[k] = true;
            for (int e = 0; e < EXTRAS; ++e)
                for (int side = 0; side < 2; ++side)
                    if (extraName(e, side) == s) K.rest.extra[e][side] = p, K.rest.has_extra[e][side] = true;
        }
    }

    auto ik_var(int off, double v) -> void
    {
        if (!K.inst || off < 0) return;
        if (K.vars_double) at<double>(K.inst, off) = v;
        else at<float>(K.inst, off) = static_cast<float>(v);
    }

    auto ik_set(Limb l, double alpha, const V3& effector, const V3& joint) -> void
    {
        const LimbNode& n = K.limb[l];
        if (!K.inst || n.alpha < 0) return;
        at<float>(K.inst, n.alpha) = static_cast<float>(alpha);
        at<V3>(K.inst, n.effector) = effector;
        at<V3>(K.inst, n.joint) = joint;
        if (alpha > 0) K.driven = true;
    }

    // The goal's memory now, or null if the array no longer holds it (by index and name)
    auto rig_goal(Limb l) -> uint8_t*
    {
        const auto& g = K.rig[l];
        if (!K.inst || g.arr < 0) return nullptr;
        uint8_t* data = at<uint8_t*>(K.inst, g.arr);
        int32_t num = at<int32_t>(K.inst, g.arr + 8);
        if (!data || g.index >= num) return nullptr;
        uint8_t* goal = data + static_cast<size_t>(g.index) * g.size;
        std::wstring gn = ik_lower(reinterpret_cast<FName*>(goal + g.name)->ToString());
        if (gn != (l == FootL ? STR("fc_foot_l") : STR("fc_foot_r"))) return nullptr;
        return goal;
    }

    // A foot through the leg rig: world-space goal, alpha. False if there's no rig for it.
    auto rig_set(Limb l, double alpha, const V3& target) -> bool
    {
        const auto& g = K.rig[l];
        if (CFG(LegSolver) == 0) return false;
        uint8_t* goal = rig_goal(l);
        if (!goal) return false;
        goal[g.space] = 2;   // EIKRigGoalSpace::World
        *reinterpret_cast<V3*>(goal + g.pos) = target;
        *reinterpret_cast<float*>(goal + g.alpha) = static_cast<float>(alpha);
        if (alpha > 0) K.driven = true;
        return true;
    }

    auto ik_off() -> void
    {
        if (!K.inst || !K.driven) return;
        ik_var(K.weight_var, 0.0);
        for (auto& n : K.limb)
            if (n.alpha >= 0) at<float>(K.inst, n.alpha) = 0.f;
        for (int l = FootL; l <= FootR; ++l)
            if (uint8_t* goal = rig_goal(static_cast<Limb>(l))) *reinterpret_cast<float*>(goal + K.rig[l].alpha) = 0.f;
        K.driven = false;
    }

    // Once per character: find its FC_IK and put it on the mesh asset. Every frame: find the running instance.
    auto ik_update(Frame& f) -> bool
    {
        if (!G.anim_ok || CFG(IK) == 0 || G.mesh_asset < 0 || G.mesh_pp < 0 || G.comp_pp_inst < 0) return false;
        UObject* comp = at<UObject*>(f.ch, G.char_mesh);
        if (!comp) return false;
        if (K.ch != f.ch)
        {
            K = IKState{};
            K.ch = f.ch;
            g_push_speed = 0;
            UObject* mesh = at<UObject*>(comp, G.mesh_asset);
            int sk_off = mesh ? offset_in(mesh->GetClassPrivate(), STR("Skeleton")) : -1;
            UObject* skeleton = sk_off >= 0 ? at<UObject*>(mesh, sk_off) : nullptr;
            if (!skeleton) return false;
            K.skeleton = skeleton->GetName();
            K.cls = load_object(STR("/Game/Mods/FreeClimb/") + skeleton->GetName() + STR("/FC_IK.FC_IK_C"));
            if (!K.cls)
            {
                log("ik: none for " + narrow(skeleton->GetName()) + " in the mod's pak");
                return false;
            }
            {
                std::lock_guard<std::mutex> lock(g_ik_mutex);
                g_ik_by_mesh[mesh->GetName()] = static_cast<UClass*>(K.cls);
            }
            UClass*& pp = at<UClass*>(mesh, G.mesh_pp);
            if (!pp)
            {
                pp = static_cast<UClass*>(K.cls);
                log("ik: set on " + narrow(mesh->GetName()));
            }
            else if (pp != K.cls)
            {
                log("ik: " + narrow(mesh->GetName()) + " already has a post-process blueprint (" +
                    narrow(pp->GetName()) + "); IK off for this character");
                K.cls = nullptr;
                return false;
            }
        }
        if (!K.cls) return false;
        UObject* inst = at<UObject*>(comp, G.comp_pp_inst);
        if (!inst && !K.made)
        {
            // The character was spawned before its mesh had the blueprint (party members stay spawned), so the
            // engine never made the instance. Make it the way the engine does (outer = the mesh component), then
            // toggle the component's post-process switch: re-enabling it initializes the instance. The game's own
            // animation instance and its linked layers are left alone. Runs at the start of the engine tick, when no
            // animation evaluation is in flight.
            K.made = true;
            FStaticConstructObjectParameters params(static_cast<UClass*>(K.cls), comp);
            inst = UObjectGlobals::StaticConstructObject(params);
            if (inst)
            {
                at<UObject*>(comp, G.comp_pp_inst) = inst;
                for (bool disable : {true, false})
                {
                    Call c(G.set_disable_pp);
                    c.p<bool>(STR("bInDisablePostProcess")) = disable;
                    c.run(comp);
                }
                log("ik: created the instance on the live character");
            }
        }
        if (inst != K.inst)
        {
            K.inst = nullptr;
            K.driven = false;
            if (!inst || inst->GetClassPrivate() != K.cls)
            {
                static UObject* told{};
                if (told != f.ch)
                {
                    told = f.ch;
                    log(inst ? "ik: the character runs another post-process instance (" + narrow(inst->GetClassPrivate()->GetName()) + ")"
                             : "ik: couldn't create the instance");
                }
                return false;
            }
            K.inst = inst;
            K.ref = FWeakObjectPtr(inst);
            int n = ik_bind(inst);
            read_rest(comp);
            K.posable = K.rest.complete();
            for (int i = 0; i < hold::POSED; ++i)
                if (K.pose[i].alpha < 0 && K.rest.has[i]) K.posable = false;
            log(K.posable ? "hold climbing: every bone bound" : "hold climbing: not for this character (bones or nodes missing), using the older climbing");
            K.time_var = K.weight_var = K.side_time_var = K.side_weight_var = K.side_dir_var = -1;
            for (FProperty* p : inst->GetClassPrivate()->ForEachPropertyInChain())
            {
                std::wstring nm = ik_lower(p->GetName());
                if (nm == STR("climbtime")) K.time_var = p->GetOffset_Internal();
                if (nm == STR("climbweight")) K.weight_var = p->GetOffset_Internal();
                if (nm == STR("sidetime")) K.side_time_var = p->GetOffset_Internal();
                if (nm == STR("sideweight")) K.side_weight_var = p->GetOffset_Internal();
                if (nm == STR("sidedir")) K.side_dir_var = p->GetOffset_Internal();
                if (nm == STR("climbtime")) K.vars_double = p->GetClass().GetName() == STR("DoubleProperty");
            }
            ik_var(K.weight_var, 0.0);
            log("ik: running, " + std::to_string(n) + " of 4 limbs bound" +
                (K.time_var >= 0 && K.weight_var >= 0 ? std::string(", plays the climb itself (") + (K.vars_double ? "double" : "float") + ")" : ""));
        }
        return K.inst != nullptr;
    }

    auto ik_tick(Frame& f) -> void
    {
        // IK 0 (F10): switch the post-process layer off entirely; back on re-initializes it
        static bool disabled = false;
        bool want_off = CFG(IK) == 0;
        if (want_off != disabled && G.set_disable_pp.f && G.char_mesh >= 0)
        {
            if (UObject* comp = at<UObject*>(f.ch, G.char_mesh))
            {
                Call c(G.set_disable_pp);
                c.p<bool>(STR("bInDisablePostProcess")) = want_off;
                c.run(comp);
                disabled = want_off;
                log(want_off ? "ik: post-process layer off" : "ik: post-process layer on");
                if (!want_off) K.inst = nullptr;   // rebind (re-initialized)
            }
        }
        if (want_off) return;
        if (!ik_update(f)) return;
        if (CFG(IKTest) != 0)
        {
            Call c(G.actor_forward);
            c.run(f.ch);
            V3 fw = c.p<V3>(STR("ReturnValue"));
            V3 up{0, 0, 1}, right{-fw.y, fw.x, 0};
            ik_set(HandL, 1.0, f.loc + up * 110 + fw * 25 - right * 20, f.loc + up * 40 - right * 80);
            return;
        }
    }

    // ------------------------------------------------------------------ animation
    // The character's parkour climb-up animation, found per character: already loaded (FindAllOf AnimSequence), or
    // loaded through the asset registry from the character's animation folder. Names follow the skeleton:
    // .../Player/DS_Dana/Meshs/ch_dana_mesh_body_Skeleton -> /Game/Art/Animation/Player/DS_Dana/ch_dana_parkour_test_02_ani
    struct Anim
    {
        UObject* ch{};          // the character the asset was looked up for
        UObject* seq{};
        double length = 0;
        double retry = 0;       // s until the next lookup after a failed one
        UObject* climb{};       // FreeClimb's own climbing loop for this character (from the mod's pak), if any
        double climb_len = 0;
        double cycle = 0;       // playback position in the climbing loop
        double side_cycle = 0;  // ... in the shimmy
        double side_w = 0;      // 0: climbing loop, 1: shimmy
        double side_target = 0;
        double side_dir = 1;    // 0: shimmy left, 1: shimmy right
        V3 prev_loc;            // character location last frame (the loop follows the distance actually climbed)
        double body_phase = 0;  // procedural gait: the body's sway, radians
        bool have_prev = false;
        UObject* playing{};     // the sequence the montage plays
        UObject* montage{};     // the dynamic montage currently playing, if ours
        UObject* ai{};          // the anim instance it plays on
        double phase = 0;
        double replay = 0;      // s until the pose may be restarted
    } A;

    auto lower(std::wstring w) -> std::wstring
    {
        for (auto& c : w) c = static_cast<wchar_t>(towlower(c));
        return w;
    }

    auto find_climb_anim(Frame& f, double dt) -> UObject*
    {
        if (!G.anim_ok || CFG(Animate) == 0) return nullptr;
        if (A.ch == f.ch) 
        {
            if (A.seq || (A.retry -= dt) > 0) return A.seq;
        }
        A = Anim{};
        A.ch = f.ch;
        A.retry = 5;
        UObject* mesh = at<UObject*>(f.ch, G.char_mesh);
        if (!mesh) return nullptr;
        int sm_off = offset_in(mesh->GetClassPrivate(), STR("SkeletalMeshAsset"));
        if (sm_off < 0) sm_off = offset_in(mesh->GetClassPrivate(), STR("SkeletalMesh"));
        UObject* skm = sm_off >= 0 ? at<UObject*>(mesh, sm_off) : nullptr;
        int sk_off = skm ? offset_in(skm->GetClassPrivate(), STR("Skeleton")) : -1;
        UObject* skeleton = sk_off >= 0 ? at<UObject*>(skm, sk_off) : nullptr;
        if (!skeleton)
        {
            log("animation: can't read the character's skeleton");
            return nullptr;
        }
        std::wstring sk_name = skeleton->GetName(), sk_path = skeleton->GetPathName();
        // FreeClimb's own climbing loop, retargeted to this skeleton: /Game/Mods/FreeClimb/<skeleton>/FC_ClimbUp
        {
            std::wstring path = STR("/Game/Mods/FreeClimb/") + sk_name + STR("/FC_ClimbUp.FC_ClimbUp");
            Call c(G.load_asset);
            new (&c.p<uint8_t>(STR("Asset"))) TSoftObjectPtr<UObject>(FSoftObjectPath(FString(path.c_str())));
            c.run(G.kismet);
            A.climb = c.p<UObject*>(STR("ReturnValue"));
            if (A.climb)
            {
                // Nothing in the game references it: keep it from being garbage collected while it's not playing
                // (the game's own actions interrupt our montage, and replaying a freed animation crashes).
                A.climb->SetRootSet();
                A.climb_len = at<float>(A.climb, G.seq_length);
                char buf[64];
                snprintf(buf, sizeof buf, " (%.2f s)", A.climb_len);
                log("animation: climbing loop " + narrow(A.climb->GetPathName()) + buf);
            }
            else
                log("animation: no climbing loop for " + narrow(sk_name) + " in the mod's pak; using the parkour pose");
        }
        std::wstring lname = lower(sk_name);
        size_t cut = lname.find(STR("_mesh"));
        if (cut == std::wstring::npos) cut = lname.find(STR("_skeleton"));
        std::wstring prefix = sk_name.substr(0, cut);
        std::wstring want = lower(prefix + STR("_parkour_test_02_ani"));

        std::vector<UObject*> seqs;
        UObjectGlobals::FindAllOf(STR("AnimSequence"), seqs);
        for (UObject* o : seqs)
            if (o && lower(o->GetName()) == want) { A.seq = o; break; }

        if (!A.seq)
        {
            // Not loaded: load it. The folder is the skeleton's character folder (DS_Dana).
            std::wstring folder;
            size_t p = sk_path.find(STR("/Player/"));
            if (p != std::wstring::npos)
            {
                size_t b = p + 8, e = sk_path.find(L'/', b);
                folder = sk_path.substr(b, e == std::wstring::npos ? std::wstring::npos : e - b);
            }
            auto* registry = static_cast<UAssetRegistry*>(UAssetRegistryHelpers::GetAssetRegistry().ObjectPointer);
            std::wstring name = prefix + STR("_parkour_test_02_ani");
            for (const wchar_t* sub : {STR(""), STR("addmotion/")})
            {
                if (!registry || folder.empty()) break;
                std::wstring path = STR("/Game/Art/Animation/Player/") + folder + STR("/") + sub + name + STR(".") + name;
                FAssetData data = registry->GetAssetByObjectPath(FName(path.c_str(), FNAME_Add));
                if (!data.PackageName().GetComparisonIndex()) continue;
                A.seq = UAssetRegistryHelpers::GetAsset(data);
                if (A.seq) break;
            }
        }
        if (A.seq)
        {
            A.seq->SetRootSet();   // loaded by us when the game hadn't: keep it alive the same way
            A.length = at<float>(A.seq, G.seq_length);
            char buf[64];
            snprintf(buf, sizeof buf, " (%.2f s)", A.length);
            log("animation: " + narrow(A.seq->GetPathName()) + buf);
        }
        else
            log("animation: no " + narrow(prefix) + "_parkour_test_02_ani for " + narrow(sk_path) + "; climbing unanimated");
        return A.seq;
    }


    // Debug: write the character's skeleton (bones, parents, reference pose) to Mods/FreeClimb/skeletons/<skeleton>.json,
    // once per skeleton, for building retargeted animations outside the game.
    auto mod_dir() -> std::wstring
    {
        HMODULE self{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&mod_dir), &self);
        wchar_t buf[MAX_PATH]{};
        GetModuleFileNameW(self, buf, MAX_PATH);
        std::wstring p = buf;                       // ...\Mods\FreeClimb\dlls\main.dll
        for (int i = 0; i < 2; ++i) p = p.substr(0, p.find_last_of(L"\\/"));
        return p;
    }

    auto dump_skeleton(UObject* ch) -> void
    {
        static std::vector<UObject*> done;
        if (!G.anim_ok || std::find(done.begin(), done.end(), ch) != done.end()) return;
        done.push_back(ch);
        UObject* mesh = at<UObject*>(ch, G.char_mesh);
        if (!mesh) return;
        int sm_off = offset_in(mesh->GetClassPrivate(), STR("SkeletalMeshAsset"));
        UObject* skm = sm_off >= 0 ? at<UObject*>(mesh, sm_off) : nullptr;
        int sk_off = skm ? offset_in(skm->GetClassPrivate(), STR("Skeleton")) : -1;
        UObject* skeleton = sk_off >= 0 ? at<UObject*>(skm, sk_off) : nullptr;
        if (!skeleton) return;
        std::wstring dir = mod_dir() + L"\\skeletons";
        CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring file = dir + L"\\" + skeleton->GetName() + L".json";
        if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) return;

        Call n(G.num_bones);
        n.run(mesh);
        int count = n.p<int32_t>(STR("ReturnValue"));
        std::string out = "{\n  \"skeleton\": \"" + narrow(skeleton->GetPathName()) + "\",\n  \"mesh\": \"" +
                          narrow(skm->GetPathName()) + "\",\n  \"character\": \"" + narrow(ch->GetClassPrivate()->GetName()) +
                          "\",\n  \"bones\": [\n";
        for (int i = 0; i < count; ++i)
        {
            Call b(G.bone_name);
            b.p<int32_t>(STR("BoneIndex")) = i;
            b.run(mesh);
            FName name = b.p<FName>(STR("ReturnValue"));
            Call pb(G.parent_bone);
            pb.p<FName>(STR("BoneName")) = name;
            pb.run(mesh);
            FName parent = pb.p<FName>(STR("ReturnValue"));
            Call r(G.ref_pose);
            r.p<int32_t>(STR("BoneIndex")) = i;
            r.run(mesh);
            const double* t = &r.p<double>(STR("ReturnValue"));   // FTransform: quat xyzw, translation xyz (+pad), scale xyz
            char buf[512];
            snprintf(buf, sizeof buf,
                     "    {\"name\": \"%s\", \"parent\": \"%s\", \"rot\": [%.9g, %.9g, %.9g, %.9g], \"pos\": [%.9g, %.9g, %.9g], \"scale\": [%.9g, %.9g, %.9g]}%s\n",
                     narrow(name.ToString()).c_str(), narrow(parent.ToString()).c_str(), t[0], t[1], t[2], t[3], t[4], t[5], t[6],
                     t[8], t[9], t[10], i + 1 < count ? "," : "");
            out += buf;
        }
        out += "  ]\n}\n";
        if (FILE* fp = _wfopen(file.c_str(), L"wb"))
        {
            fwrite(out.data(), 1, out.size(), fp);
            fclose(fp);
            log("skeleton written: " + narrow(file) + " (" + std::to_string(count) + " bones)");
        }
    }

    auto anim_play(Frame& f, double from, double rate, double blend_in, UObject* seq_override = nullptr) -> bool
    {
        UObject* seq = seq_override ? seq_override : find_climb_anim(f, 0);
        UObject* ai = seq ? anim_instance(f.ch) : nullptr;
        if (!ai) return false;
        Call c(G.play_slot);
        c.p<UObject*>(STR("Asset")) = seq;
        c.p<FName>(STR("SlotNodeName")) = FName(CFG(AnimSlot) == 1 ? STR("DefaultSlot") : STR("FullBody"), FNAME_Add);
        c.p<float>(STR("BlendInTime")) = static_cast<float>(blend_in);
        c.p<float>(STR("BlendOutTime")) = 0.25f;
        c.p<float>(STR("InPlayRate")) = 1.0f;
        c.p<int32_t>(STR("LoopCount")) = 1;
        c.p<float>(STR("BlendOutTriggerTime")) = -1.0f;
        c.p<float>(STR("InTimeToStartMontageAt")) = static_cast<float>(from);
        c.run(ai);
        A.montage = c.p<UObject*>(STR("ReturnValue"));
        A.ai = ai;
        A.playing = seq;
        if (!A.montage) return false;
        Call r(G.montage_set_rate);
        r.p<UObject*>(STR("Montage")) = A.montage;
        r.p<float>(STR("NewPlayRate")) = static_cast<float>(rate);
        r.run(ai);
        return true;
    }

    auto anim_playing(Frame& f) -> bool
    {
        if (!A.montage || !A.ai || A.ai != anim_instance(f.ch)) return false;
        Call c(G.montage_is_playing);
        c.p<UObject*>(STR("Montage")) = A.montage;
        c.run(A.ai);
        return c.p<bool>(STR("ReturnValue"));
    }

    auto anim_stop(Frame& f, double blend) -> void
    {
        if (anim_playing(f))
        {
            Call c(G.montage_stop);
            c.p<float>(STR("InBlendOutTime")) = static_cast<float>(blend);
            c.p<UObject*>(STR("Montage")) = A.montage;
            c.run(A.ai);
        }
        A.montage = nullptr;
    }

    // On the wall: hold the climb-up animation at PoseTime, rocking around it while moving.
    auto anim_pose(Frame& f, double dt, double moving) -> void
    {
        find_climb_anim(f, dt);
        if (A.climb && A.climb_len > 0 && CFG(Gait) != 0 && K.inst && K.time_var >= 0 && K.weight_var >= 0)
        {
            // Procedural gait: the climbing animation only gives the posture, held on one frame; the hands and
            // feet are placed by ik_climb.
            if (A.montage && A.playing == A.climb) anim_stop(f, 0.2);
            // The torso, hips and head follow the climbing loop, run by the distance climbed (backwards going
            // down) so the body sways and shifts as it goes; the hands and feet stay on the gait's holds.
            V3 n = norm(C.normal);
            V3 d = A.have_prev ? f.loc - A.prev_loc : V3{};
            V3 along = d - n * dot(d, n);
            double dist = len(along);
            if (dist > 60) dist = 0;
            V3 wall_up = norm(V3{0, 0, 1} - n * n.z);
            double sign = dot(along, wall_up) < -0.3 * dist ? -1.0 : 1.0;
            A.prev_loc = f.loc;
            A.have_prev = true;
            // Only a little: the posture frame, drifting a short way either side of it once per stride (a small
            // hip shift and rise as a leg pushes), not the loop's own full, fast sway.
            if (std::hypot(f.fwd, f.right) > 0.1)
                A.body_phase += sign * dist / std::max(10.0, CFG(GaitStride)) * kPi * CFG(GaitBodyRate);
            A.cycle = g_gait_pose_time + std::sin(A.body_phase) * CFG(GaitBodySway);
            A.cycle = std::fmod(A.cycle, A.climb_len);
            if (A.cycle < 0) A.cycle += A.climb_len;
            A.side_w = 0;
            ik_var(K.time_var, A.cycle);
            ik_var(K.side_weight_var, 0.0);
            return;
        }
        if (A.climb && A.climb_len > 0)
        {
            // Run the loop with the movement: forward with climbing up or sideways, backwards climbing down,
            // held where it is when still.
            double dir = std::abs(f.fwd) >= std::abs(f.right) ? f.fwd : std::abs(f.right);
            double advance = dt * dir * CFG(ClimbAnimRate);
            bool shimmies = K.side_time_var >= 0 && K.side_weight_var >= 0 && K.side_dir_var >= 0 && g_side_len[0] > 0 &&
                            g_side_len[1] > 0 && g_side_push[0] > 1 && g_side_push[1] > 1;
            double side_advance = 0;
            if (std::hypot(f.fwd, f.right) < 0.1) advance = 0;   // hanging still: hold the pose (ignore wall-snap jitter)
            else if (g_push_speed > 1)
            {
                // Advance by the distance the body really moved along the wall, at the speed the animation's
                // gripping hands and feet push it: planted limbs then stay put while the body moves past them.
                // Up and down runs the climbing loop; sideways runs the shimmy.
                V3 n = norm(C.normal);
                V3 d = A.have_prev ? f.loc - A.prev_loc : V3{};
                V3 along = d - n * dot(d, n);
                double dist = std::sqrt(dot(along, along));
                if (dist > 60) dist = along.x = along.y = along.z = 0;   // teleport / mantle: not climbing distance
                V3 wall_up = norm(V3{0, 0, 1} - n * n.z);
                {
                    // along the (rolled) body's own up
                    double r = g_roll * kPi / 180.0;
                    wall_up = wall_up * std::cos(r) + norm(cross(n, wall_up)) * std::sin(r);
                }
                double up = dot(along, wall_up);
                if (shimmies)
                {
                    double lat = std::sqrt(std::max(0.0, dist * dist - up * up));
                    advance = up / g_push_speed * CFG(ClimbAnimRate);
                    side_advance = lat / std::max(10.0, CFG(ShimmyStride)) * g_side_len[A.side_dir > 0.5 ? 1 : 0];
                }
                else
                {
                    double sign = up < -0.3 * dist ? -1.0 : 1.0;
                    advance = sign * dist / g_push_speed * CFG(ClimbAnimRate);
                }
            }
            {
                // Roll: the body's up points the way it climbs (down: away from it, the loop runs backwards).
                // Upright when shimmying or still.
                double target = 0;
                if (CFG(DiagRoll) > 0 && std::hypot(f.fwd, f.right) > 0.1 && A.side_target < 0.5)
                {
                    double a = std::atan2(f.right * (f.fwd < 0 ? -1.0 : 1.0), std::abs(f.fwd)) * 180.0 / kPi;
                    target = std::clamp(a, -CFG(DiagRoll), CFG(DiagRoll));
                }
                g_roll += (target - g_roll) * (1.0 - std::exp(-dt * CFG(DiagRollRate)));
            }
            if (shimmies)
            {
                // Which of the two: by how much of the input is sideways, and which way. Kept when still.
                double mag = std::abs(f.fwd) + std::abs(f.right);
                if (mag > 0.1)
                {
                    // One or the other, never a mix: the two gaits put hands and feet in different places, and an
                    // in-between pose stretches the limbs. Diagonals use whichever is closer (with some hysteresis).
                    double want = A.side_w > 0.5 ? 1.0 : 0.0;
                    if (CFG(DiagRoll) > 0)
                    {
                        // Diagonals: the vertical climb, with the whole body rolled toward the way it goes.
                        // Only nearly sideways input shimmies.
                        if (std::abs(f.right) > std::abs(f.fwd) * 2.4) want = 1;
                        else if (std::abs(f.right) < std::abs(f.fwd) * 1.9) want = 0;
                    }
                    else if (std::abs(f.right) > std::abs(f.fwd) * 1.25) want = 1;
                    else if (std::abs(f.fwd) > std::abs(f.right) * 0.8) want = 0;
                    if (want != A.side_target) A.side_target = want;
                    A.side_w += (A.side_target - A.side_w) * (1.0 - std::exp(-dt * 12.0));
                    if (std::abs(f.right) > 0.1)
                        A.side_dir += ((f.right > 0 ? 1.0 : 0.0) - A.side_dir) * (1.0 - std::exp(-dt * 10.0));
                }
                // One loop per ShimmyStride, in step with the hands (ik_climb places them by the same distance,
                // K.side_b): run by its own feet instead, the body cycled about twice for each step of the hands.
                double len = g_side_len[A.side_dir > 0.5 ? 1 : 0], d = A.side_dir > 0.5 ? 1.0 : -1.0;
                double want = d * K.side_b / std::max(10.0, CFG(ShimmyStride)) - CFG(ShimmyPhase);
                double off = want - A.side_cycle / len;
                off -= std::floor(off + 0.5);   // the short way round, -0.5..0.5 of a loop
                // Eased (a change of direction moves the phase), at once while the shimmy isn't showing yet
                A.side_cycle += side_advance + off * len * (A.side_w < 0.05 ? 1.0 : 1.0 - std::exp(-dt * 10.0));
                A.side_cycle = std::fmod(A.side_cycle, len);
                if (A.side_cycle < 0) A.side_cycle += len;
            }
            else
                A.side_w = 0;
            A.prev_loc = f.loc;
            A.have_prev = true;
            A.cycle = std::fmod(A.cycle + advance, A.climb_len);
            if (A.cycle < 0) A.cycle += A.climb_len;
            if (K.inst && K.time_var >= 0 && K.weight_var >= 0)
            {
                // The IK blueprint plays it (blended in by ClimbWeight): nothing in the game can interrupt that.
                if (A.montage && A.playing == A.climb) anim_stop(f, 0.2);
                ik_var(K.time_var, A.cycle);
                ik_var(K.side_time_var, A.side_cycle);
                ik_var(K.side_weight_var, A.side_w * A.side_w * (3 - 2 * A.side_w));
                ik_var(K.side_dir_var, A.side_dir);
                return;
            }
            if (!anim_playing(f) || A.playing != A.climb)
            {
                if ((A.replay -= dt) > 0) return;
                A.replay = 0.5;
                anim_play(f, A.cycle, 0.0, 0.2, A.climb);
                return;
            }
            Call c(G.montage_set_position);
            c.p<UObject*>(STR("Montage")) = A.montage;
            c.p<float>(STR("NewPosition")) = static_cast<float>(A.cycle);
            c.run(A.ai);
            return;
        }
        if (!A.seq || A.length <= 0) return;
        double t = std::clamp(CFG(PoseTime), 0.0, 1.0) * A.length;
        A.phase += dt * moving * CFG(PoseRate) * 2 * kPi;
        t = std::clamp(t + std::sin(A.phase) * CFG(PoseSwing) * A.length, 0.0, A.length - 0.01);
        if (!anim_playing(f))
        {
            if ((A.replay -= dt) > 0) return;
            A.replay = 0.5;
            anim_play(f, t, 0.0, 0.15, A.seq);
            return;
        }
        Call c(G.montage_set_position);
        c.p<UObject*>(STR("Montage")) = A.montage;
        c.p<float>(STR("NewPosition")) = static_cast<float>(t);
        c.run(A.ai);
    }

    auto upright(Frame& f) -> void { g_roll = 0; face(f.ch, -flat(C.normal)); }

    auto set_radius(UObject* capsule, double r) -> void
    {
        Call c(G.set_capsule_radius);
        c.p<float>(STR("Radius")) = static_cast<float>(r);
        c.p<bool>(STR("bUpdateOverlaps")) = false;
        c.run(capsule);
    }

    // Give the capsule its own radius back. Off a wall face, step out first so the wider capsule doesn't start inside
    // the rock; on top of a ledge (mantled) there's room already.
    auto restore_radius(Frame& f, bool step_out) -> void
    {
        if (C.orig_radius <= 0 || !C.capsule) return;
        if (C.capsule == f.capsule)
        {
            if (step_out) move_to(f.ch, f.loc + flat(C.normal) * (C.orig_radius - f.radius + 2), false);
            set_radius(f.capsule, C.orig_radius);
            f.radius = C.orig_radius;
        }
        C.orig_radius = 0;
        C.capsule = nullptr;
    }

    // in hold_mode.h
    auto hold_ready(Frame& f) -> bool;
    auto hold_look(UObject* self, const V3& from, double ms, double radius = 230) -> void;
    auto hold_start(Frame& f, const V3& normal) -> bool;
    auto hold_release(Frame& f, bool falls) -> void;

    auto end_climb(Frame& f, const char* why) -> void
    {
        if (C.state == State::Holding) hold_release(f, at<uint8_t>(f.cmc, G.cmc_mode) == MOVE_Falling);
        restore_radius(f, C.state != State::Mantling);
        upright(f);
        // Stop swapping the states the game sets, and set a normal one.
        R.climb_state = 0;
        if (pool_on() && f.st.valid())
            set_state_now(f.st.comp, f.ch, at<uint8_t>(f.cmc, G.cmc_mode) == MOVE_Falling ? kActionFalling : kActionStand);
        if (C.state != State::Mantling) anim_stop(f, 0.2);
        C.state = State::Idle;
        C.jump = 0;
        C.regrab = CFG(RegrabDelay);
        if (CFG(Debug) != 0) log(std::string("climb ended: ") + why);
    }

    auto let_go(Frame& f, const V3& push, const char* why) -> void
    {
        upright(f);
        set_mode(f.cmc, MOVE_Falling);
        at<V3>(f.cmc, G.cmc_velocity) = push;
        end_climb(f, why);
    }

    double g_max_wall_z = 0.7;   // set each frame: MaxWallNormalZ, or the character's WalkableFloorZ

    // Steeper than this is wall: what the character can't walk on, and also what it can't walk *up*. The game cuts
    // uphill speed on slopes in up to three angle bands (LimitSpeedAngle_N / LimitUpSpeedValue_N); a band whose
    // speed is cut to UphillLimit or less counts as wall from its angle on.
    auto wall_limit(UObject* cmc) -> double
    {
        double z = at<float>(cmc, G.cmc_walkable_z) - 0.01;
        if (G.limit_enable >= 0 && at<bool>(cmc, G.limit_enable))
            for (int i = 0; i < 3; ++i)
            {
                if (G.limit_angle[i] < 0 || G.limit_up[i] < 0) continue;
                double angle = at<float>(cmc, G.limit_angle[i]), up = at<float>(cmc, G.limit_up[i]);
                if (angle > 5 && angle < 89 && up <= CFG(UphillLimit)) z = std::max(z, std::cos(angle * kPi / 180.0) - 0.01);
            }
        return z;
    }

    auto wall_ok(const Hit& h) -> bool
    {
        return h.hit && h.normal.z < g_max_wall_z && h.normal.z >= CFG(MinWallNormalZ);
    }
    // Ground to stand on: a little flatter than the game's own walkable limit, so the game agrees it's floor
    // (right at the limit it still counts it as too steep, and the character slides off). Surfaces between this and
    // the wall limit are climbed.
    auto floor_ok(const Hit& h) -> bool { return h.hit && h.normal.z >= g_max_wall_z + 0.04; }

    // Pushing a crate, carrying something, escorting: the game's own interactions (the anim instance's ActionState,
    // DENM_ActionState 12 to 17). Pushing a crate is walking into it, which is also how a wall is grabbed.
    auto interacting(UObject* ch) -> int
    {
        static UClass* cls{};
        static int off = -1;
        UObject* a = anim_instance(ch);
        if (!a) return 0;
        if (a->GetClassPrivate() != cls) cls = a->GetClassPrivate(), off = offset_in(cls, STR("ActionState"));
        if (off < 0) return 0;
        const uint8_t v = at<uint8_t>(a, off);
        return v >= 12 && v <= 17 ? v : 0;
    }

    auto try_attach(Frame& f, double dt) -> void
    {
        uint8_t mode = at<uint8_t>(f.cmc, G.cmc_mode);
        uint8_t custom = at<uint8_t>(f.cmc, G.cmc_custom);
        bool airborne = mode == MOVE_Falling || (mode == MOVE_Custom && custom == kCustomLaunch);
        if (C.regrab > 0 || (mode != MOVE_Walking && !airborne) || len(f.wish) < 0.3)
        {
            C.hold = 0;
            return;
        }
        double reach = f.radius + CFG(ReachDistance);
        Hit h;
        // (Debug: why a wall that is pushed into isn't taken, twice a second at most)
        static double said = 0;
        said += dt;
        // what is there at three heights: as the climbing sees it, and as the game's simple shapes have it
        auto around = [&] {
            std::string more;
            for (double z : {f.half_height * 0.9, f.half_height * 0.3, -(f.half_height - f.radius)})
            {
                const V3 a = f.loc + kUp * z, to = a + f.wish * 250;
                const Hit s = see(f.ch, a, to), t = trace(f.ch, a, to);
                char c[160];
                std::snprintf(c, sizeof c, "at %+.0f seen %.0f cm nz %.2f, simple %.0f cm nz %.2f; ", z, s.hit ? len(s.point - a) : -1.0, s.normal.z, t.hit ? len(t.point - a) : -1.0, t.normal.z);
                more += c;
            }
            return more;
        };
        auto no = [&](const char* what, const Hit& x) {
            if (CFG(Debug) == 0 || said < 0.5) return;
            said = 0;
            char b[256];
            std::snprintf(b, sizeof b, "no grab (%s): %s, normal %.2f,%.2f,%.2f, %.0f cm off, pushing into it %.2f; reach %.0f, mode %u/%u", what,
                          x.hit ? "hit" : "nothing there", x.normal.x, x.normal.y, x.normal.z, x.hit ? len(x.point - f.loc) : 0.0,
                          x.hit ? dot(f.wish, -flat(x.normal)) : 0.0, reach, mode, custom);
            log(b);
            log("no grab: " + around());
        };
        g_last_wish = f.wish;
        const int busy = interacting(f.ch);
        if (busy && CFG(GrabWhileBusy) == 0)
        {
            if (CFG(Debug) != 0 && said >= 0.5) said = 0, log("no grab: the game's own interaction is on (pushing, carrying or escorting), state " + std::to_string(busy));
            C.hold = 0;
            return;
        }
        // Standing on a slope too steep to walk up, and pushing uphill: climb the slope itself.
        Hit under = mode == MOVE_Walking ? see(f.ch, f.loc, f.loc - kUp * (f.half_height + 30)) : Hit{};
        if (wall_ok(under) && dot(f.wish, -flat(under.normal)) >= 0.6)
        {
            h = see(f.ch, f.loc, f.loc - under.normal * (f.radius + f.half_height));
            if (!wall_ok(h)) h = Hit{};
        }
        if (!h.hit)
        {
            double at_z = f.half_height * 0.3;
            V3 chest = f.loc + kUp * at_z;
            Hit w = see(f.ch, chest, chest + f.wish * reach);
            if (!wall_ok(w) || dot(f.wish, -flat(w.normal)) < 0.6)
            {
                // A wall that leans back is out of reach at the chest while the feet are against it (60 degrees: 82 cm
                // away there). So also from where the capsule touches it, at the middle of its round bottom.
                at_z = -(f.half_height - f.radius);
                V3 low = f.loc + kUp * at_z;
                if (Hit l = see(f.ch, low, low + f.wish * reach); wall_ok(l) && dot(f.wish, -flat(l.normal)) >= 0.6) w = l;
            }
            if (!wall_ok(w) || dot(f.wish, -flat(w.normal)) < 0.6)
            {
                // And an overhang is nearest at the head: jumped at, the head meets it while the chest is still out of
                // reach (135 degrees: 70 cm further there), and the character bounced off. Only rock that leans over.
                at_z = f.half_height * 0.9;
                V3 high = f.loc + kUp * at_z;
                if (Hit t = see(f.ch, high, high + f.wish * reach); wall_ok(t) && t.normal.z < -0.2 && dot(f.wish, -flat(t.normal)) >= 0.6) w = t;
            }
            if (!wall_ok(w) || dot(f.wish, -flat(w.normal)) < 0.6)
            {
                no("at the chest", w);
                C.hold = 0;
                return;
            }
            // Tall enough: a wall at head height too. Lower things are the game's to vault or step over.
            // A slope leans back as it rises: at head height it's further away, by rise * nz / sqrt(1 - nz^2).
            double rise = f.half_height * 0.9 - at_z, nz = std::clamp(w.normal.z, 0.0, 0.95);
            double lean = std::min(250.0, rise * nz / std::sqrt(1 - nz * nz));
            V3 head = f.loc + kUp * (f.half_height * 0.9);
            if (Hit top = see(f.ch, head, head - flat(w.normal) * (reach + lean + 10)); !wall_ok(top))
            {
                no("at the head", top);
                C.hold = 0;
                return;
            }
            // The climb follows the wall from the capsule centre along its normal: it must be there too, or the
            // climb would end on the next frame (a ledge's top edge, a thin post).
            h = see(f.ch, f.loc, f.loc - w.normal * (f.radius + f.half_height));
            if (!wall_ok(h))
            {
                no("along the wall's normal", h);
                C.hold = 0;
                return;
            }
        }
        if (stamina_left(f.st) < CFG(StaminaToStart)) return;
        bool holds = hold_ready(f);
        if (holds) hold_look(f.ch, f.loc, 2.5);   // the rock, before it's needed
        if (!airborne)
        {
            C.hold += dt;
            if (C.hold < CFG(AttachDelay)) return;
        }
        C.hold = 0;
        if (holds)
        {
            if (!hold_start(f, h.normal))
            {
                no("no place for the hands and feet", h);
                return;
            }
            C.state = State::Holding;
            C.character = f.ch, C.ref = FWeakObjectPtr(f.ch);
            C.normal = norm(h.normal);
            C.jump = C.clear = 0;
            C.prev_jump = C.prev_drop = true;
            set_mode(f.cmc, MOVE_None);
            at<V3>(f.cmc, G.cmc_velocity) = V3{};
            set_climb_state(f.st, f.ch, kActionClimbStand);
            g_roll = 0;
            if (CFG(Debug) != 0) log(airborne ? "grabbed a wall in the air" : "started climbing from the ground");
            if (CFG(Debug) != 0 && busy)
            {
                char b[200];
                std::snprintf(b, sizeof b, "grabbed during the game's interaction %d: the wall %.0f cm off, normal %.2f,%.2f,%.2f; ", busy, len(h.point - f.loc), h.normal.x, h.normal.y, h.normal.z);
                log(b + around());
            }
            return;
        }
        C.state = State::Climbing;
        C.character = f.ch, C.ref = FWeakObjectPtr(f.ch);
        C.normal = norm(h.normal);
        if (CFG(ClimbRadius) > 0 && CFG(ClimbRadius) < f.radius && G.set_capsule_radius.f)
        {
            C.orig_radius = f.radius;
            C.capsule = f.capsule;
            set_radius(f.capsule, CFG(ClimbRadius));
            f.radius = CFG(ClimbRadius);
        }
        C.jump = C.clear = 0;
        C.prev_jump = C.prev_drop = true;   // the key that made the jump into the wall doesn't count
        set_mode(f.cmc, MOVE_None);
        at<V3>(f.cmc, G.cmc_velocity) = V3{};
        set_climb_state(f.st, f.ch, kActionClimbStand);
        g_roll = 0;
        face(f.ch, CFG(TiltToWall) != 0 ? -C.normal : -flat(C.normal));
        if (CFG(Debug) != 0) log(airborne ? "grabbed a wall in the air" : "started climbing from the ground");
    }

    // Climb over the top: only onto ground the character can stand on. Look down from above and beyond the wall
    // (near, middle, far) for walkable ground; go up, over and down onto it, and stand. None: keep climbing
    // (a steep top is just more wall), and the caller decides.
    auto mantle(Frame& f) -> bool
    {
        V3 over = flat(-C.normal);
        if (len(over) < 0.2) over = flat(f.wish);
        if (len(over) < 0.2) return false;
        over = norm(over);
        double rise = f.half_height * 2 + 30;
        auto reached = [&](const V3& p) { return len(location(f.ch) - p) < 5; };
        for (double d : {f.radius * 2 + 20, f.radius * 2 + 55, f.radius * 2 + 95})
        {
            V3 top = f.loc + kUp * rise + over * d;
            Hit down = trace(f.ch, top, top - kUp * (rise + f.half_height * 2));
            if (!floor_ok(down)) continue;
            V3 stand = down.point + kUp * (f.half_height + 3);
            if (stand.z < f.loc.z - f.half_height) continue;   // lower than us: not the top of this wall
            // Room to stand: walkable ground at about the same height all around the spot, not the tip of a rock.
            bool room = true;
            V3 side = norm(cross(over, kUp));
            for (V3 o : {over * f.radius, over * -f.radius, side * f.radius, side * -f.radius})
            {
                V3 t = top + o;
                Hit d2 = trace(f.ch, t, t - kUp * (rise + f.half_height * 2));
                if (!floor_ok(d2) || std::abs(d2.point.z - down.point.z) > 25) room = false;
            }
            if (!room) continue;
            upright(f);
            V3 high{f.loc.x, f.loc.y, std::max(stand.z, f.loc.z) + 15};
            V3 above{stand.x, stand.y, high.z};
            move_to(f.ch, high);
            if (reached(high))
            {
                move_to(f.ch, above);
                if (reached(above))
                {
                    move_to(f.ch, stand);
                    if (reached(stand) && CFG(Animate) != 0 && CFG(MantleTime) > 0.05 && find_climb_anim(f, 0))
                    {
                        // The path is clear: go back and travel it over MantleTime, playing the climb-up.
                        C.m_start = f.loc, C.m_high = high, C.m_above = above, C.m_stand = stand;
                        C.m_t = 0;
                        C.m_time = CFG(MantleTime);
                        move_to(f.ch, f.loc, false);
                        double from = std::clamp(CFG(MantleStart), 0.0, 0.9) * A.length;
                        anim_play(f, from, (A.length - from) / C.m_time, 0.1, A.seq);
                        C.state = State::Mantling;
                        set_climb_state(f.st, f.ch, kActionClimbStand);
                        if (CFG(Debug) != 0) log("climbing over the top");
                        return true;
                    }
                    set_mode(f.cmc, MOVE_Walking);
                    at<V3>(f.cmc, G.cmc_velocity) = V3{};
                    end_climb(f, "climbed over the top");
                    C.regrab = 0;   // if the ground gives way after all, the wall can be grabbed again at once
                    return true;
                }
            }
            move_to(f.ch, f.loc, false);   // no room that way: back where we were
            face(f.ch, CFG(TiltToWall) != 0 ? -C.normal : -flat(C.normal), g_roll);
        }
        return false;
    }

    auto mantle_tick(Frame& f, double dt) -> void
    {
        C.m_t += dt / C.m_time;
        double t = std::min(C.m_t, 1.0);
        auto lerp = [](const V3& a, const V3& b, double k) { return a + (b - a) * std::clamp(k, 0.0, 1.0); };
        // Up (55%), over (30%), down onto the ground (15%), eased within each part.
        auto ease = [](double k) { return k * k * (3 - 2 * k); };
        V3 p = t < 0.55 ? lerp(C.m_start, C.m_high, ease(t / 0.55))
             : t < 0.85 ? lerp(C.m_high, C.m_above, ease((t - 0.55) / 0.30))
                        : lerp(C.m_above, C.m_stand, ease((t - 0.85) / 0.15));
        move_to(f.ch, p, false);
        if (t >= 1)
        {
            set_mode(f.cmc, MOVE_Walking);
            at<V3>(f.cmc, G.cmc_velocity) = V3{};
            end_climb(f, "climbed over the top");
            A.montage = nullptr;   // the climb-up finishes and blends out by itself
            C.regrab = 0;
        }
    }

    // cm/s up the wall: the character's own climbing animation at ClimbTempo, so it plays at the same pace for
    // short and tall characters
    auto climb_speed() -> double
    {
        return CFG(ClimbTempo) > 0 && g_push_speed > 1 ? CFG(ClimbTempo) * g_push_speed : CFG(ClimbSpeed);
    }

    auto climb_tick(Frame& f, double dt) -> void
    {
        if (at<uint8_t>(f.cmc, G.cmc_mode) != MOVE_None)
        {
            end_climb(f, "the game changed the movement mode");
            return;
        }
        if (stamina_left(f.st) <= 0)
        {
            let_go(f, C.normal * 120, "out of stamina");
            return;
        }
        if (f.drop)
        {
            let_go(f, C.normal * 150, "let go");
            return;
        }

        V3 wall_up = norm(kUp - C.normal * C.normal.z);
        V3 wall_right = norm(cross(C.normal, wall_up));
        if (f.jump)
        {
            if (f.fwd < -0.5)
            {
                let_go(f, C.normal * 450 + kUp * 380, "jumped off");
                return;
            }
            if (stamina_left(f.st) >= CFG(StaminaJump) * 0.5)
            {
                C.jump = CFG(ClimbJumpTime);
                C.jump_dir = norm(wall_up * std::max(f.fwd, 0.6) + wall_right * f.right);
                set_climb_state(f.st, f.ch, kActionClimbJump);   // the game charges it once
            }
        }

        // Follow the wall: re-trace it from the capsule centre along its normal.
        double probe = f.radius + CFG(ReachDistance);
        Hit h = trace(f.ch, f.loc, f.loc - C.normal * probe);
        if (!h.hit)
        {
            // The surface bent away (an outside edge or corner). From where the wall would have been, look back
            // the way we came: a climbable surface there is the new wall; floor there means we're over the top.
            V3 travel = wall_up * f.fwd + wall_right * f.right;
            V3 back = len(travel) > 0.1 ? -norm(travel) : -wall_up;
            V3 beyond = f.loc - C.normal * probe;
            Hit wrap = trace(f.ch, beyond, beyond + back * (f.half_height + f.radius));
            if (wall_ok(wrap))
            {
                C.normal = norm(wrap.normal);
                face(f.ch, CFG(TiltToWall) != 0 ? -C.normal : -flat(C.normal), g_roll);
                return;   // follow it from next frame
            }
            if (!floor_ok(wrap) || !mantle(f)) let_go(f, C.normal * 80, "no wall");
            return;
        }
        if (floor_ok(h))
        {
            // Ground under the centre: the slope flattened out (the wall around us is walkable too), or a ledge in
            // the wall while climbing up. Get onto it the way climbing over the top does, only where there's room
            // to stand; otherwise carry on climbing.
            if ((C.normal.z >= g_max_wall_z || f.fwd > 0.3) && mantle(f)) return;
        }
        if (h.normal.z < CFG(MinWallNormalZ))
        {
            let_go(f, C.normal * 80, "overhang");
            return;
        }
        // The wall's direction: the centre trace plus four around it (above / below / left / right on the
        // wall), averaged, so a crease between two slopes gives one direction instead of flipping between them.
        // The sample in the direction of travel counts double and the ones behind half: climbing into a new
        // face, the body turns towards it instead of staying halfway between the two.
        V3 sampled = h.normal;
        {
            V3 travel = wall_up * f.fwd + wall_right * f.right;
            bool moving_now = len(travel) > 0.1;
            if (moving_now) travel = norm(travel);
            double up_off = (CFG(TiltToWall) != 0 ? f.half_height : f.radius) * 0.7, side_off = f.radius * 0.8;
            V3 offs[4] = {wall_up * up_off, wall_up * -up_off, wall_right * side_off, wall_right * -side_off};
            for (auto& o : offs)
            {
                Hit sh = trace(f.ch, f.loc + o, f.loc + o - C.normal * (probe + 20));
                if (!sh.hit || sh.normal.z < CFG(MinWallNormalZ)) continue;
                double along = moving_now ? dot(norm(o), travel) : 0;
                double w = along > 0.5 ? 2.0 : along < -0.5 ? 0.5 : 1.0;
                sampled = sampled + norm(sh.normal) * w;
            }
            sampled = norm(sampled);
        }
        // (slowly while getting past a lip: the face that blocked us stays the wall until we're over it)
        double k = std::min(1.0, dt * (C.clear > 0 ? 3.0 : 12.0));
        C.normal = norm(C.normal * (1 - k) + sampled * k);

        // Sideways is a hand-over-hand shimmy: slower than climbing up.
        double speed = climb_speed();
        V3 move = wall_up * f.fwd + wall_right * (f.right * std::min(1.0, CFG(ClimbSideSpeed) / std::max(1.0, speed)));
        if (len(move) > 1) move = norm(move);
        if (C.jump > 0)
        {
            C.jump -= dt;
            move = C.jump_dir;
            speed = CFG(ClimbJumpSpeed);
        }

        // Inside corners (a wall turning into an overhang above you, or around a corner): a climbable surface
        // straight ahead in the direction of travel takes over the wall normal quickly.
        // Walkable ground straight ahead (a steep face running into a gentler slope): step onto it.
        if (len(move) > 0.1)
        {
            double extent = CFG(TiltToWall) != 0 ? f.half_height : f.radius;
            Hit ahead = trace(f.ch, f.loc, f.loc + norm(move) * (extent + 40));
            if (wall_ok(ahead) && dot(ahead.normal, C.normal) < 0.95)
            {
                double ka = std::min(1.0, dt * (ahead.distance < extent + 10 ? 20.0 : 8.0));
                C.normal = norm(C.normal * (1 - ka) + ahead.normal * ka);
            }
            else if (floor_ok(ahead) && ahead.distance < extent + 15 && dot(move, kUp) > 0 && mantle(f))
                return;
        }

        // Climbing down onto floor: stand up.
        if (dot(move, kUp) < -0.2)
        {
            Hit floor = trace(f.ch, f.loc, f.loc - kUp * (f.half_height + 12));
            if (floor_ok(floor))
            {
                upright(f);
                set_mode(f.cmc, MOVE_Walking);
                end_climb(f, "reached the floor");
                return;
            }
        }

        // Past a lip: stay as far out as easing off put us. Pulled back in at once, a slow climb never cleared it.
        C.clear = std::max(0.0, C.clear - dt);
        double gap = (h.distance - f.radius - CFG(WallGap) - (C.clear > 0 ? 8.0 : 0.0));
        V3 step = move * (speed * dt);
        V3 target = f.loc + step - C.normal * std::clamp(gap, -20.0, 20.0);
        SlideResult sr = slide(f.ch, target - f.loc);
        bool moving = len(move) > 0.1;

        // Getting nowhere (pinned in a crease where two slopes meet): what blocks us decides.
        if (moving)
        {
            V3 now = location(f.ch);
            double want = len(step), got = std::max(0.0, dot(now - f.loc, norm(move)));
            C.want_sum += want, C.got_sum += got;
            if (sr.blocked) C.block_z = sr.normal.z;
            if (got < want * 0.25)
                C.stuck += dt;
            else
                C.stuck = std::max(0.0, C.stuck - dt);
            if (C.stuck > 0.1 && sr.blocked)
            {
                Hit block{true, now, sr.normal, 0};
                if (floor_ok(block) && dot(move, kUp) > 0 && mantle(f)) return;   // walkable ground in the way
                if (wall_ok(block) && dot(sr.normal, C.normal) < 0.97)
                {
                    // The blocking face is the wall now. Back out of the crease (between the two faces) so the
                    // body has room to turn to it.
                    V3 out = norm(C.normal + sr.normal);
                    C.normal = sr.normal;
                    slide(f.ch, out * 8);
                }
                else
                    slide(f.ch, C.normal * 6 + move * 4);                  // ease off the wall and over the lip
                C.stuck = 0;
                C.clear = 0.35;
            }
        }
        else
            C.stuck = 0;
        face(f.ch, CFG(TiltToWall) != 0 ? -C.normal : -flat(C.normal), g_roll);

        if (C.jump <= 0) set_climb_state(f.st, f.ch, moving ? kActionClimb : kActionClimbStand);
    }

    auto read_input(Frame& f, double dt) -> void
    {
        double fwd = (key_held(f.pc, kW, 'W', dt) ? 1 : 0) - (key_held(f.pc, kS, 'S', dt) ? 1 : 0) + key_axis(f.pc, kPadY);
        double right = (key_held(f.pc, kD, 'D', dt) ? 1 : 0) - (key_held(f.pc, kA, 'A', dt) ? 1 : 0) + key_axis(f.pc, kPadX);
        f.fwd = std::clamp(std::abs(fwd) < 0.2 ? 0.0 : fwd, -1.0, 1.0);
        f.right = std::clamp(std::abs(right) < 0.2 ? 0.0 : right, -1.0, 1.0);

        Call c(G.control_rotation);
        c.run(f.pc);
        double yaw = c.p<Rot>(STR("ReturnValue")).yaw * kPi / 180.0;
        V3 cam_fwd{std::cos(yaw), std::sin(yaw), 0};
        V3 cam_right{-std::sin(yaw), std::cos(yaw), 0};
        f.wish = cam_fwd * f.fwd + cam_right * f.right;
        if (len(f.wish) > 1) f.wish = norm(f.wish);

        bool jump = key_held(f.pc, kSpace, VK_SPACE, dt) || key_down(f.pc, kPadA);
        bool drop = key_held(f.pc, kX, 'X', dt) || key_down(f.pc, kPadB);
        f.jump = jump && !C.prev_jump;
        f.drop = drop && !C.prev_drop;
        C.prev_jump = jump;
        C.prev_drop = drop;
    }

    // ------------------------------------------------------------------ climbing IK
    // Each climbing animation ships with its limb paths (tools/anim/retarget_blender.py writes them per skeleton):
    // where the hands, feet, elbows and knees are in component space at every frame. At the loop's current time the
    // mod puts each hand and foot's animated spot in the world, traces along the wall normal for the rock near it,
    // and sets that as the IK target (elbows and knees aimed out from the wall). With no rock in reach the limb
    // keeps its animated spot.
    constexpr int kLimbCols = 10;
    struct LimbTable
    {
        double fps = 0;
        int frames = 0;
        std::vector<V3> rows;   // frames x kLimbCols: hand_l hand_r foot_l foot_r lowerarm_l lowerarm_r calf_l calf_r
                                //                  thigh_l thigh_r
        double leg = 0;         // cm hip to foot with the leg straight (thigh + shin), the shorter leg
        std::vector<uint8_t> contact;   // frames x 4: the limb is gripping (moving against the direction of travel)
        double push = 0;        // cm/s the gripping limbs move (= how fast the body travels at playback rate 1)
        double length = 0;      // s
        double pose_time = 0;   // s: the frame held as the procedural gait's posture (hands level, feet level)
        bool loaded = false;
    };
    std::unordered_map<std::wstring, LimbTable> g_limb_tables;

    // travel: the direction the animation carries the body, in its component space (the climb: +Z; the shimmies:
    // the mesh's right is -X)
    auto limb_table(const std::wstring& skeleton, const wchar_t* anim = L"FC_ClimbUp", V3 travel = V3{0, 0, 1}) -> LimbTable*
    {
        LimbTable& t = g_limb_tables[skeleton + L"/" + anim];
        if (t.loaded) return t.frames > 0 ? &t : nullptr;
        t.loaded = true;
        std::wstring path = mod_dir() + L"\\limbs\\" + skeleton + L"\\" + anim + L".txt";
        FILE* fh = _wfopen(path.c_str(), L"r");
        if (!fh)
        {
            log("ik: no limb paths for " + narrow(skeleton) + " (" + narrow(path) + ")");
            return nullptr;
        }
        int frames = 0;
        if (fscanf(fh, "%lf %d", &t.fps, &frames) == 2 && frames > 1 && t.fps > 0)
        {
            int c;
            while ((c = fgetc(fh)) != '\n' && c != EOF) {}
            t.rows.resize(static_cast<size_t>(frames) * kLimbCols);
            int n = 0;
            for (auto& v : t.rows)
                n += fscanf(fh, "%lf %lf %lf", &v.x, &v.y, &v.z) == 3;
            if (n == frames * kLimbCols) t.frames = frames;
        }
        fclose(fh);
        if (t.frames)
        {
            std::vector<double> down;
            std::vector<double> vz(static_cast<size_t>(t.frames) * 4);
            for (int fr = 0; fr < t.frames; ++fr)
                for (int l = 0; l < 4; ++l)
                {
                    int a = std::min(fr, t.frames - 2);
                    double v = dot(t.rows[(a + 1) * kLimbCols + l] - t.rows[a * kLimbCols + l], travel) * t.fps;
                    vz[fr * 4 + l] = v;
                    if (v < 0) down.push_back(-v);
                }
            if (!down.empty())
            {
                std::nth_element(down.begin(), down.begin() + down.size() / 2, down.end());
                t.push = down[down.size() / 2];
            }
            t.contact.resize(vz.size());
            for (size_t i = 0; i < vz.size(); ++i) t.contact[i] = vz[i] < -0.25 * t.push;
            t.length = (t.frames - 1) / t.fps;
            double best = 1e18;
            for (int fr = 0; fr < t.frames; ++fr)
            {
                const V3* r = &t.rows[static_cast<size_t>(fr) * kLimbCols];
                // hands and feet at even heights, and the hips close to the wall (y is toward it): a braced loop
                // leans far back at times, which makes a stiff, straight-armed hang
                double lean = (r[0].y + r[1].y) * 0.5 - (r[8].y + r[9].y) * 0.5;
                double e = (std::abs(r[0].z - r[1].z) + std::abs(r[2].z - r[3].z)) * 0.3 + lean * 2.0;
                if (e < best) { best = e; t.pose_time = fr / t.fps; }
            }
            t.leg = 1e9;
            for (int side = 0; side < 2; ++side)
            {
                const V3& foot = t.rows[2 + side];
                const V3& knee = t.rows[6 + side];
                const V3& hip = t.rows[8 + side];
                t.leg = std::min(t.leg, len(knee - hip) + len(foot - knee));
            }
        }
        log("ik: limb paths for " + narrow(skeleton) + " " + narrow(anim) + (t.frames ? ": " + std::to_string(t.frames) + " frames, push " +
                                                     std::to_string(static_cast<int>(t.push)) + " cm/s" : ": unreadable"));
        return t.frames > 0 ? &t : nullptr;
    }

    struct XForm
    {
        double qx, qy, qz, qw, tx, ty, tz, pad0, sx, sy, sz, pad1;
        auto apply(const V3& v) const -> V3
        {
            V3 p{v.x * sx, v.y * sy, v.z * sz}, q{qx, qy, qz};
            V3 t = cross(q, p) * 2.0;
            V3 r = p + t * qw + cross(q, t);
            return {r.x + tx, r.y + ty, r.z + tz};
        }
    };

    auto ik_climb(Frame& f, double dt) -> void
    {
        if (!K.inst || CFG(IK) == 0 || CFG(IKTest) != 0) return;
        LimbTable* table = limb_table(K.skeleton);
        g_push_speed = table ? table->push : 0;
        if (table) g_gait_pose_time = CFG(GaitPoseTime) >= 0 ? std::min(CFG(GaitPoseTime), table->length) : table->pose_time;
        LimbTable* shim[2] = {limb_table(K.skeleton, L"FC_ShimmyL", V3{1, 0, 0}), limb_table(K.skeleton, L"FC_ShimmyR", V3{-1, 0, 0})};
        for (int i = 0; i < 2; ++i)
        {
            g_side_push[i] = shim[i] ? shim[i]->push : 0;
            g_side_len[i] = shim[i] ? shim[i]->length : 0;
        }
        bool sides = shim[0] && shim[1] && K.side_weight_var >= 0;
        bool own_anim = K.time_var >= 0 && K.weight_var >= 0;
        bool active = C.state == State::Climbing && table && A.climb && A.climb_len > 0 && (own_anim || A.playing == A.climb);
        K.weight = std::clamp(K.weight + (active ? 4.0 : -6.0) * dt, 0.0, 1.0);
        ik_var(K.weight_var, K.weight * K.weight * (3 - 2 * K.weight));
        if (K.weight <= 0)
        {
            ik_off();
            for (auto& h : K.have_target) h = false;
            for (auto& l : K.locked) l = false;
            for (auto& j : K.have_joint) j = false;
            K.have_prev = false;
            for (auto& h : K.have_hold) h = false;
            for (auto& b : K.have_base) b = false;
            for (auto& w : K.swing) w = -1;
            K.last_step = -1;
            K.vel = V3{};
            K.have_gait_prev = false;
            return;
        }
        if (active)
        {
            UObject* comp = at<UObject*>(f.ch, G.char_mesh);
            Call c(G.comp_to_world);
            c.run(comp);
            XForm xf = c.p<XForm>(STR("ReturnValue"));
            // A limb's spot (component space) and grip at time t of a table
            struct Sample
            {
                const LimbTable* t;
                int i0, i1;
                double k;
                auto at(int limb) const -> V3
                {
                    const V3& a = t->rows[i0 * kLimbCols + limb];
                    const V3& b = t->rows[i1 * kLimbCols + limb];
                    return a + (b - a) * k;
                }
                auto grip(int limb) const -> bool { return t->contact[(k < 0.5 ? i0 : i1) * 4 + limb] != 0; }
            };
            auto sample = [](const LimbTable* t, double time) {
                double ft = std::fmod(std::max(0.0, time) / std::max(t->length, 1e-3), 1.0) * (t->frames - 1);
                int i0 = std::clamp(static_cast<int>(ft), 0, t->frames - 1);
                return Sample{t, i0, std::min(i0 + 1, t->frames - 1), ft - i0};
            };
            Sample up = sample(table, A.cycle);
            // The feet run FootLead seconds ahead of the arms (in the way the loop plays): a foot steps up first,
            // then its leg straightens while the opposite hand reaches (the animation steps and reaches at once).
            if (std::abs(f.fwd) > 0.1) K.play_dir = f.fwd < 0 ? -1.0 : 1.0;   // down plays the loop backwards
            double lead_t = A.cycle + CFG(FootLead) * K.play_dir;
            lead_t = std::fmod(lead_t, std::max(table->length, 1e-3));
            if (lead_t < 0) lead_t += table->length;
            Sample upf = sample(table, lead_t);
            double sw = sides ? A.side_w * A.side_w * (3 - 2 * A.side_w) : 0.0;
            Sample sl = sides ? sample(shim[0], A.side_cycle) : up, sr = sides ? sample(shim[1], A.side_cycle) : up;
            auto row = [&](int limb) {
                V3 side_pose = sl.at(limb) + (sr.at(limb) - sl.at(limb)) * A.side_dir;
                const Sample& u = limb == FootL || limb == FootR || limb == 6 || limb == 7 ? upf : up;
                V3 v = u.at(limb) + (side_pose - u.at(limb)) * sw;
                return xf.apply(v);
            };
            int i0 = 0, i1 = 0;   // (unused below: grips come from the samples)
            double k = 0;
            (void)i0; (void)i1; (void)k;
            V3 n = norm(C.normal);
            V3 wall_up = norm(V3{0, 0, 1} - n * n.z);
            V3 side = norm(cross(n, wall_up));
            {
                double r = g_roll * kPi / 180.0;
                V3 u = wall_up * std::cos(r) + side * std::sin(r);
                side = side * std::cos(r) - wall_up * std::sin(r);
                wall_up = u;
            }
            // sideways distance travelled along the wall (summed per frame: the world position projected on a
            // turning wall direction jumps by metres far from the origin, and the shimmy steps would jump with it)
            if (K.have_prev) K.side_b += dot(f.loc - K.prev_loc, side);
            K.prev_loc = f.loc;
            K.have_prev = true;
            V3 centre{xf.tx, xf.ty, xf.tz};
            double smooth = 1.0 - std::exp(-dt * 25.0);
            // Shimmying: the hands go hand over hand on fixed holds along the wall. The leading hand reaches a stride
            // ahead while the body moves the first half; then the trailing hand comes over to meet it.
            V3 shimmy_hand[2], shimmy_foot[2];
            bool foot_swing[2]{};
            if (sw > 0)
            {
                double d = A.side_dir > 0.5 ? 1.0 : -1.0;   // +1: to the character's right
                double S = std::max(10.0, CFG(ShimmyStride)), w = CFG(ShimmyHandGap);
                double b = K.side_b, u = d * b;
                double kk = std::floor(u / S), p = u / S - kk;
                auto ease = [](double x) { x = std::clamp(x, 0.0, 1.0); return x * x * (3 - 2 * x); };
                // The leading hand gets there early (in the first 40% of the step), so the arms open wide.
                double lead = p < 0.4 ? (kk + ease(p / 0.4)) * S + w / 2 : (kk + 1) * S + w / 2;
                double trail = p < 0.5 ? kk * S - w / 2 : (kk + ease(p * 2 - 1)) * S - w / 2;
                double lift_lead = p < 0.4 ? std::sin(kPi * p / 0.4) : 0, lift_trail = p >= 0.5 ? std::sin(kPi * (p * 2 - 1)) : 0;
                // height: the shimmy's own (average of both hands over its loop)
                double h = 0;
                for (int i = 0; i < 2; ++i)
                {
                    LimbTable* t = shim[i];
                    for (int fr = 0; fr < t->frames; ++fr) h += (t->rows[fr * kLimbCols + HandL].z + t->rows[fr * kLimbCols + HandR].z) * 0.5;
                }
                h /= shim[0]->frames + shim[1]->frames;
                V3 base = xf.apply(V3{0, 0, h});
                base = base - side * dot(base - f.loc, side);   // the body's line, at hand height
                // which hand leads: the one on the travel side
                bool right_is_l = dot(row(HandL) - row(HandR), side) > 0;
                int lead_hand = (d > 0) == right_is_l ? HandL : HandR;
                int trail_hand = lead_hand == HandL ? HandR : HandL;
                shimmy_hand[lead_hand] = base + side * (d * lead - b) + n * (8.0 * lift_lead) + wall_up * (5.0 * lift_lead);
                shimmy_hand[trail_hand] = base + side * (d * trail - b) + n * (8.0 * lift_trail) + wall_up * (5.0 * lift_trail);

                // Feet the same way, on their own holds, so a planted foot is never left behind as the body moves on
                // (the shimmy animation's feet don't keep pace with the body). Each foot follows its own hand, as a
                // climber traverses: leading hand, leading foot (the body opens wide), trailing hand, trailing foot
                // (it gathers again).
                auto step = [&](double a, double z) { return p < a ? 0.0 : p >= z ? 1.0 : ease((p - a) / (z - a)); };
                // Holds placed so the feet are ShimmyFootGap apart when gathered and that plus a stride when wide
                // (the braced shimmy's own feet: 37..95 cm apart), centred under the body over a step.
                double g = CFG(ShimmyFootGap) / S;
                double flead = (kk + (0.15 + g) * 0.5 + step(0.15, 0.55)) * S;
                double ftrail = (kk + (0.15 - g) * 0.5 + step(0.6, 1.0)) * S;
                double fh = 0;
                for (int i = 0; i < 2; ++i)
                {
                    LimbTable* t = shim[i];
                    for (int fr = 0; fr < t->frames; ++fr) fh += (t->rows[fr * kLimbCols + FootL].z + t->rows[fr * kLimbCols + FootR].z) * 0.5;
                }
                fh /= shim[0]->frames + shim[1]->frames;
                V3 fbase = xf.apply(V3{0, 0, fh});
                fbase = fbase - side * dot(fbase - f.loc, side);
                bool right_is_fl = dot(row(FootL) - row(FootR), side) > 0;
                int lead_foot = (d > 0) == right_is_fl ? 0 : 1;   // 0: foot_l
                int trail_foot = 1 - lead_foot;
                shimmy_foot[lead_foot] = fbase + side * (d * flead - b);
                shimmy_foot[trail_foot] = fbase + side * (d * ftrail - b);
                foot_swing[lead_foot] = p >= 0.15 && p < 0.55;
                foot_swing[trail_foot] = p >= 0.6;
            }
            bool gait = CFG(Gait) != 0;
            V3 gait_want[LimbCount];
            if (gait)
            {
                // Body velocity along the wall (smoothed), from the real movement
                V3 d = f.loc - K.gait_prev;
                if (!K.have_gait_prev || len(d) > 60) d = V3{};
                K.gait_prev = f.loc;
                K.have_gait_prev = true;
                d = d - n * dot(d, n);
                V3 v = dt > 1e-4 ? d * (1.0 / dt) : V3{};
                K.vel = K.vel + (v - K.vel) * (1.0 - std::exp(-dt * 8.0));
                double speed = len(K.vel);
                bool moving = speed > 10.0 && std::hypot(f.fwd, f.right) > 0.1;
                V3 dir = moving ? K.vel * (1.0 / speed) : V3{};
                double scale = table->leg > 10 && table->leg < 1e8 ? table->leg / 100.0 : 1.0;
                double S = CFG(GaitStride) * scale;

                // Home spots: the posture frame's hands and feet (not the running loop's: they'd wander), hands
                // shoulder-width apart, feet raised and apart
                Sample pose = sample(table, g_gait_pose_time);
                V3 home[LimbCount];
                // (GaitSymmetric: both hands at their average height, both feet at theirs; the frame itself may
                // hold one foot at the hip and the other far below, and the gait would keep that forever)
                double avg_up[2] = {0, 0};
                for (int l = 0; l < LimbCount; ++l) avg_up[l < FootL ? 0 : 1] += dot(xf.apply(pose.at(l)) - centre, wall_up) * 0.5;
                for (int l = 0; l < LimbCount; ++l)
                {
                    V3 spot = xf.apply(pose.at(l));
                    if (CFG(GaitSymmetric) != 0)
                        spot = spot + wall_up * (avg_up[l < FootL ? 0 : 1] - dot(spot - centre, wall_up));
                    double lat = dot(spot - centre, side);
                    double sgn = lat < 0 ? -1.0 : 1.0;
                    if (l < FootL)
                        spot = spot + side * ((sgn * CFG(IKHandSpread) - lat) * CFG(IKHandNarrow));
                    else
                        spot = spot + wall_up * CFG(IKFootLift) + side * (sgn * CFG(GaitFootGap) * 0.5 - lat);
                    home[l] = spot;
                }
                // A spot on the rock for a limb (feet: searched from the wall's surface)
                auto snap = [&](int l, V3 p) -> V3 {
                    double gap = l < FootL ? CFG(IKHandGap) : CFG(IKFootGap);
                    V3 wall_pt = f.loc - n * (f.radius + CFG(WallGap));
                    V3 q = l < FootL ? p : p - n * dot(p - wall_pt, n);
                    Hit h = trace(f.ch, q + n * CFG(IKReach), q - n * CFG(IKReach));
                    return h.hit && dot(h.normal, n) > 0.2 ? h.point + h.normal * gap : (l < FootL ? p : q + n * gap);
                };
                // Where a limb wants its hold: its home, half a stride ahead in the direction of travel
                // (four limbs step in turn while the body covers ~3/4 of a stride: each step is a quarter of that)
                // (a hand and a foot may overlap, so each step can take longer)
                double step_time = std::clamp(CFG(GaitStepTime) * S / std::max(speed, 1.0), 0.2, 0.55);
                auto ideal = [&](int l) { return home[l] + dir * (S * 0.5); };
                for (int l = 0; l < LimbCount; ++l)
                    if (!K.have_hold[l]) { K.hold[l] = snap(l, ideal(l)); K.have_hold[l] = true; K.swing[l] = -1; }

                // Reach: each limb's root (shoulder, hip) and length, from the posed mesh. A planted limb that is
                // nearly out of reach steps now (rather than being dragged off its hold), and a new hold is kept
                // within reach of where the root will be when it lands.
                V3 root[LimbCount];
                double reach[LimbCount];
                bool have_reach = false;
                if (UObject* mesh = at<UObject*>(f.ch, G.char_mesh))
                {
                    static const wchar_t* chain[LimbCount][3] = {{L"upperarm_l", L"lowerarm_l", L"hand_l"},
                        {L"upperarm_r", L"lowerarm_r", L"hand_r"}, {L"thigh_l", L"calf_l", L"foot_l"}, {L"thigh_r", L"calf_r", L"foot_r"}};
                    auto bone = [&](const wchar_t* b) {
                        Call c(G.socket_location);
                        c.p<FName>(STR("InSocketName")) = FName(b, FNAME_Add);
                        c.run(mesh);
                        return c.p<V3>(STR("ReturnValue"));
                    };
                    have_reach = true;
                    for (int l = 0; l < LimbCount; ++l)
                    {
                        V3 a = bone(chain[l][0]), b = bone(chain[l][1]), c = bone(chain[l][2]);
                        root[l] = a;
                        reach[l] = len(b - a) + len(c - b);
                        if (reach[l] < 20) have_reach = false;
                    }
                }
                double reach_max[LimbCount] = {CFG(GaitHandReach), CFG(GaitHandReach), CFG(GaitFootReach), CFG(GaitFootReach)};
                auto strain = [&](int l, V3 p, V3 r) { return have_reach ? len(p - r) / reach[l] : 0.0; };
                auto within = [&](int l, V3 p, V3 r) {
                    if (!have_reach) return p;
                    double lim = reach[l] * reach_max[l] * 0.85;
                    V3 off = p - r;
                    double dd = len(off);
                    return dd > lim ? r + off * (lim / dd) : p;
                };

                // Advance steps in progress
                // A new step may start when nothing moves, or when one limb is past halfway and the new one is of the
                // other kind (a hand and a foot overlap, as climbers do)
                int moving_n = 0, moving_l = -1;
                for (int l = 0; l < LimbCount; ++l)
                {
                    if (K.swing[l] < 0) continue;
                    K.swing[l] += dt / std::max(K.swing_len[l], 0.05);
                    if (K.swing[l] >= 1) K.swing[l] = -1;
                    else { ++moving_n; moving_l = l; }
                }
                bool busy = moving_n > 1 || (moving_n == 1 && K.swing[moving_l] < 0.5);
                int urgent = -1;
                double worst = 1.0;
                for (int l = 0; l < LimbCount; ++l)
                {
                    if (K.swing[l] >= 0) continue;
                    double st = strain(l, K.hold[l], root[l]) / std::max(0.3, reach_max[l]);
                    if (st > worst) { worst = st; urgent = l; }
                }
                if (urgent >= 0 && moving_n < 2) busy = false;
                // Start the next step: one limb at a time, the one furthest from where it wants to be (hands and
                // feet alternating; on a tie, the limb on the side the body heads toward goes first)
                if (!busy)
                {
                    double trigger = moving ? S * 0.75 : CFG(GaitSettle);
                    int pick = urgent;
                    double best = urgent >= 0 ? 1e9 : 0;
                    for (int l = 0; l < LimbCount; ++l)
                    {
                        double e = len(ideal(l) - K.hold[l]);
                        if (urgent >= 0 || e < trigger || K.swing[l] >= 0) continue;
                        if (moving_n == 1 && (l < FootL) == (moving_l < FootL)) continue;
                        double score = e + dot(home[l] - centre, dir) * 0.05;
                        if (K.last_step >= 0 && (l < FootL) == (K.last_step < FootL)) score *= 0.7;
                        if (score > best) { best = score; pick = l; }
                    }
                    if (pick >= 0)
                    {
                        K.from[pick] = K.hold[pick];
                        K.swing_len[pick] = moving ? step_time : 0.25;
                        // aim where it'll be wanted when it lands (the body keeps moving meanwhile)
                        V3 lands = ideal(pick) + K.vel * K.swing_len[pick];
                        lands = within(pick, lands, root[pick] + K.vel * K.swing_len[pick]);
                        K.hold[pick] = snap(pick, lands);
                        K.swing[pick] = 0;
                        K.last_step = pick;
                    }
                }
                for (int l = 0; l < LimbCount; ++l)
                {
                    if (K.swing[l] < 0) { gait_want[l] = K.hold[l]; continue; }
                    double t = K.swing[l], e = t * t * t * (10 + t * (6 * t - 15));   // minimum-jerk easing
                    double lift = std::sin(kPi * t) * (l < FootL ? CFG(GaitHandLift) : CFG(GaitFootLift));
                    gait_want[l] = K.from[l] + (K.hold[l] - K.from[l]) * e + n * lift;
                }
            }
            {
                // Diagonal climbing (the vertical loop with some sideways drift): hands and feet reach toward the
                // way the body is heading, not straight up.
                double mag = std::hypot(f.fwd, f.right);
                double want_d = mag > 0.1 && sw < 0.5 ? f.right / mag : 0.0;
                K.diag += (want_d - K.diag) * (1.0 - std::exp(-dt * 6.0));
            }
            if ((sw >= 0.5) != K.was_side)
            {
                K.was_side = sw >= 0.5;
                for (auto& t : K.loose) t = 0;
            }
            for (int l = 0; l < LimbCount; ++l)
            {
              if (gait)
              {
                K.target[l] = gait_want[l];
                K.have_target[l] = true;
              }
              else
              {
                V3 spot = row(l);
                {
                    // Carry the target with the animation's own movement along the wall, so the smoothing below only
                    // has the corrections to catch up with. Smoothing the whole reach left it behind, and hands and
                    // feet took hold 10-25 cm short. (Shimmying hands and feet follow their own holds instead.)
                    V3 moved = spot - K.base[l];
                    moved = moved - n * dot(moved, n);
                    if (K.have_base[l] && K.have_target[l] && !K.locked[l] && sw < 0.5 && len(moved) < 40)
                        K.target[l] = K.target[l] + moved;
                    K.base[l] = spot;
                    K.have_base[l] = true;
                }
                if (sw > 0 && l < FootL) spot = spot + (shimmy_hand[l] - spot) * sw;
                if (sw > 0 && l >= FootL) spot = spot + (shimmy_foot[l - FootL] - spot) * sw;
                if (l < FootL)
                {
                    // Hands in line with the shoulders, not out wide.
                    double lat = dot(spot - centre, side);
                    double want_lat = (lat < 0 ? -1.0 : 1.0) * CFG(IKHandSpread);
                    spot = spot + side * ((want_lat - lat) * CFG(IKHandNarrow) * (1 - sw));
                }
                else
                {
                    // Feet up under the hips and in toward the middle: bent legs, knees toward the rock.
                    spot = spot + wall_up * (CFG(IKFootLift) * (1 - sw));
                    spot = spot - side * (dot(spot - centre, side) * CFG(IKFootNarrow) * (1 - sw));
                }
                spot = spot + side * (K.diag * CFG(DiagReach) * (l < FootL ? 1.0 : 0.6));
                double gap = l < FootL ? CFG(IKHandGap) : CFG(IKFootGap);
                // (shimmying: the hands and feet keep their own holds above, so they're never pinned here)
                bool grip = sw < 0.5 ? (l >= FootL ? upf.grip(l) : up.grip(l)) : (l < FootL ? false : !foot_swing[l - FootL]);
                bool pin_ok = sw < 0.5;
                V3 want = spot;
                if (l >= FootL)
                {
                    // Feet always go to the rock: search from the wall's surface, not from where the animation holds
                    // the foot (it can hang well out from the wall, past the search, and would float there). A foot
                    // between holds lifts a little off the rock.
                    V3 wall_pt = f.loc - n * (f.radius + CFG(WallGap));
                    V3 on_wall = spot - n * dot(spot - wall_pt, n);
                    Hit h = trace(f.ch, on_wall + n * CFG(IKReach), on_wall - n * CFG(IKReach));
                    want = h.hit && dot(h.normal, n) > 0.2 ? h.point + h.normal * gap : on_wall + n * gap;
                    if (!grip) want = want + n * CFG(IKFootLiftOff);
                }
                else
                {
                    Hit h = trace(f.ch, spot + n * CFG(IKReach), spot - n * CFG(IKReach));
                    if (h.hit && dot(h.normal, n) > 0.2) want = h.point + h.normal * gap;
                }
                // Gripping phase: pin the limb where it took hold. Lifting (or drifting too far from where the
                // animation has it, e.g. moving sideways) lets go; it then follows its animated spot to the next hold.
                // (shimmying hands sit on fixed holds already: no pinning for them)
                if (grip && K.locked[l])
                {
                    V3 off = K.lock_pos[l] - spot;
                    // too far from where the animation has it, or drifted sideways (a diagonal climb): re-plant
                    bool foot = l >= FootL;
                    if (std::sqrt(dot(off, off)) > (foot ? CFG(IKFootSlip) : CFG(IKReach) * 1.5) ||
                        std::abs(dot(off, side)) > (foot ? CFG(IKFootSlip) * 0.5 : CFG(IKSideSlip)))
                        K.locked[l] = false;
                }
                if (grip && pin_ok && !K.locked[l])
                {
                    K.locked[l] = true;
                    // where it is along the wall, but on the rock: a stepping foot is still IKFootLiftOff off it
                    K.lock_pos[l] = K.have_target[l] ? K.target[l] + n * dot(want - K.target[l], n) : want;
                }
                if (!grip || !pin_ok) K.locked[l] = false;
                if (K.locked[l]) want = K.lock_pos[l];
                // A limb that just let go can be far from its animated spot (on a diagonal the body drifts sideways
                // past a planted hand): gather speed into the reach instead of snapping across in a few frames.
                K.loose[l] = K.locked[l] ? 0 : K.loose[l] + dt;
                double pull = K.locked[l] ? smooth : 1.0 - std::exp(-dt * std::min(25.0, 5.0 + 100.0 * K.loose[l]));
                K.target[l] = K.have_target[l] ? K.target[l] + (want - K.target[l]) * pull : want;
                K.have_target[l] = true;
              }
                if (l >= FootL && table->leg > 10 && table->leg < 1e8)
                {
                    // Never a straight leg: keep the foot within IKLegMax of the leg's length from the hip (a planted
                    // foot that ends up out of reach steps instead).
                    // The foot slides along the rock toward the hip (not off it, toward the hip itself: that left
                    // it dangling in the air): the reachable spots on the wall are a circle around the hip.
                    V3 hip = row(l + 6);
                    double max = table->leg * CFG(IKLegMax);
                    if (len(K.target[l] - hip) > max)
                    {
                        double hd = dot(hip - K.target[l], n);   // the hip's height off the wall at the foot
                        V3 centre_on_wall = hip - n * hd;
                        double r = std::sqrt(std::max(0.0, max * max - hd * hd));
                        V3 off = K.target[l] - centre_on_wall;
                        double d = len(off);
                        if (d > r && d > 1e-3) K.target[l] = centre_on_wall + off * (r / d);
                        K.locked[l] = false;
                    }
                }
                if (l < FootL && CFG(IKArmMax) > 0)
                {
                    // Never a straight arm: keep the hand within IKArmMax of the arm's length from the shoulder (a
                    // pinned hand the body has moved away from, e.g. climbing down, lets go instead), sliding along
                    // the rock like the feet.
                    if (UObject* mesh = at<UObject*>(f.ch, G.char_mesh))
                    {
                        auto bone = [&](const wchar_t* b) {
                            Call c(G.socket_location);
                            c.p<FName>(STR("InSocketName")) = FName(b, FNAME_Add);
                            c.run(mesh);
                            return c.p<V3>(STR("ReturnValue"));
                        };
                        V3 sh = bone(l == HandL ? L"upperarm_l" : L"upperarm_r");
                        V3 el = bone(l == HandL ? L"lowerarm_l" : L"lowerarm_r");
                        V3 ha = bone(l == HandL ? L"hand_l" : L"hand_r");
                        double arm = len(el - sh) + len(ha - el);
                        double max = arm * CFG(IKArmMax);
                        if (arm > 20 && len(K.target[l] - sh) > max)
                        {
                            double hd = dot(sh - K.target[l], n);
                            V3 centre_on_wall = sh - n * hd;
                            double r = std::sqrt(std::max(0.0, max * max - hd * hd));
                            V3 off = K.target[l] - centre_on_wall;
                            double d = len(off);
                            if (d > r && d > 1e-3) K.target[l] = centre_on_wall + off * (r / d);
                            K.locked[l] = false;
                        }
                    }
                }
                // Elbows point out from the wall; knees point at it, above the foot.
                // Elbows hang down and out to their own side, close to the rock (a climber's elbows never point
                // back away from the wall); knees point at the rock, above the foot.
                double out = (l == HandL || l == FootL) ? 1.0 : -1.0;
                if (dot(row(HandL) - row(HandR), side) < 0) out = -out;   // whichever way this mesh's left lies
                // Knees: from where the animation has the knee, further toward the rock and a little out to the
                // side. A knee only hinges forward; aiming it from the foot (as before) could put the aim point
                // behind the leg when the foot was high, and fold the knee backwards.
                // Knees: aimed where the animation has the knee (its natural bend), toward the rock and a little out
                // to that leg's side.
                V3 joint = l < FootL ? K.target[l] - wall_up * 45.0 + side * (out * CFG(IKElbowOut)) + n * 8.0
                                     : row(l + 4) - n * CFG(IKKneeIn) + side * (out * CFG(IKKneeOut));
                if (l >= FootL && CFG(KneeMode) == 1)
                    // above the middle of the leg (up the wall), out to the side, barely toward the rock: a climber's
                    // frog-legged knees, whether the foot is below the hip or up by it
                    joint = (row(l + 6) + K.target[l]) * 0.5 + wall_up * 35.0 + side * (out * 20.0) - n * 5.0;
                if (l >= FootL && CFG(KneeMode) == 3)
                {
                    // an explicit splay: from the middle of the leg, KneeSplay degrees out from straight at the
                    // wall (0) toward straight out to that leg's side (90)
                    // KneeSplay is preferred; open the knee wider (up to KneeSplayMax) only as far as needed to keep
                    // it KneeClear cm off the rock. Where the knee lands for a pole direction is exact for two bones.
                    V3 hip = row(l + 6), foot = K.target[l];
                    double ta = len(row(l + 4) - hip), tb = len(row(l) - row(l + 4));
                    V3 hf = foot - hip;
                    double D = std::max(1.0, len(hf));
                    V3 dh = hf * (1.0 / D);
                    double x = std::clamp((ta * ta - tb * tb + D * D) / (2 * D), -ta, ta);
                    double h = std::sqrt(std::max(0.0, ta * ta - x * x));
                    if (!K.have_rock || K.rock_frame != g_frame)
                    {
                        Hit rk = trace(f.ch, f.loc, f.loc - n * 200);
                        K.have_rock = rk.hit;
                        K.rock_pt = rk.point;
                        K.rock_frame = g_frame;
                    }
                    V3 aim{};
                    for (double deg = CFG(KneeSplay); ; deg += 5)
                    {
                        double a = std::min(deg, CFG(KneeSplayMax)) * kPi / 180.0;
                        aim = n * -std::cos(a) + side * (out * std::sin(a));
                        V3 pp = aim - dh * dot(aim, dh);
                        if (len(pp) < 1e-3) break;
                        V3 knee = hip + dh * x + norm(pp) * h;
                        if (!K.have_rock || dot(knee - K.rock_pt, n) >= CFG(KneeClear) || deg >= CFG(KneeSplayMax)) break;
                    }
                    joint = (hip + foot) * 0.5 + aim * 60.0;
                }
                double ease = 15.0;   // only takes the edge off frame-to-frame jumps (slower leaves the knee lagging)
                K.joint[l] = K.have_joint[l] ? K.joint[l] + (joint - K.joint[l]) * (1.0 - std::exp(-dt * ease)) : joint;
                K.have_joint[l] = true;
                joint = K.joint[l];
                double w = l >= FootL && CFG(KneeMode) == 2 ? 0.0 : K.weight;
                if (l >= FootL && rig_set(static_cast<Limb>(l), w, K.target[l])) w = 0.0;   // the leg rig has the foot
                ik_set(static_cast<Limb>(l), w, K.target[l], joint);
            }
        }
        else
        {
            // blending out: keep the last targets, lower the weight
            for (int l = 0; l < LimbCount; ++l)
            {
                if (!K.have_target[l]) continue;
                // (the leg rig's feet too: left at full strength, they held on to the rock and then snapped free)
                if (l >= FootL && CFG(KneeMode) != 2 && rig_set(static_cast<Limb>(l), K.weight, K.target[l])) continue;
                if (K.limb[l].alpha >= 0) at<float>(K.inst, K.limb[l].alpha) = static_cast<float>(K.weight);
            }
        }
    }

    // ------------------------------------------------------------------ hold-based climbing
#include "hold_mode.h"

    // ------------------------------------------------------------------ test bench
    // A scripted climb (no player input needed) that records every frame: input, state, location, wall, the IK
    // targets and steps, and the world positions of the main bones. Written to Mods\FreeClimb\bench\run_N.csv for
    // tools/bench/analyse.py. Started by F11, BenchGo = 1, or a file "bench.go" in the mod folder. Settings can be
    // changed live meanwhile through "tune.txt" in the mod folder (Name = value lines, re-read when it changes).
    struct BenchSeg { double secs, fwd, right; const char* name; bool jump = false; };   // jump: pressed as the part begins
    const std::vector<BenchSeg> kPlans[] = {
        {   // 0: every direction
        {1.5, 0, 0, "still"}, {3, 1, 0, "up"}, {3, 0.7, 0.7, "up-right"}, {3, 0, 1, "right"},
        {3, -0.7, -0.7, "down-left"}, {3, -1, 0, "down"}, {3, 0.7, -0.7, "up-left"}, {3, 0, -1, "left"},
        {2, 0, 0, "still"},
        },
        {   // 1: up, until it stands on top
            {1, 0, 0, "still"}, {60, 1, 0, "up"},
        },
        {   // 2: climbing jumps, then off
            {1, 0, 0, "still"}, {1.5, 1, 0, "up"}, {1.2, 1, 0, "jump up", true}, {1.2, 0, 1, "jump right", true}, {1, 0, 0, "still2"},
            {1.2, 0, -1, "jump left", true}, {1.5, 1, 0, "up2"}, {0.8, 0, 0, "still3"}, {0.3, -1, 0, "down"}, {1.5, -1, 0, "jump off", true},
        },
        {   // 3: stop and go, quick changes
            {0.5, 0, 0, "still"}, {0.4, 1, 0, "up"}, {0.4, 0, 0, "stop"}, {0.4, 1, 0, "up"}, {0.3, -1, 0, "down"}, {0.5, 1, 0, "up"}, {0.4, 0, 1, "right"},
            {0.4, 0, -1, "left"}, {0.6, 1, 0, "up"}, {0.5, 0, 0, "stop"}, {1, 1, 0, "up"}, {0.7, 0, -1, "left"}, {1.5, 0, 0, "stop"},
        },
        {   // 4: up a little, then hang there (do idle animations start?)
            {2, 1, 0, "up"}, {60, 0, 0, "hang"},
        },
    };
    auto bench_plan() -> const std::vector<BenchSeg>& { return kPlans[std::clamp(static_cast<int>(CFG(BenchPlan)), 0, 4)]; }
    const wchar_t* kBenchBones[] = {L"pelvis", L"spine_01", L"spine_03", L"neck_01", L"head", L"clavicle_l", L"upperarm_l",
        L"lowerarm_l", L"hand_l", L"clavicle_r", L"upperarm_r", L"lowerarm_r", L"hand_r", L"thigh_l", L"calf_l", L"foot_l",
        L"ball_l", L"thigh_r", L"calf_r", L"foot_r", L"ball_r", L"bone_thigh_shake_l", L"bone_thigh_shake_r",
        L"bone_hip_l", L"bone_hip_r", L"bone_breast_l", L"bone_breast_r"};
    struct
    {
        bool on = false;
        double t = 0, grab_t = 0, off_t = 0;
        std::vector<V3> seen;       // the bones as last drawn
        FILE* out = nullptr;
        std::vector<FName> bones;
        UObject* bones_for = nullptr;
        int frame = 0;
        FILETIME tune_time{};
        double stamina_mode = -1;
        V3 walk_dir{1, 0, 0};
        double tune_check = 0;
    } B;

    auto bench_dir() -> std::wstring
    {
        std::wstring d = mod_dir() + L"\\bench";
        CreateDirectoryW(d.c_str(), nullptr);
        return d;
    }

    // tune.txt: "Name = value" per line, re-read whenever it changes
    auto bench_tune(double dt) -> void
    {
        if ((B.tune_check -= dt) > 0) return;
        B.tune_check = 0.5;
        std::wstring path = mod_dir() + L"\\tune.txt";
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) &&
            CompareFileTime(&a.ftLastWriteTime, &B.tune_time) != 0)
        {
            B.tune_time = a.ftLastWriteTime;
            if (FILE* fh = _wfopen(path.c_str(), L"r"))
            {
                char line[256];
                std::string changed;
                g_tune_lines.clear();
                while (fgets(line, sizeof line, fh))
                {
                    char name[96];
                    double v;
                    if (line[0] == '#' || sscanf(line, " %95[A-Za-z0-9_:] = %lf", name, &v) != 2) continue;
                    if (int i = option_of(name); i >= 0)            // the players' settings: on top of settings.txt
                    {
                        const char* piece = strchr(name, ':');
                        g_tune_lines.push_back({"", i, lower(piece ? piece + 1 : ""), v});
                        continue;
                    }
                    double* st = find_setting(name);
                    if (st && *st != v)
                    {
                        *st = v;
                        changed += std::string(" ") + name + "=" + std::to_string(v);
                    }
                }
                fclose(fh);
                changed += settings_apply();
                log("tune.txt read:" + (changed.empty() ? std::string(" no changes") : changed));
            }
        }
        std::wstring go = mod_dir() + L"\\bench.go";
        if (GetFileAttributesW(go.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            DeleteFileW(go.c_str());
            CFG(BenchGo) = 1;
        }
        if (std::wstring look = mod_dir() + L"\\sight.go"; FILE* fh = _wfopen(look.c_str(), L"r"))
        {
            g_sight_from = V3{};
            g_sight_there = fscanf(fh, "%lf %lf %lf", &g_sight_from.x, &g_sight_from.y, &g_sight_from.z) == 3;     // from there, or (empty) around the character
            fclose(fh);
            DeleteFileW(look.c_str());
            g_sight_go = true;
        }
    }

    auto bench_stop(const char* why) -> void
    {
        if (B.out) fclose(B.out), B.out = nullptr;
        B.on = false;
        if (B.stamina_mode >= 0) CFG(StaminaMode) = B.stamina_mode, B.stamina_mode = -1;
        log(std::string("bench: finished (") + why + ")");
    }

    // Debug, with the survey ("sight.go"): the rock in front of the character as a cut through it, straight into the wall.
    // Into rock_profile.txt in the mod's folder: lines into the wall at every 5 cm of height, and lines down at every 5 cm
    // in, each as the climbing sees it and as the game's simple shapes have it. For rebuilding a place in the prototype.
    auto rock_profile(UObject* ch, const V3& at_) -> void
    {
        V3 in = C.state != State::Idle ? -flat(C.normal) : flat(g_last_wish);                // not climbing: the way last pushed
        if (len(in) < 0.1) return log("profile: only while climbing, or after pushing some way on foot");
        in = norm(in);
        FILE* fh = _wfopen((mod_dir() + L"\\rock_profile.txt").c_str(), L"w");
        if (!fh) return;
        fprintf(fh, "# at %.0f %.0f %.0f, into the wall %.3f %.3f, the wall's normal z %.2f\n", at_.x, at_.y, at_.z, in.x, in.y, C.normal.z);
        auto put = [&](const char* kind, double a, const V3& from, const V3& to) {
            const Hit s = see(ch, from, to), t = trace(ch, from, to);
            auto along = [&](const Hit& h) { return h.hit ? dot(h.point - at_, in) : 9999.0; };
            fprintf(fh, "%s %.0f   seen %.1f %.1f nz %.2f   simple %.1f %.1f nz %.2f\n", kind, a, along(s), s.hit ? s.point.z - at_.z : 9999.0, s.hit ? s.normal.z : 0.0,
                    along(t), t.hit ? t.point.z - at_.z : 9999.0, t.hit ? t.normal.z : 0.0);
        };
        for (double z = -200; z <= 400; z += 5) put("in", z, at_ + kUp * z - in * 150, at_ + kUp * z + in * 500);
        for (double x = -100; x <= 500; x += 5) put("down", x, at_ + in * x + kUp * 400, at_ + in * x - kUp * 250);
        fclose(fh);
        log("profile: written to rock_profile.txt");
    }

    // Before the climb logic: replace the input with the script's
    auto film_walk(Frame& f) -> void;
    auto bench_input(Frame& f, double dt) -> void
    {
        if (std::exchange(g_sight_go, false)) sight_survey(f.ch, g_sight_there ? g_sight_from : location(f.ch)), rock_profile(f.ch, location(f.ch));
        if (CFG(BenchGo) != 0 && !B.on)
        {
            CFG(BenchGo) = 0;
            int n = 1;
            std::wstring file;
            do file = bench_dir() + L"\\run_" + std::to_wstring(n++) + L".csv";
            while (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES);
            B.out = _wfopen(file.c_str(), L"w");
            if (!B.out) { log("bench: can't write " + narrow(file)); return; }
            B.on = true;
            B.t = B.grab_t = B.off_t = 0;
            if (CFG(BenchFreeStamina) != 0) B.stamina_mode = CFG(StaminaMode), CFG(StaminaMode) = 0;
            // Same start every run: the spot (and facing) of the first run, kept in bench\home.txt
            if (C.state != State::Idle) let_go(f, V3{}, "test bench reset");
            std::wstring home = bench_dir() + L"\\home.txt";
            V3 hp = f.loc, hd{};
            {
                Call c(G.actor_forward);
                c.run(f.ch);
                hd = c.p<V3>(STR("ReturnValue"));
            }
            hd = norm(V3{hd.x, hd.y, 0});
            bool have = false;
            if (FILE* fh = _wfopen(home.c_str(), L"r"))
            {
                have = fscanf(fh, "%lf %lf %lf %lf %lf", &hp.x, &hp.y, &hp.z, &hd.x, &hd.y) == 5;
                fclose(fh);
            }
            if (!have)
            {
                if (FILE* fh = _wfopen(home.c_str(), L"w")) { fprintf(fh, "%.2f %.2f %.2f %.4f %.4f\n", hp.x, hp.y, hp.z, hd.x, hd.y); fclose(fh); }
                log("bench: home set here");
            }
            else
            {
                move_to(f.ch, hp, false);
                at<V3>(f.cmc, G.cmc_velocity) = V3{};
                f.loc = hp;
            }
            hd.z = 0;
            B.walk_dir = norm(hd);
            face(f.ch, B.walk_dir);
            B.frame = 0;
            log("bench: started, writing " + narrow(file));
            std::string hdr = "# FreeClimb bench " + std::string(kVersion) + "; settings:";
            for (auto& st : g_settings) hdr += std::string(" ") + st.name + "=" + std::to_string(st.value);
            for (auto& st : hold::SETTINGS) hdr += std::string(" ") + st.name + "=" + std::to_string(g_hold.*st.value);
            fprintf(B.out, "%s\nt,seg,fwd,right,state,lx,ly,lz,nx,ny,nz,radius,rock", hdr.c_str());
            for (int l = 0; l < 4; ++l) fprintf(B.out, ",tx%d,ty%d,tz%d,sw%d", l, l, l, l);
            for (auto* b : kBenchBones) fprintf(B.out, ",%s_x,%s_y,%s_z", narrow(b).c_str(), narrow(b).c_str(), narrow(b).c_str());
            fprintf(B.out, "\n");
        }
        if (!B.on) return;
        if (C.state == State::Idle && B.t == 0)
        {
            // not on a wall yet: walk forward (camera forward) into one, for up to 3 s
            f.fwd = 1, f.right = 0;
            f.wish = B.walk_dir;
            if (CFG(BenchKeys) != 0) film_walk(f);
            else slide(f.ch, f.wish * (300 * dt));     // fake input doesn't move the character: walk it ourselves
            if ((B.grab_t += dt) > 6) bench_stop("no wall to grab in front");
            return;
        }
        B.t += dt;
        if (C.state == State::Idle && (B.off_t += dt) > 1.5) return bench_stop("off the wall");
        double t = B.t;
        for (auto& sg : bench_plan())
        {
            if (t < sg.secs)
            {
                if (CFG(BenchKeys) != 0) f.wish = B.walk_dir * sg.fwd + V3{-B.walk_dir.y, B.walk_dir.x, 0} * sg.right, film_walk(f);
                f.fwd = sg.fwd, f.right = sg.right; f.jump = sg.jump && t <= dt, f.drop = false; return; }
            t -= sg.secs;
        }
        bench_stop("done");
    }

    // Before the climb logic, so before the actor moves: where the bones were drawn last
    auto bench_bones(Frame& f) -> void
    {
        if (!B.on || !B.out) return;
        UObject* mesh = at<UObject*>(f.ch, G.char_mesh);
        if (!mesh) return;
        if (B.bones_for != mesh)
        {
            // the skeleton's own spelling of each bone (FNames compare case-insensitively, but be exact anyway)
            B.bones.clear();
            Call n(G.num_bones);
            n.run(mesh);
            int count = n.p<int32_t>(STR("ReturnValue"));
            std::vector<FName> all;
            for (int i = 0; i < count; ++i)
            {
                Call b(G.bone_name);
                b.p<int32_t>(STR("BoneIndex")) = i;
                b.run(mesh);
                all.push_back(b.p<FName>(STR("ReturnValue")));
            }
            for (auto* want : kBenchBones)
            {
                FName pick = FName(want, FNAME_Add);
                for (auto& a : all) if (ik_lower(a.ToString()) == ik_lower(want)) pick = a;
                B.bones.push_back(pick);
            }
            B.bones_for = mesh;
        }
        B.seen.clear();
        for (auto& b : B.bones)
        {
            Call c(G.socket_location);
            c.p<FName>(STR("InSocketName")) = b;
            c.run(mesh);
            B.seen.push_back(c.p<V3>(STR("ReturnValue")));
            if (ik_lower(b.ToString()).find(L"bone_") == std::wstring::npos) continue;
            // the soft parts of a body turn in their place: how a point 15 cm along one lies as seen from the bone it's on
            auto where = [&](const FName& bone)
            {
                Call t(G.socket_transform);
                t.p<FName>(STR("InSocketName")) = bone;
                t.p<uint8_t>(STR("TransformSpace")) = 2;
                t.run(mesh);
                return t.p<XForm>(STR("ReturnValue"));
            };
            Call up(G.parent_bone);
            up.p<FName>(STR("BoneName")) = b;
            up.run(mesh);
            const XForm it = where(b), on = where(up.p<FName>(STR("ReturnValue")));
            using namespace hold;
            V v = turn(mul(inverse(unit({on.qx, on.qy, on.qz, on.qw})), unit({it.qx, it.qy, it.qz, it.qw})), {15, 0, 0});
            B.seen.back() = V3{v[0], v[1], v[2]};
        }
        if (CFG(BenchCam) != 0 && C.state != State::Idle)
        {
            static Fn turn_camera;
            if (!turn_camera.f) turn_camera.bind(STR("/Script/Engine.Controller:SetControlRotation"), {STR("NewRotation")});
            V3 in = -flat(C.normal);
            Call c(turn_camera);
            c.p<Rot>(STR("NewRotation")) = Rot{0, std::atan2(in.y, in.x) * 180 / kPi + CFG(BenchCam), 0};
            c.run(f.pc);
        }
    }

    // After the climb logic: record the frame
    auto bench_record(Frame& f) -> void
    {
        if (!B.on || !B.out || B.seen.size() != B.bones.size()) return;
        const char* seg = "end";
        double t = B.t;
        for (auto& sg : bench_plan()) { if (t < sg.secs) { seg = sg.name; break; } t -= sg.secs; }
        V3 n = C.normal;
        // the rock's real distance from the capsule centre, straight into the wall
        Hit rk = C.state == State::Climbing || C.state == State::Holding ? trace(f.ch, f.loc, f.loc - n * 200) : Hit{};
        double rock = rk.hit ? dot(f.loc - rk.point, n) : -1;
        fprintf(B.out, "%.4f,%s,%.2f,%.2f,%d,%.2f,%.2f,%.2f,%.4f,%.4f,%.4f,%.2f,%.2f", B.t, seg, f.fwd, f.right,
                static_cast<int>(C.state), f.loc.x, f.loc.y, f.loc.z, n.x, n.y, n.z, f.radius, rock);
        for (int l = 0; l < 4; ++l)
            fprintf(B.out, ",%.2f,%.2f,%.2f,%.3f", K.target[l].x, K.target[l].y, K.target[l].z, K.swing[l]);
        for (auto& p : B.seen) fprintf(B.out, ",%.2f,%.2f,%.2f", p.x, p.y, p.z);
        fprintf(B.out, "\n");
        ++B.frame;
    }

    // ------------------------------------------------------------------ no idle animations on the wall
    // Standing still for MotionDataAsset.WorldMotionWaitTime seconds makes the game play a random idle action, with its
    // voice line, again and again. On a wall it thinks the character stands still all the time. So the wait is put out of
    // reach for the climb. The game's own count of the time runs on meanwhile, so the wait comes back only once the normal
    // time has passed since the climb; until then a character that just got off would start at once.
    struct Quiet
    {
        FWeakObjectPtr asset;
        float wait = 0;
        double since = 0;
        bool on = false;
        std::wstring played;
    } Q;
    constexpr float kNeverIdle = 1e9f;

    auto quiet_stop() -> void
    {
        if (!Q.on) return;
        Q.on = false;
        if (UObject* a = Q.asset.Get()) at<float>(a, G.motion_wait) = Q.wait;
        if (CFG(Debug) != 0) log("idle animations: allowed again");
    }

    // Every frame, first thing, so also when there's no character or another one
    auto quiet_wait(double dt) -> void
    {
        if (Q.on && C.state == State::Idle && (Q.since += dt) >= Q.wait) quiet_stop();
    }

    auto quiet_climb(Frame& f) -> void
    {
        if (C.state == State::Idle || G.motion_data < 0 || G.motion_wait < 0) return;
        UObject* a = at<UObject*>(f.ch, G.motion_data);
        if (Q.on && Q.asset.Get() != a) quiet_stop();
        Q.since = 0;
        if (a && !Q.on)
        {
            float w = at<float>(a, G.motion_wait);
            Q.asset = FWeakObjectPtr(a), Q.on = true, Q.wait = w > 0 && w < kNeverIdle / 2 ? w : 10;
            at<float>(a, G.motion_wait) = kNeverIdle;
            if (CFG(Debug) != 0) log("idle animations: held back, normally after " + std::to_string(w) + " s");
        }
        if (CFG(Debug) == 0 || !G.active_montage.f) return;
        UObject* ai = anim_instance(f.ch);
        if (!ai) return;
        Call c(G.active_montage);
        c.run(ai);
        UObject* m = c.p<UObject*>(STR("ReturnValue"));
        std::wstring name = m ? m->GetName() : L"";
        if (name != Q.played) Q.played = name, log("the game's animation while climbing: " + (name.empty() ? std::string("none") : std::string(name.begin(), name.end())));
    }

    // What the game plays in the second and a half after a climb (debug): a landing, when the mod has put the character down?
    struct { double left = 0; bool was = false; std::wstring played; } AF;
    auto after_tick(Frame& f, double dt) -> void
    {
        bool climbing = C.state != State::Idle;
        if (AF.was && !climbing) AF.left = 1.5, AF.played = L"?";
        AF.was = climbing;
        if (climbing) g_stood = 0;
        bool quiet = g_stood > 0 && CFG(StandQuiet) != 0;
        g_stood -= dt;
        if (climbing || !G.active_montage.f || (!quiet && (AF.left <= 0 || CFG(Debug) == 0))) return;
        AF.left -= dt;
        UObject* ai = anim_instance(f.ch);
        if (!ai) return;
        Call c(G.active_montage);
        c.run(ai);
        UObject* m = c.p<UObject*>(STR("ReturnValue"));
        std::wstring name = m ? m->GetName() : L"none";
        if (m)
        {   // a montage made on the spot has no name of its own: the first animation in it
            struct Arr { uint8_t* data; int32_t num, max; };
            int o = offset_ci(m->GetClassPrivate(), STR("SlotAnimTracks"));
            if (o >= 0)
                if (Arr tracks = at<Arr>(m, o); tracks.data && tracks.num > 0)
                    if (Arr segs = *reinterpret_cast<Arr*>(tracks.data + 8); segs.data && segs.num > 0)
                        if (UObject* seq = *reinterpret_cast<UObject**>(segs.data)) name += L" (" + seq->GetName() + L")";
        }
        if (quiet && m && m != A.montage && (CFG(StandQuiet) >= 2 || name.find(L"jump_end") != std::wstring::npos))
        {   // the game takes the climb for a fall, and this for its landing
            Call stop(G.montage_stop);
            stop.p<float>(STR("InBlendOutTime")) = static_cast<float>(CFG(StandQuietBlend));
            stop.p<UObject*>(STR("Montage")) = m;
            stop.run(ai);
            g_stood = 0;
            if (CFG(Debug) != 0) log("after the climb: stopped the game's landing, " + narrow(name));
        }
        if (name == AF.played || CFG(Debug) == 0) return;
        AF.played = name;
        char buf[60];
        snprintf(buf, sizeof buf, "after the climb, %.2f s: the game plays ", 1.5 - AF.left);
        log(buf + narrow(name));
    }

#include "cloth.h"
#include "film.h"

    // ------------------------------------------------------------------ no running on the spot under the climb
    // The game gets the movement keys too. On a wall they don't move the character, but its own pose runs all the same: the soft
    // parts of the body shake with it and the steps are heard. It runs when the movement component accelerates.
    struct { FWeakObjectPtr cmc; float normal = 0; bool on = false; } A0;
    auto still_stop() -> void
    {
        if (!A0.on) return;
        A0.on = false;
        if (UObject* o = A0.cmc.Get(); o && at<float>(o, G.cmc_accel) == 0) at<float>(o, G.cmc_accel) = A0.normal;
    }
    auto still_tick(Frame& f) -> void
    {
        if (A0.on && (C.state == State::Idle || A0.cmc.Get() != f.cmc)) still_stop();
        if (C.state == State::Idle || G.cmc_accel < 0) return;
        float& a = at<float>(f.cmc, G.cmc_accel);
        if (!A0.on) A0.cmc = FWeakObjectPtr(f.cmc), A0.on = true, A0.normal = a;
        else if (a != 0) A0.normal = a;                 // the game has set it since
        a = 0;
    }

    // ------------------------------------------------------------------ no vault of the game's own in the middle of a climb
    // Near a low edge the game starts its own vault (UDsVaultingComponent): it takes the movement mode, which ends the climb, then
    // fails ("parkour_fail") and the character falls. Its switch is off while the mod climbs.
    struct { FWeakObjectPtr comp; int use = -1; bool on = false, was = true; } VA;
    auto vault_stop() -> void
    {
        if (!VA.on) return;
        VA.on = false;
        if (UObject* o = VA.comp.Get(); o && VA.use >= 0 && !at<bool>(o, VA.use)) at<bool>(o, VA.use) = VA.was;
    }
    auto vault_tick(Frame& f) -> void
    {
        if (C.state == State::Idle || CFG(NoVault) == 0) return vault_stop();
        int o = offset_ci(f.ch->GetClassPrivate(), STR("VaultingComponent"));
        UObject* v = o >= 0 ? at<UObject*>(f.ch, o) : nullptr;
        if (VA.on && VA.comp.Get() != v) vault_stop();
        if (!v || VA.on) return;
        VA.use = offset_ci(v->GetClassPrivate(), STR("UseParkour"));
        if (VA.use < 0) return;
        VA.comp = FWeakObjectPtr(v), VA.on = true, VA.was = at<bool>(v, VA.use);
        at<bool>(v, VA.use) = false;
        if (CFG(Debug) != 0) log(std::string("the game's vault: off while climbing (it was ") + (VA.was ? "on)" : "off)"));
    }

    // ------------------------------------------------------------------ what the game's own pose does under the climb (debug)
    struct { double lo[3]{}, hi[3]{}; int n = 0; int input = -2, thigh = -1; UObject* inst{}; } U;
    auto under_tick(Frame& f) -> void
    {
        if (CFG(Debug) == 0 || C.state == State::Idle || !K.inst) return;
        UObject* mesh = at<UObject*>(f.ch, G.char_mesh);
        if (!mesh) return;
        if (U.inst != K.inst)
        {
            U = {}, U.inst = K.inst;
            for (FProperty* p : K.inst->GetClassPrivate()->ForEachPropertyInChain())
            {
                auto* sp = CastField<FStructProperty>(p);
                if (!sp || !sp->GetStruct() || sp->GetStruct()->GetName() != STR("AnimNode_LinkedInputPose")) continue;
                int o = offset_ci(sp->GetStruct(), STR("InputPose"));
                if (o >= 0) U.input = p->GetOffset_Internal() + o + 16;
            }
            Call count(G.num_bones);
            count.run(mesh);
            for (int i = 0, n = count.p<int32_t>(STR("ReturnValue")); i < n; ++i)
            {
                Call b(G.bone_name);
                b.p<int32_t>(STR("BoneIndex")) = i;
                b.run(mesh);
                if (ik_lower(b.p<FName>(STR("ReturnValue")).ToString()) == L"thigh_l") U.thigh = i;
            }
        }
        if (U.input < 0 || U.thigh < 0) return;
        ClothArray local = at<ClothArray>(K.inst, U.input);
        if (!local.data || local.num <= U.thigh) return;
        const XForm& t = *reinterpret_cast<const XForm*>(local.data + static_cast<size_t>(U.thigh) * sizeof(XForm));
        hold::V v = hold::turn({t.qx, t.qy, t.qz, t.qw}, {57.3, 0, 0});
        for (int k = 0; k < 3; ++k) U.lo[k] = U.n ? std::min(U.lo[k], v[k]) : v[k], U.hi[k] = U.n ? std::max(U.hi[k], v[k]) : v[k];
        ++U.n;
    }
    auto under_said(Frame& f) -> std::string
    {
        UObject* ai = anim_instance(f.ch);
        if (!ai) return "";
        auto num = [&](const wchar_t* n) { int o = offset_ci(ai->GetClassPrivate(), n); return o >= 0 ? at<float>(ai, o) : -1.f; };
        double swing = 0;
        for (int k = 0; k < 3; ++k) swing = std::max(swing, U.hi[k] - U.lo[k]);
        char buf[200];
        int ms = offset_ci(f.cmc->GetClassPrivate(), STR("CurMoveState"));
        snprintf(buf, sizeof buf, "underneath: thigh swings %.0f deg, speed %.0f, acceleration %.0f, stick %.2f,%.2f, move state %d, velocity %.0f", swing, num(STR("Speed")), num(STR("Acceleration")),
                 num(STR("AxisValueFoward")), num(STR("AxisValueRight")), ms >= 0 ? at<uint8_t>(f.cmc, ms) : -1, len(at<V3>(f.cmc, G.cmc_velocity)));
        U.n = 0;
        return buf;
    }

    // ------------------------------------------------------------------ the character isn't the one being played any more
    // On a familiar the player's pawn is the familiar, after a switch it's another character. Neither passes through
    // end_climb, and the character left behind stays in the world (it's the rider), so it must get its bones, its capsule
    // and its stamina back here. Called every frame until it has; the pose fades over 0.2 s, or goes at once.
    auto leave_character(double dt, bool at_once) -> void
    {
        cloth_stop();
        still_stop();
        vault_stop();
        UObject* old = C.ref.Get();
        if (C.state != State::Idle)
        {
            if (old)
            {
                Frame g;
                g.ch = old;
                g.cmc = at<UObject*>(old, G.char_movement);
                g.capsule = at<UObject*>(old, G.char_capsule);
                restore_radius(g, false);      // where it is now is the game's business
                if (C.state != State::Mantling) anim_stop(g, 0.2);
            }
            C.orig_radius = 0, C.capsule = nullptr;
            C.state = State::Idle;
            C.jump = 0;
            C.regrab = CFG(RegrabDelay);
            g_roll = 0;
            if (CFG(Debug) != 0) log("climb ended: on a familiar, or another character");
        }
        if (uint8_t climbing = R.climb_state)
        {
            // Stop swapping, and let the game have the state it asked for meanwhile
            R.climb_state = 0;
            UObject* comp = R.comp.Get();
            if (comp && old && R.game_last != 0 && at<uint8_t>(comp, G.st_state) == climbing) set_state_now(comp, old, R.game_last);
        }
        H.c.reset(), H.next.reset();
        H.left = false;
        if (!K.inst) return;
        if (K.ref.Get() != K.inst)             // gone, bones and all
        {
            K = IKState{};
            H.inst = nullptr, H.alpha = 0, H.shown = false;
            return;
        }
        if (K.driven || K.weight > 0)
        {
            ik_var(K.side_weight_var, 0.0);
            K.driven = true, K.weight = 0;
            ik_off();
        }
        if (!H.shown || H.inst != K.inst) return;
        H.alpha = at_once ? 0 : std::max(0.0, H.alpha - dt / 0.22);
        float a = static_cast<float>(H.alpha * H.alpha * (3 - 2 * H.alpha));
        for (auto& n : K.pose) if (n.alpha >= 0) at<float>(K.inst, n.alpha) = a;
        H.shown = H.alpha > 0;
        H.left = H.shown;
        if (!H.shown && CFG(Debug) != 0) log("climbing pose taken off the character left behind");
    }

    // BenchRide = 1 (debug): call the familiar 2 s into the next climb, as the player's key does, and get off 5 s later
    auto ride_test(UObject* pawn, double dt) -> void
    {
        static double t = -1, said = 0;
        static FWeakObjectPtr pc, rider;
        static Fn ride;
        if (CFG(BenchRide) == 0) { t = -1; return; }
        if (!ride.f) ride.bind(STR("/Script/DS.DsPlayerController:ServerRideVehicle"), {STR("Ride"), STR("bForce"), STR("bDisableRideDirection")});
        if (!ride.f || !pawn) return;
        if (t < 0 && C.state == State::Idle) return;
        if (t < 0) t = said = 0, rider = FWeakObjectPtr(pawn), pc = FWeakObjectPtr(at<UObject*>(pawn, G.pawn_controller));
        double was = t;
        t += dt;
        auto call = [&](bool on) {
            if (!pc.Get()) return;
            log(on ? "ride test: get on" : "ride test: get off");
            Call c(ride);
            c.p<bool>(STR("Ride")) = on;
            c.run(pc.Get());
        };
        if (was < 2 && t >= 2) call(true);
        if (was < 7 && t >= 7) call(false);
        if (t > 1.9 && (said -= dt) <= 0 && rider.Get())
        {
            said = t > 2 && t < 2.6 ? 0.05 : 0.5;
            double top = 0;
            if (K.inst && K.ref.Get() == K.inst) for (auto& n : K.pose) if (n.alpha >= 0) top = std::max(top, static_cast<double>(at<float>(K.inst, n.alpha)));
            UObject* comp = R.comp.Get();
            char b[256];
            snprintf(b, sizeof b, "ride test %.2f s: pawn %s, climb %d, pose %.2f, swapping to %d, stamina state %d (game asked %d), rider's mode %d", t,
                     narrow(pawn->GetClassPrivate()->GetName()).c_str(), static_cast<int>(C.state), top, R.climb_state,
                     comp ? at<uint8_t>(comp, G.st_state) : -1, R.game_last, at<uint8_t>(at<UObject*>(rider.Get(), G.char_movement), G.cmc_mode));
            log(b);
        }
        if (t > 10) CFG(BenchRide) = 0, t = -1, log("ride test: done");
    }

    // ------------------------------------------------------------------ no weapon in the hand that climbs
    // After a fight the game keeps the weapon in hand until it's been quiet for a while and the character stands on the
    // ground, so on a wall it stayed there. A weapon is drawn when it isn't where the character's data puts it out of combat.
    auto weapon_drawn(UObject* ch) -> bool
    {
        if (G.ch_weapons < 0 || G.ch_weapon_tags < 0 || G.weapon_now < 0 || G.weapons_rest < 0 || G.wd_id < 0 || G.wd_socket < 0 || G.wd_hide < 0 || G.wd_size <= 0)
            return false;
        UObject* tags = at<UObject*>(ch, G.ch_weapon_tags);
        if (!tags) return false;
        struct Array { uint8_t* data; int32_t num, max; };
        const Array& rest = at<Array>(tags, G.weapons_rest);
        // TMap<int32, ADsWeaponActor*>: a sparse array of {key, value, hash links}, with a bit per slot in use
        struct Slot { int32_t key; UObject* weapon; int32_t next, index; };
        struct Map { Slot* data; int32_t num, max; uint32_t bits[4]; uint32_t* more_bits; int32_t num_bits, max_bits; };
        const Map& map = at<Map>(ch, G.ch_weapons);
        const uint32_t* used = map.more_bits ? map.more_bits : map.bits;
        for (int i = 0; map.data && i < map.num && i < map.num_bits; ++i)
        {
            if (!(used[i / 32] >> (i % 32) & 1) || !map.data[i].weapon) continue;
            uint8_t* now = &at<uint8_t>(map.data[i].weapon, G.weapon_now);
            for (int k = 0; rest.data && k < rest.num; ++k)
            {
                uint8_t* r = rest.data + static_cast<size_t>(k) * G.wd_size;
                if (at<int32_t>(r, G.wd_id) != at<int32_t>(now, G.wd_id)) continue;
                if (at<uint64_t>(r, G.wd_socket) != at<uint64_t>(now, G.wd_socket) || (at<bool>(r, G.wd_hide) && !at<bool>(now, G.wd_hide))) return true;
            }
        }
        return false;
    }

    // While climbing: have the game put it away, as it does after a fight. It takes the weapon off the hand 0.5 s in.
    // Looked at again later in the climb too (an attack on the wall draws it), but not for ever if it doesn't help.
    auto sheathe(Frame& f, double dt) -> void
    {
        static double wait = 0;
        static int tries = 0;
        if (C.state != State::Holding && C.state != State::Climbing) { wait = 0, tries = 0; return; }
        if (CFG(Sheathe) == 0 || (wait -= dt) > 0) return;
        wait = 0.25;
        if (!weapon_drawn(f.ch)) { tries = 0; return; }
        if (tries >= 3) return;
        ++tries, wait = 1.5;
        bool ok = play_action(f.ch, STR("ActionCategory.Default"), STR("ActionSet.SWAP"));
        if (CFG(Debug) != 0) log(ok ? "weapon drawn: putting it away" : "weapon drawn, but the game didn't put it away");
    }

    auto tick(UEngine* engine, double dt) -> void
    {
        if (g_ready) quiet_wait(std::clamp(dt, 0.0, 0.1));
        if (!g_ready || (CFG(Enabled) == 0 && C.state == State::Idle)) return;
        dt = std::clamp(dt, 0.0, 0.1);
        ++g_frame;
        settings_tick(dt);
        if (C.regrab > 0) C.regrab -= dt;

        UObject* viewport = at<UObject*>(engine, G.engine_viewport);
        if (!viewport) return leave_character(dt, true);
        Frame f;
        {
            Call c(G.get_player_character);
            c.p<UObject*>(STR("WorldContextObject")) = viewport;
            c.run(G.statics);
            f.ch = c.p<UObject*>(STR("ReturnValue"));
        }
        if (CFG(Debug) != 0) ride_test(f.ch, dt);
        // Mounted, switching, loading: not ours
        if (!f.ch || !f.ch->IsA(G.player_character)) return leave_character(dt, false);
        if (C.state != State::Idle && f.ch != C.character) return leave_character(dt, true);
        if (H.left) leave_character(dt, true);                             // back on foot before the pose had faded
        if (K.ch && K.ch != f.ch) leave_character(dt, true), K = IKState{};   // switched as the pose faded
        f.cmc = at<UObject*>(f.ch, G.char_movement);
        f.capsule = at<UObject*>(f.ch, G.char_capsule);
        f.pc = at<UObject*>(f.ch, G.pawn_controller);
        if (!f.cmc || !f.capsule || !f.pc || !f.pc->IsA(G.player_controller)) return leave_character(dt, false);
        f.st = stamina_of(f.pc);
        settings_for(f.ch);
        g_max_wall_z = CFG(MaxWallNormalZ) >= 0 ? CFG(MaxWallNormalZ) : wall_limit(f.cmc);
        read_input(f, dt);
        bench_tune(dt);
        bench_input(f, dt);
        film_input(f, dt);
        bench_bones(f);
        f.loc = location(f.ch);
        f.radius = float_call(G.capsule_radius, f.capsule);
        f.half_height = float_call(G.capsule_half_height, f.capsule);

        if (CFG(Enabled) == 0)
            let_go(f, V3{}, "mod turned off");
        else if (C.state == State::Idle)
            try_attach(f, dt);
        else if (C.state == State::Mantling)
            mantle_tick(f, dt);
        else if (C.state == State::Holding)
            hold_tick(f, dt);
        else
        {
            climb_tick(f, dt);
            if (C.state == State::Climbing) anim_pose(f, dt, std::min(1.0, std::hypot(f.fwd, f.right)));
        }
        R.character = f.ch;
        quiet_climb(f);
        after_tick(f, dt);
        sheathe(f, dt);
        cloth_tick(f, dt);
        still_tick(f);
        vault_tick(f);
        under_tick(f);
        ik_tick(f);
        ik_climb(f, dt);
        hold_pose(f, dt);
        bench_record(f);
        film_camera(f, dt);
        if (CFG(Debug) != 0) dump_skeleton(f.ch);
        static bool bands_logged = false;
        if (CFG(Debug) != 0 && !bands_logged && G.limit_enable >= 0)
        {
            bands_logged = true;
            char lb[256];
            auto fv = [&](int o) { return o >= 0 ? at<float>(f.cmc, o) : -1.0f; };
            snprintf(lb, sizeof lb, "slope limits %s: %g deg x%g, %g deg x%g, %g deg x%g uphill; walkable z %.2f; wall below z %.2f",
                     at<bool>(f.cmc, G.limit_enable) ? "on" : "off", fv(G.limit_angle[0]), fv(G.limit_up[0]), fv(G.limit_angle[1]),
                     fv(G.limit_up[1]), fv(G.limit_angle[2]), fv(G.limit_up[2]), at<float>(f.cmc, G.cmc_walkable_z), wall_limit(f.cmc));
            log(lb);
        }

        if (CFG(Debug) != 0 && (C.log_timer -= dt) <= 0)
        {
            C.log_timer = 1.0;
            C.progress = C.want_sum > 0 ? C.got_sum / C.want_sum : 1.0;
            C.want_sum = C.got_sum = 0;
            char buf[512];
            snprintf(buf, sizeof buf,
                     "%s mode %u/%u input %.2f,%.2f pos %.0f,%.0f,%.0f stamina %.1f (working %.1f) /%.1f state %u (game asked %u, climb %u, %d swapped) normal z %.2f (wall below %.2f) moved %.0f%% blocked by z %.2f",
                     C.state != State::Idle ? "CLIMBING" : "idle", at<uint8_t>(f.cmc, G.cmc_mode), at<uint8_t>(f.cmc, G.cmc_custom),
                     f.fwd, f.right, f.loc.x, f.loc.y, f.loc.z, f.st.valid() ? f.st.cur() : -1.0f,
                     f.st.valid() ? at<float>(f.st.comp, kStaminaWorking) : -1.0f, f.st.valid() ? f.st.max() : -1.0f,
                     f.st.valid() ? at<uint8_t>(f.st.comp, G.st_state) : 255, R.game_last, R.climb_state, R.swapped, C.normal.z,
                     g_max_wall_z, C.progress * 100, C.block_z);
            C.block_z = 2;
            log(buf);
            if (C.state != State::Idle) log(under_said(f));
            if (H.frames > 0 && H.rock)
            {
                snprintf(buf, sizeof buf, "hold climbing: %.2f ms looking, %.2f ms solving per frame over %d; %zu places known, %d traces so far, strain %.2f",
                         H.look_ms / H.frames, H.solve_ms / H.frames, H.frames, H.rock->disc_count(), H.rock->rays, H.c ? H.c->strain : 0.0);
                log(buf);
                if (H.c)
                {
                    const auto& L = H.c->limbs;
                    snprintf(buf, sizeof buf, "hold climbing: over the top %s%s; hands on rock tilted %.2f %.2f, %s %s; feet %s %s; the frame's normal up %.2f",
                             H.c->topping ? "under way" : "not started: ", H.c->topping ? "" : (*H.c->top_no ? H.c->top_no : "not asked"),
                             L[0].hold.n[1], L[1].hold.n[1], L[0].swinging ? "moving" : "held", L[1].swinging ? "moving" : "held",
                             L[2].swinging ? "moving" : "held", L[3].swinging ? "moving" : "held", H.c->F.n[1]);
                    log(buf);
                }
            }
            H.look_ms = H.solve_ms = 0, H.frames = 0;
        }
    }

    auto probe() -> std::string
    {
        if (!g_ready) return "not ready: " + g_status;
        auto engine = UObjectGlobals::FindFirstOf(STR("GameEngine"));
        if (!engine) return "no GameEngine";
        UObject* viewport = at<UObject*>(engine, G.engine_viewport);
        if (!viewport) return "no viewport";
        Call c(G.get_player_character);
        c.p<UObject*>(STR("WorldContextObject")) = viewport;
        c.run(G.statics);
        UObject* ch = c.p<UObject*>(STR("ReturnValue"));
        if (!ch) return "no player character";
        std::string out = "character " + std::string(ch->IsA(G.player_character) ? "on foot" : "(not DsPlayerCharacter)");
        UObject* cmc = at<UObject*>(ch, G.char_movement);
        UObject* pc = at<UObject*>(ch, G.pawn_controller);
        char buf[256];
        if (cmc)
        {
            snprintf(buf, sizeof buf, "; mode %u/%u", at<uint8_t>(cmc, G.cmc_mode), at<uint8_t>(cmc, G.cmc_custom));
            out += buf;
        }
        Stamina st = stamina_of(pc);
        if (st.valid())
        {
            snprintf(buf, sizeof buf, "; stamina %.2f/%.2f, action state %u", st.cur(), st.max(), at<uint8_t>(st.comp, G.st_state));
            out += buf;
        }
        else
            out += "; no stamina component";
        out += C.state != State::Idle ? "; climbing" : "; not climbing";
        if (st.valid())
        {
            out += "\n  stamina component 0xA0..0x11C as floats:";
            for (int o = 0xA0; o < 0x120; o += 4)
            {
                snprintf(buf, sizeof buf, "%s %X=%g", (o - 0xA0) % 32 == 0 ? "\n   " : "", o, at<float>(st.comp, o));
                out += buf;
            }
        }
        // The familiars' own climb limits, from any familiar movement component loaded right now.
        if (auto vmc = UObjectGlobals::FindFirstOf(STR("DVehicleMovementComponent")))
        {
            auto cls = vmc->GetClassPrivate();
            int a = offset_in(cls, STR("ClimbEnableAngle")), fwd = offset_in(cls, STR("ClimbSweepForwardDistance")),
                up = offset_in(cls, STR("ClimbSweepUpDistance")), down = offset_in(cls, STR("ClimbSweepDownDistance")),
                walk = offset_in(cls, STR("WalkableFloorAngle"));
            snprintf(buf, sizeof buf, "\n  familiar: ClimbEnableAngle %g, sweep forward %g up %g down %g, WalkableFloorAngle %g",
                     a < 0 ? -1.0f : at<float>(vmc, a), fwd < 0 ? -1.0f : at<float>(vmc, fwd), up < 0 ? -1.0f : at<float>(vmc, up),
                     down < 0 ? -1.0f : at<float>(vmc, down), walk < 0 ? -1.0f : at<float>(vmc, walk));
            out += buf;
        }
        else
            out += "\n  no familiar movement component loaded (summon a familiar, then probe again)";
        return out;
    }
} // namespace

class FreeClimbNative : public CppUserModBase
{
    std::vector<Hook::GlobalCallbackId> m_callbacks;

  public:
    FreeClimbNative() : CppUserModBase()
    {
        ModName = STR("FreeClimb");
        ModVersion = L"" FREECLIMB_VERSION;
        ModDescription = STR("Climb walls on foot, at the cost of stamina");
        ModAuthors = STR("FreeClimb");
    }

    // The climb state the mod keeps between frames, cleared when a map loads and when the mod is reloaded.
    static auto forget_climb() -> void
    {
        C.state = State::Idle;
        C.character = nullptr;
        R.character = nullptr, R.climb_state = 0;
        K = IKState{};
        H = HoldState{};
    }

    ~FreeClimbNative() override
    {
        for (auto id : m_callbacks) Hook::UnregisterCallback(id);
        if (g_state_detour) g_state_detour->unHook();
        // A hot reload (Ctrl+R) keeps this DLL loaded (see start_mod), so the next copy of the mod starts from these globals
        forget_climb();
    }

    auto on_unreal_init() -> void override
    {
        g_ready = setup();
        if (g_ready) setup_anim();
        if (g_ready)
            g_status = "ready";
        else
        {
            g_status = "missing from the game:";
            for (auto& m : g_missing) g_status += " " + std::string(m.begin(), m.end());
        }
        log(g_status);
        if (!g_ready) return;
        hook_state();
        find_play_action();
        log(g_state_status);
        m_callbacks.push_back(Hook::RegisterEngineTickPreCallback([](auto&, UEngine* engine, float dt, bool) { tick(engine, dt); },
                                            {false, false, STR("FreeClimb"), STR("Tick")}));
        if (G.skeletal_mesh && G.mesh_pp >= 0)
            m_callbacks.push_back(Hook::RegisterStaticConstructObjectPostCallback(
                    [](auto& data, const FStaticConstructObjectParameters& p) {
                        if (p.Class != G.skeletal_mesh) return;
                        UObject* o = data.GetCurrentResolvedReturnValue();
                        if (!o) return;
                        std::lock_guard<std::mutex> lock(g_ik_mutex);
                        if (g_ik_by_mesh.empty()) return;
                        auto it = g_ik_by_mesh.find(p.Name.ToString());
                        if (it != g_ik_by_mesh.end()) at<UClass*>(o, G.mesh_pp) = it->second;
                    },
                    {false, true, STR("FreeClimb"), STR("MeshIK")}));
        m_callbacks.push_back(Hook::RegisterLoadMapPreCallback(
                [](auto&, UEngine*, FWorldContext&, FURL, UPendingNetGame*, FString&) { forget_climb(); },
                {false, true, STR("FreeClimb"), STR("LoadMap")}));
    }

    auto on_lua_start(StringViewType mod_name,
                      LuaMadeSimple::Lua& lua,
                      LuaMadeSimple::Lua&,
                      LuaMadeSimple::Lua&,
                      LuaMadeSimple::Lua*) -> void override
    {
        if (mod_name != STR("FreeClimb")) return;
        lua.register_function("FC_Ready", [](const LuaMadeSimple::Lua& l) -> int {
            l.set_bool(g_ready);
            return 1;
        });
        lua.register_function("FC_Status", [](const LuaMadeSimple::Lua& l) -> int {
            l.set_string(g_status + "; " + g_state_status);
            return 1;
        });
        lua.register_function("FC_Set", [](const LuaMadeSimple::Lua& l) -> int {
            std::string name(l.get_string());
            double value = l.get_number();
            bool found = false;
            if (double* v = find_setting(name.c_str())) *v = value, found = true;
            l.set_bool(found);
            return 1;
        });
        lua.register_function("FC_Get", [](const LuaMadeSimple::Lua& l) -> int {
            std::string name(l.get_string());
            l.set_number(setting(name.c_str()));
            return 1;
        });
        lua.register_function("FC_Probe", [](const LuaMadeSimple::Lua& l) -> int {
            l.set_string(probe());
            return 1;
        });
    }
};

#define FREECLIMB_API __declspec(dllexport)
extern "C"
{
    FREECLIMB_API CppUserModBase* start_mod()
    {
        // Keep this DLL loaded until the game exits. UnregisterCallback only marks a callback invalid: UE4SS deletes it
        // later (its garbage collector, or the next registration on the same hook, e.g. by the reloaded mod), and
        // deleting it calls std::function code that lives in this DLL. If a hot reload had freed the DLL by then, that
        // call jumps into unmapped memory and the game crashes (UE4SS v4.0.0, crash in FCallbackIterationDataCommonImpl).
        // Pinned, a reload gets this same module back, and the code stays valid for as long as UE4SS holds callbacks.
        HMODULE self{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&start_mod), &self);
        return new FreeClimbNative();
    }

    FREECLIMB_API void uninstall_mod(CppUserModBase* mod)
    {
        delete mod;
    }
}
