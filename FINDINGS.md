# Free Climb: findings and how it works

Free Climb lets the player character climb walls and steep slopes on foot, without a familiar, at the cost of
stamina. This is the full record of what was learned building it: how stamina was made to behave, how the climbing
works, and how the animation and IK are done, including the dead ends.

Current state (2026-12-18): **v0.87**. Hold-based climbing (section 11): hands and feet stay where they were put, and
everything about the motion can be set in `settings.txt`. The older animation-led climbing of v0.61 was removed in
v0.87, with its Mixamo animations, limb tables and settings; sections 4 and 5 describe it as it was (the code is at
tag `v0.86`). A character whose bones can't be bound still climbs, unposed. Tested in game on Othello, Dana and Roxy (the cloth on
Lute, Cerese and Othello); the other characters only offline.

## Contents

1. [Layout and building](#1-layout-and-building)
2. [Stamina](#2-stamina)
3. [The climbing system](#3-the-climbing-system)
4. [Animation pipeline](#4-animation-pipeline)
5. [Animation and IK at runtime](#5-animation-and-ik-at-runtime)
6. [The test bench](#6-the-test-bench)
7. [Dead ends](#7-dead-ends)
8. [Crashes found](#8-crashes-found)
9. [Open issues and next steps](#9-open-issues-and-next-steps)
10. [The hold-based prototype](#10-the-hold-based-prototype)
11. [Hold-based climbing in the mod](#11-hold-based-climbing-in-the-mod-v070)

---

## 1. Layout and building

| Path | What |
|---|---|
| `FreeClimb/Scripts/main.lua` | UE4SS Lua part: the settings table, debug keys, F11 test bench trigger |
| `native/dllmain.cpp` | The C++ UE4SS mod: climbing, stamina hook, animation and IK driving, test bench |
| `native/solver.h`, `rock.h`, `climb_pose.h`, `hold_mode.h` | Hold-based climbing (section 11) |
| `native/test/` | Offline tests of it, no game needed: `run.sh pose`, `round`, `jump`, `rock`, `top` (the body over a ledge), `step` (the legs over a ledge), `ledge` (past ledges in mid-wall) |
| `prototype/` | The browser prototype it was ported from (section 10) |
| `native/CMakeLists.txt` | Builds `main.dll` against a RE-UE4SS checkout (v4.0.0, 30afe5ff) |
| `tools/install.ps1` | Copies the Lua script, `main.dll` and the pak into the game |
| `tools/anim/` | The animation pipeline (Blender, Unreal 5.3, pak). See section 4 |
| `tools/bench/` | The test bench: `run.sh`, `analyse.py`, `diag.py`, `redeploy.ps1`, `restore_game.ps1` |
| `research/` | `fn.py` (disassemble a whole function from `.pdata`), `sig.py` (unique byte pattern for a function) |
| `build_inputs/skeletons/` | The 41 player skeletons dumped from the paks (JSON), input to the animation build. Game data, so not in the repository |
| `build_output/` | The last built `main.dll`, `zz_FreeClimb-WindowsClient_P.pak`. Not in the repository |
| `DEVELOPMENT.md` | Older working notes (game internals as first found). This file supersedes it |

**Native part.** CMake with Visual Studio 2022's bundled cmake, config `Game__Shipping__Win64`, target
`FreeClimbNative`. MSBuild hits the 260-character path limit inside deep folders, so configure the build directory
somewhere short (such as `C:\fcb`; set `FC_BUILD_DIR` to it for `redeploy.ps1`). Then run:

```powershell
tools\install.ps1 -BuildDir <build dir>\Game__Shipping__Win64          # add -DebugKeys for F6/F7/F8/F11
```

The game must be closed to replace the DLL or the pak. `tools/bench/redeploy.ps1` does build, close, install and
relaunch in one go. `close_game.ps1` asks the game's window to close and never forces it (it copies the saves first, to Documents\DragonSword save backups): a killed game says
"the save file is corrupted, so a backup file is being loaded" on the next start.

**Animation pak.** Run `tools/anim/build.ps1` (section 4). Its output lands in `%TEMP%\claude\FreeClimbAnim`, where
`install.ps1` picks it up. A copy of the last build is in `build_output/`.

**Settings for players.** `Mods\FreeClimb\settings.txt` (section 11). What follows is for development.

**Settings.** Defaults are in the table at the top of `native/dllmain.cpp`. The Lua `CONFIG` table overrides them
(hold climbing takes its speed from `settings.txt`; `ClimbSpeed` is for a character that can't be posed). With debug on, a file `Mods\FreeClimb\tune.txt` (`Name = value` lines) is
re-read every 0.5 s, so settings can be changed while the game runs.

**Debug keys** (install with `-DebugKeys`): F6 probe (movement mode, stamina, familiar limits), F7 climbing on/off,
F10 the mod's animation layer on/off, F11 test bench.

---

## 2. Stamina

### The answer: stamina is computed on the client

Everything about stamina that matters happens in the client's `UDsStaminaComponent`
(`ADsPlayerController.StaminaComponent`). The built-in server does **not** charge stamina offline. Diagnostic hooks
on its action state machine and stamina code never fired, not even for a dodge that cost stamina.

Component layout (Dec 10 build, image base `0x140000000`):

| Offset | Field |
|---|---|
| `0xAC` | `CurrentCharacterStamina_SyncValue`: what the HUD shows |
| `0xB0` | Working stamina (not reflected). Every frame the tick drains or heals this |
| `0x100` | Float threshold (20): the tick copies `0xB0` to `0xAC` only when they differ by more than this, so the bar moves in 20-point steps |
| `0xDB` | `CurActionStateType` (`EActionStateType`) |
| `0xE0` / `0xE8` | Character stamina rows: TArray of 12-byte rows (+1 action state, +2 type 1 USE / 2 HEAL / 3 BYPASS, +4 LoopStamina, +8 OnceStamina). The client copy of `CharacterStaminaData` |
| `0xF0` / `0xF8` | Familiar rows |

The table **already has on-foot climbing costs** that nothing ever used: CLIMB (7) 8/s, CLIMB_STAND (6) 0/s (and no
healing), CLIMB_JUMP (8) 16 once. Max stamina is 240 for characters, 330 for familiars.

Code path: tick `0x14459d040` → `0x1445a3b90` → `0x1445a33d0` (character): for a USE row,
`0xB0 -= Loop * (1 - modifier) * dt`; HEAL is in `0x1445a3620`.

### Why climbing never cost anything

While climbing, the game keeps setting the action state to MOVE (2) or STAND (1). Both are HEAL rows, so stamina
went up.

### The fix: hook SetActionState

`SetActionState(component, character, state)` at `0x14458e700` ignores 0 and SWIM_DIE, sets `0xDB`, then
`0x1445a3950` charges the new row's OnceStamina. It's bound as a delegate (reference at `0x144575ef2`).

The mod finds it by a byte pattern of its first 31 bytes (exactly one match in the exe) and hooks it:

- While climbing, whatever state the game sets becomes CLIMB (moving) or CLIMB_STAND (still).
- A climb jump sets CLIMB_JUMP, which charges 16 once.
- When the climb ends, the mod sets FALLING or STAND, so normal healing resumes.

The game's own tick then charges stamina from its own table: the HUD, sprinting and dodging all follow, with no
writes to stamina values. Measured in game: 8/s while climbing, about 19 in the second with a climb jump.
`StaminaMode` 0 makes climbing free. Grabbing a wall needs `StaminaToStart` (12), and running out drops you.

If a game update breaks the pattern, the log says so, and climbing still works, but for free.

### Dead ends on the way (in order)

1. **Writing `0xAC`** (the HUD value): the tick and server corrections overwrite it.
2. **Writing `0xB0`** on a guess: it looked unchanged because the overlay below kept masking it.
3. **A climbing pool of the mod's own, shown in place of the game's value:** the HUD doesn't follow it, sprint
   checks ignore it, and its refill logic fought the game's corrections (the bar dropped back to 0 out of climbing).
4. **`DsCheatManager:SetStamina`** (the mod creates the cheat manager, which shipping builds don't spawn): does
   nothing in the shipping build.
5. **Reporting climbing to the built-in server** through `0x145f32ae0` → `GC2WS_BEGIN_ACTION_NTY`. Offline the
   server only takes the position from it. Online it would refuse anyway: the climb check `0x1464f5870` returns
   `ACTION_ERR_ACTOR_NOT_RIDE_VEHICLE_STATE` unless you're riding a familiar.
6. **Reporting SWIM_STAND / SWIM_BOOST instead:** same as 5, the server isn't where stamina is spent.

Protocol facts from the Auto Clear research (`research/proto` there): `WS2GC_SEND_STAMINA_DATA` and `STAMINA_INFO`
exist, but offline they don't drive the bar.

---

## 3. The climbing system

All of it runs in `UEngine::Tick`'s pre-callback, on the game thread, through reflected functions and fields
found by name. The only byte pattern is the stamina hook (section 2).

### Each frame

- `GameplayStatics:GetPlayerCharacter`. Only a `DsPlayerCharacter` climbs, never a mount.
- Input is read raw (`IsInputKeyDown` W/A/S/D, `GetInputAnalogKeyState` Gamepad_LeftX/Y) and turned
  camera-relative with the control rotation.
- Walls are traced with `KismetSystemLibrary:LineTraceSingleForObjects` against WorldStatic, plus WorldDynamic with
  `IncludeDynamic`.

### What counts as a wall

- The game has three slope bands (from `UDBaseCharacterMovementComponent`). Above each band it cuts uphill walking
  speed: 90% above 20°, 85% above 30°, 75% above 40°, and nothing over about 51° can be walked up at all.
- A surface is a wall when the character can't walk on it (`MaxWallNormalZ` -1 = read the game's walkable angle at
  runtime), or the game cuts uphill speed to `UphillLimit` (35%) or less.
- That removed a band where a slope was "walkable" but couldn't be walked up, and so could neither be walked nor
  climbed.
- Overhangs up to about 65° past vertical (`MinWallNormalZ` -0.9) are climbable.
- For comparison, familiars climb anything steeper than 40° (`ClimbEnableAngle` 40), with a 250 cm forward sweep.

### Grabbing

- **In the air:** jump into a wall.
- **From the ground:** push into it for `AttachDelay` (0.2 s), within `ReachDistance` (45 cm) past the capsule. Only with
  `GrabByWalking = 1` since v0.89: running into a wall by chance started climbs nobody meant (the user). With 0 the
  checks still run, and the log says when a wall would have been taken (`only by jumping at it`).
- **Head-height check:** the wall must also be there at head height, so low obstacles stay with the game's own
  vaulting. On a slope that leans back, the head check reaches further by how much the slope leans back over that
  height; without that, 50–60° slopes were mistaken for low obstacles.
- **The slope underfoot:** standing on a slope that counts as a wall and pushing uphill also grabs it.
- **Short climbs:** a grab followed instantly by a drop is avoided by checking the wall from the same point the
  climb follows it from.

### While climbing

- **Movement:** `SetMovementMode(None)`, then the mod moves the character itself with sweeping
  `K2_SetActorLocation` along the wall. Up and down it goes `ClimbTempo` (1.45) times the speed of the character's own
  climbing animation: 100 cm/s for Othello, 74 for Dana. Sideways is `ClimbSideSpeed` (95), but never faster than up.
- **Orientation:** the body faces the wall and, with `TiltToWall`, leans parallel to it (needed for overhangs).
- **Capsule:** shrunk to `ClimbRadius` (14 cm) so the body sits against the rock. The default capsule held the body
  about 40 cm out, with the arms and legs stretched to reach. `WallGap` (8 cm) is the space kept between capsule and
  rock.
- **Wall direction:** traced at five points around the body (centre, above, below, left, right), and the normals
  are averaged. The point in the direction of travel counts double and the ones behind count half, so the body turns
  toward the face it's heading for. A single trace flipped between the two faces of a crease and got stuck there.
- **Blocked moves:** a move that gets under a quarter of the way for 0.1–0.15 s is examined:
  - walkable ground while climbing up: step onto it;
  - another climbable face: it becomes the wall at once, and the body backs 8 cm out of the crease;
  - anything else: ease 6 cm off the wall and over the lip.
  - For 0.35 s after either of the last two the body keeps 8 cm further out (`C.clear`). Pulled back in at once, a
    climb slower than about 180 cm/s hung on a small lip for good.

### Leaving the wall

- **Over the top:** before moving you over, the mod looks down from above and beyond the edge at three distances
  for standable ground. Five points (centre plus four a body's width around it) must all be walkable and within
  25 cm in height. Single-point checks put the character on rock tips and the tops of steep slopes, and it slid off.
  If there's nowhere to stand, you keep climbing. Climbing over is animated over 0.8 s (`MantleTime`).
- **Flattening out:** you stand up only where the rock all around is truly walkable (normal z ≥ the game's walkable
  limit, 0.63). A small ledge in a steep face counts as wall, and a near-walkable 54° slope too: standing up there
  made the character slide off.
- **Letting go:** X or gamepad B. The body steps out from the wall before the normal capsule size comes back, so it
  doesn't start inside the rock.
- **Jumping:** a climb jump (with `HoldClimbing`: section 11, the old climbing: `ClimbJumpSpeed` 520 for 0.35 s) moves you quickly up the wall; holding back while
  jumping pushes off it.
- **Other ways out:** running out of stamina, running out of wall, or the game changing the movement mode (a hit, a
  cutscene) ends the climb. `RegrabDelay` (0.5 s) stops an instant regrab, except right after climbing over,
  where a regrab is allowed at once in case the ground gives way.

---

## 4. Animation pipeline

> **Since v0.87** the pak holds only the `FC_IK` blueprint for each skeleton (22 "modify bone" nodes): steps 1, 2,
> the blueprint part of 4, and 5 below. The Mixamo animations, the retarget (step 3), the limb tables and `-Animated`
> are gone, with `retarget_blender.py`, `import_anim.py` and `retarget.py`. The rest of this section is the record of
> how the animations of v0.61 were made.

### Why custom animations

The game has no on-foot climbing animation:
- The rider climb animations (`*/Vehicle/ride*_climb_*`) are poses for sitting on a climbing mount.
- The parkour vaults (`ch_*_parkour_*`) were tried as a held pose and as the climb over the top. They played fine
  but looked nothing like climbing.

Familiar climbing itself is native code tied to the mount's movement component (`UDVehicleMovementComponent`),
which reads fields the player's component doesn't have. So reusing it was ruled out, and a mount's riding
animation wouldn't suit the player anyway.

### The source animations: Mixamo

Free, from mixamo.com, downloaded to `%USERPROFILE%\Downloads\Mixamo` (FBX Binary, 30 fps, In Place). Skins
included are fine: only the animation is used. Used now:
- `Climbing Up Wall` → `FC_ClimbUp`: the climbing loop, played backwards for climbing down.
- `Braced Hang Shimmy` → `FC_ShimmyL`, and `Braced Hang Shimmy (1)` → `FC_ShimmyR`.

Choose braced hangs, with feet on the wall, not free hangs from a bar. Mixamo's license allows using them in your
own projects. Shipping them baked into a mod pak is common practice, but don't pass the raw FBX files around.

Downloaded but unused: Climbing Down Wall, hanging idles, climbing to the top, drops. `Climbing Down Wall` is the
obvious fix for climbing down (section 9).

### Steps (`tools/anim/build.ps1`)

1. **Skeletons from the paks.**
   - `read_skeletons.py` reads the `*_Skeleton` assets, extracted with English VO's `paktool.ps1`, and writes each
     one's bones, hierarchy and rest pose as JSON (`build_inputs/skeletons/`).
   - There are 41 player skeletons. All share the same core bone names (UE mannequin style: `pelvis`, `spine_01..03`,
     `clavicle_l`, `upperarm_l`, `thigh_l`, `calf_l`, `foot_l`, ...), with different proportions and heights.
   - The skeletons can also be dumped live from the mod, but this needs every character unlocked; reading the paks
     doesn't.
2. **Blender: rebuild the skeleton.** `build_skeleton_fbx.py` (+ `fcskel.py`) makes an armature matching the game
   skeleton exactly and exports FBX.
3. **Blender: retarget.** `retarget_blender.py` maps Mixamo bones to the game bones:
   - Each mapped bone follows its Mixamo counterpart's **world rotation** from the source rest pose. The game
     skeletons rest in an A-pose and Mixamo in a T-pose, so each target bone's rest rotation is first aligned to
     where the Mixamo bone points.
   - The pelvis moves like the Mixamo hips, scaled by hip height. That's how one animation fits every character
     height.
   - The hips are centred sideways: the Mixamo loop held them about 15 cm off-centre, which made the left and right
     reaches uneven.
   - Unmapped bones (twists, hair, accessories) keep their rest pose.
   - Besides the FBX, it writes a **limb table** per animation (`<anim>.limbs.txt`). Each frame (30 fps) holds the
     component-space positions of the hands, feet, lowerarms, calves and thighs. The mod reads these to know where
     each limb is at any animation time, without evaluating the animation itself.
   - An experiment that's off by default: `FC_LEG_SHIFT` shifts the climbing loop's hips and legs by a fraction of
     the loop (section 7).
4. **Unreal 5.3.2, headless** (`tools/anim/ue.ps1`, project `tools/anim/project/FCAnim.uproject`, the engine from
   the English VO setup at `~/Epic Games/UE_5.3`). Python scripts in `project/Scripts` import the skeleton and the
   animations (`import_skeleton.py`, `import_anim.py`), verify them against the retarget's `check.json`, and build:
   - **`FC_IK`**, an animation blueprint for the mesh's **post-process** slot, made by the editor plugin
     `tools/anim/plugin/FCAnimTools` (C++, `UFCAnimToolsLibrary::BuildClimbIK`). Unreal's Python API can't build
     anim graphs. The graph:
     - plays the input pose;
     - blends in the climbing loop and the two shimmies by variables (time, weight, side time, side weight, side
       direction);
     - runs a two-bone IK node per hand and foot (target and joint in world space, alpha starting at 0);
     - runs an IK Rig node (`FC_LegRig`) for the legs.
   - **`FC_LegRig`**, an IK Rig (`BuildLegRig`): a full-body solver (PBIK) for the legs with one-way knees (preferred
     angles) and ankles held within ±20° of the animation, so the feet turn with the shins. Goals are
     `fc_foot_l` / `fc_foot_r`.
   - Building the plugin needs a workaround: the installed UE 5.3 toolchain is pinned to work with the newer Visual
     Studio (`build_plugin.ps1`).
5. **Cook and pak.** Cooked with the 5.3 editor, then packed with English VO's `pakwriter.py` into
   `zz_FreeClimb-WindowsClient_P.pak` (under `/Game/FreeClimb/<skeleton>/`).

```powershell
tools\anim\build.ps1 -Skeletons ch_dana_mesh_body_Skeleton,ch_othello_mesh_body_Skeleton   # default: all skeletons
```

`FC_IK` also has 22 "modify bone" nodes for the hold-based climbing (section 11), and is built for 40 skeletons. Only
Dana and Othello have the animations of v0.61 (`-Animated`; about 3 minutes per skeleton).

---

## 5. Animation and IK at runtime

> **Removed in v0.87**, except for attaching the blueprint and the parkour animation over the top. Kept as the record
> of the animation-led climbing of v0.61.

### Loading and attaching

- **Loading.** The mod loads its assets from the pak with `AssetRegistryHelpers` / `LoadAsset_Blocking`. That works
  even though the game's asset registry doesn't list them.
- **Keep loaded assets referenced.** Nothing in the game references them, so the garbage collector freed the
  climbing animation and the next replay read freed memory, a crash. The mod now holds them.
- **Montages are a fallback only.** First attempt: play the climb as a dynamic montage in the `FullBody` slot. The
  game's own action-state changes (every few seconds) interrupted it, and the pose rocked back and forth while
  hanging still.
- **The post-process slot is the main route.**
  - Body meshes don't use it (only faces do, for lip sync), so FC_IK goes there and runs after the game's animation.
    Nothing in the game can interrupt it.
  - Setting `PostProcessAnimBlueprint` on the mesh asset only takes effect when a character spawns. Switching party
    members doesn't respawn anyone.
  - So the mod creates the post-process instance on the live mesh itself and toggles the mesh's
    `bDisablePostProcessBlueprint` off and on, the engine's own init path.
  - A full animation reset (`InitAnim`) was avoided: the game links a physics layer
    (`DsAnimLayerInterface_Physics`), and a reset could break it.
- **Driving it.** The mod writes the blueprint's variables (climb time and weight; shimmy time, weight and
  direction) and the IK nodes' fields directly.
  - Fields are found by name, case-insensitively: the reflected field is `alpha`, not `Alpha`. An early
    case-sensitive lookup bound nothing, so the nodes stayed at full strength with their targets at the world origin:
    a splayed pose and a crash.
  - The leg rig's goals live in a TArray inside the node. Its memory is looked up again on every use, because the
    game can rebuild it (a teleport did, and the stale pointer crashed).

### What v0.61 fixed

Found by comparing the limb tables with the bench recordings:
- **Playback far too fast.** The loop follows the distance climbed, and the clip only covers 51 cm/s on Dana and 69 on
  Othello. At `ClimbSpeed = 180` it played 3.5x and 2.6x too fast: a hand reach took 0.15 s and the hips swung 40 cm
  at 1.3 Hz. Speed is now a tempo (`ClimbTempo`), the same playback pace for everyone. **43 of the 45 bench runs before
  this were at 180**, so the looks rejected in section 7 were mostly judged at that pace.
- **Limbs took hold short.** The target smoothing (25/s) trailed a fast reach by 20 cm or more. The target is now
  carried along with the animation's own movement, and only the corrections are smoothed.
- **Planted feet floated 8 cm.** A foot was pinned while still `IKFootLiftOff` off the rock (bench: 20.0 cm from the
  rock, not 12). It is now pinned on the rock.
- **Shimmy body and hands out of step.** The hands step every `ShimmyStride` (90 cm), but the body clip ran by its own
  feet, one loop per 43-59 cm (bench: hips 1.61 Hz, hands 1.05 Hz). It now runs one loop per stride, `ShimmyPhase`
  (0.14) behind the hands.
- **Snapping across on diagonals.** A hand let go of far behind the body crossed in about 5 frames (18.6 m/s). It now
  gathers speed over the reach (7.3 m/s at most).
- **Feet stuck to the wall after a climb.** The blend-out lowered the hands' IK but not the leg rig's.

### The climbing loop (`Gait = 0`, the current mode)

**Loop speed follows the movement.** The loop advances by the distance the body actually moved along the wall,
divided by the speed the animation's gripping limbs push the body (measured from the limb tables). Planted hands and
feet then stay put while the body passes them. Going down, the loop plays backwards. When still, it holds.

**Choosing the gait.** Mostly up or down plays the climbing loop; mostly sideways plays the shimmy. Only one plays
at a time (they put limbs in different places, and blends stretched them), with a little hysteresis around 45° so
the gait doesn't flicker.

**Each limb's target, per frame.**
- The base spot is the limb table's position at the current loop time, through the mesh's component-to-world
  transform.
- **Hands:** pulled toward shoulder width (`IKHandSpread` 17 cm, `IKHandNarrow` 0.8). The animation's hands were
  wide, like a wide-grip pull-up.
- **Feet:** raised toward the hips (`IKFootLift` 22 cm) and pulled toward the middle (`IKFootNarrow` 0.3), which
  bends the legs (from the Genshin reference). Feet are found on the rock from the wall surface, so they never float.
- **Diagonals:** hands are shifted toward the side of travel by up to `DiagReach` (50 cm), scaled by how much of the
  climb is sideways and eased. Feet get 60% of that. Without this, the hands reached straight up on a diagonal.
- **Reaching the rock:** a trace along the wall normal, within `IKReach` (45 cm). Hands sit `IKHandGap` (4 cm) off
  the rock, feet `IKFootGap` (12 cm).

**Planting.**
- While the table marks a limb as gripping, it is pinned where it took hold.
- **Re-planting:** a pinned limb lets go and re-plants once it's too far from its animated spot, or drifts sideways:
  hands after 20 cm (`IKSideSlip`); feet after falling 30 cm behind or 15 cm sideways (`IKFootSlip`).
- **Reach limits:** a foot stays within `IKLegMax` (85%) of the leg's length from the hip, and a hand within
  `IKArmMax` (85%) of the arm's length from the shoulder. A limb past its limit slides along the rock toward the
  reachable circle and lets go, instead of being dragged straight. The arm limit fixed the straight arms when
  climbing down, where a hand grips near the shoulder and the body moves away from it.

**Joints.**
- **Elbows** aim 45 cm below the hand, `IKElbowOut` (30 cm) out to their own side, and 8 cm off the rock. Aiming
  them straight out from the wall folded them backwards on low reaches.
- **Legs** go through the full-body leg rig (`LegSolver` 1): the knees only hinge forward, and the ankles follow
  the shins. With the two-bone node (`LegSolver` 0), knees aim from the animated knee, 15 cm toward the rock and
  10 cm out (`IKKneeIn`, `IKKneeOut`). Every other aim tried folded a knee backwards somewhere.

**Shimmy.** The hands go hand over hand on fixed holds along the wall:
- The leading hand reaches a stride ahead (`ShimmyStride` 90 cm) in the first 40% of the step. The trailing hand
  then comes over to `ShimmyHandGap` (35 cm) from it.
- The steps are timed from the sideways distance actually travelled, summed frame by frame. Projecting the world
  position onto the wall direction jumped by metres far from the world origin and made the limbs twitch.
- Each foot steps just after its own hand, so hands and feet open wide together and gather together: three points
  on the rock at a time. Feet gather to `ShimmyFootGap` (30 cm) apart.

---

## 6. The test bench

The bench records a climb in game and scores it, so changes can be compared without playing the opening each time.

**Running it.** F11, or a file `Mods\FreeClimb\bench.go`, starts it. The bench:
1. teleports to a saved home spot (`bench/home.txt`: position and facing);
2. walks into the wall itself (fake key input doesn't move the character);
3. climbs a fixed 24-second route with no player input: still, up, up-right, right, down-left, down, up-left, left,
   still. Climbing is free while it runs (`BenchFreeStamina`).

**What it records.** Every frame, to `Mods\FreeClimb\bench\run_N.csv`:
- input, climb state, location, wall normal, capsule radius;
- the rock distance behind the capsule;
- the IK targets, and which limbs are moving;
- the world positions of 21 bones.

The header records all settings.

**Tools** (`tools/bench/`):
- **`run.sh <label> [Setting = value ...]`** writes `tune.txt`, starts the bench, waits for it to finish (it counts
  "bench: finished" lines in the log), copies the CSV and runs the analysis.
- **`analyse.py`** scores each segment:
  - body sway, bob, in/out movement, shoulder roll and tilt;
  - planted-limb drift (meaningful only in the procedural gait, which reports planting);
  - jerk, leg and arm stretch, knee and elbow angles;
  - reversed knees and elbows pointing away from the wall;
  - points inside the rock, knees in the rock, thigh splay, crossed feet.

  It also draws stick-figure sheets, seen from the side and facing the wall, and prints a one-line `SUMMARY`.
- **`diag.py`** shows per-limb drift, target movement, how far each bone misses its target, and step counts.
- **`redeploy.ps1`** builds, force-closes the game, installs, relaunches and restores the window.
- **`restore_game.ps1`**: the game starts minimized; this brings it forward.

**Getting into the world by computer use** (1456×819 coordinates): OK on the "save corrupted" notice (732, 500),
wait 5 s; title screen (728, 655), wait 4 s; Continue (736, 576), wait 25 s.

**Build folder.** It must be configured from this project's `native` folder; `redeploy.ps1` checks. The one used up to
v0.60 pointed at a scratch copy of the source, so edits made here would not have been built.

**For the hold-based climbing:** `holds.py run.csv` compares the drawn hands and feet with their holds. The setting
`BenchPlan` picks the route (0 every direction, 1 up and over the top, 2 jumps, 3 stop and go, 4 hang still for a minute), and `BenchCam` turns the
camera by that many degrees from looking straight at the wall (60-75 gives a side view). Both go in `tune.txt`. Since
v0.70 the bones are read before the character is moved; before that they lagged a frame behind (0.6 cm at 90 cm/s).

**Lesson.** The numbers caught real bugs: knees in the rock, crossed feet, stretched arms, the stale-recording bug.
They did not predict whether something *looks* right. Several changes that scored better looked worse in game. Use
the bench for regressions and the stick figures for a first look, but judge the look in game.

---

## 7. Dead ends

Each was tried in game and rejected. They're kept in the code behind settings where cheap.

- **The game's own animations** (parkour vaults, rider climbs): they play fine but don't look like climbing.
- **Reusing familiar climbing** with an invisible mount: the riding animation doesn't suit it, and the mount's code
  isn't usable on the player.
- **A procedural gait** (`Gait = 1`): the mod picks every hold and step order in any direction, and the animation
  only supplies a held posture.
  - The body looked robotic and stiff, and the limbs springy.
  - Body sway tuned on the bench was either too much or too little.
  - Knee aiming never looked right: thighs splayed 180° flat along the wall, or knees pointed straight into the
    rock.
  - Explicit knee splay angles (`KneeMode` 3, `KneeSplay`, 30–60°, with a rock-clearance check) scored well but
    looked wrong.
- **Rolling the body toward diagonals** (`DiagRoll`): the vertical climb played with the body rolled 45° (then 20°)
  toward the direction of travel. Any roll looked odd.
- **Running the feet ahead of the arms** (`FootLead`) to pair each hand with the opposite leg: the IK feet fought the
  animation's legs, and the legs barely moved.
- **Shifting the climbing loop's leg keyframes half a loop** in the retarget (`FC_LEG_SHIFT`), to the same end:
  - Legs only: the hips' sway belongs to the legs' motion, so the feet swung into each other's lanes.
  - Legs with the hips: coherent in the numbers, but still didn't look right.
  - The real fix for that pairing is likely an animation that already has it (section 9).
- **The two-bone knee aim variants** (`KneeMode` 1, aims from the leg's middle or the foot): knees folded backwards
  whenever a foot was high.

---

## 8. Crashes found

- **Stale leg-rig goal pointer** (fixed in v0.50): ending a climb in the same frame as a teleport wrote to the rig's
  goal array after the game had rebuilt it. Now looked up on every use.
- **Garbage-collected climbing animation** (fixed in v0.11.1): see section 5.
- **IK nodes left at full strength** (fixed in v0.12.2): the case-sensitive field lookup, see section 5.
- **Not Free Climb:** twice the game crashed while loading, inside UE4SS's Lua side (a hook reading an object no
  longer valid on a loading thread). Free Climb's Lua part only sets keys, so the cause is likely another Lua mod
  (Auto Clear's Blueprint hooks, or the Lua timers in English VO and Sprint Jump Momentum). UE4SS overwrites its
  log on the next start, so save `UE4SS.log` before relaunching to find out which.

Crash dumps are in `DS\Saved\Crashes`. `cdb.exe` from the Windows Kits with the build directory as symbol path
gives Free Climb's frames by name: `cdb -z UEMinidump.dmp -y <build dir> -c ".ecxr; kn 20; q"`.

---

## 9. Open issues and next steps

**Hold-based climbing (the current mode)**
- Only Othello and Dana are tested in game (her skirt sits fine over a raised knee); the others only offline.
- Fingers keep the pose of the game's animation; they don't grip.
- Ledges still jolt some characters offline (worst 49 g, Jerome).

**Animation-led climbing (v0.61, `HoldClimbing = 0`)**
- **Climbing down** plays the climb-up loop backwards. The arm limit helps, but the downloaded
  `Climbing Down Wall` would be the proper fix. That needs a third clip in FC_IK (plugin change) and a gait switch
  in the mod.
- **Hand/leg pairing** (judge again at the v0.61 speed first; the clip moves opposite hand and foot together, a normal
  climbing rhythm): in the Mixamo loop, a hand reaches while the *same-side* leg pushes. The goal is the
  opposite leg. The leg-shift attempts didn't work (section 7). A climbing animation that already has that rhythm
  would fix it at the source.
- **Diagonals** snap to the closer gait, with the hands reaching sideways. In the v0.61 bench the hands are planted only
  10-40% of the time on them (about 70% straight up): they slide along the rock. A proper fix would be dedicated diagonal
  animations: a paid 8-direction climbing pack, after checking its license allows redistribution in a mod pak.
- **Climbing over the top:** a plain 0.8 s move, not animated yet. Candidates: Mixamo `Climbing To Top` or
  `Braced Hang To Crouch`.
- **Hang idle:** when still, the climbing loop just holds a frame.
- **Shins in the rock:** on bumpy rock a shin can pass into it. A trace along each leg could pull it back.

**Release**
- ~~Decide what climbing does with attacks and dodges~~ They don't happen on the wall (the user, v0.83).
- The running sound still played while climbing (the user, v0.83). Should be gone with v0.84; not confirmed by ear yet.
- ~~Invisible walls~~ Not climbed since v0.85 (`sight.h`). Things that shouldn't be climbable, though drawn: still open.
- Use the game's key bindings instead of the fixed X / B.
- Install without `-DebugKeys`, and package a release zip like the other mods. Check first that the pak may be shared:
  it holds retargeted Mixamo animations (only `HoldClimbing = 0` uses them).

## 10. The hold-based prototype

`prototype/index.html` is a browser page (open it directly, or serve the folder) where a stick figure with the real
proportions of any character climbs a bumpy wall. It exists to judge the motion before porting anything.

- `solver.js` is the logic only, meant to be ported to `dllmain.cpp`. `rigs.js` comes from `tools/anim/rig_dims.py`.
  `probe.js` holds the checks: load it in the page's console, then `probe()`, or `sheet(...)` for a contact sheet.
- Rule: **a planted hand or foot never moves.** Input only decides where the next free limb goes, and the body's pose
  is worked out from the holds. There are no gaits, so a change of direction keeps every current hold.
- All lengths are shares of the arm or leg. (v0.61 uses fixed cm: a leading shimmy hand aims 72 cm out, and Dana
  reaches about 47. That is why she looks worse than Othello.)
- Why the old `Gait = 1` looked robotic although its holds were fixed: the hips played the same 24 x 27 cm wobble in
  every direction, unrelated to the limbs, and at 180 cm/s each step took 0.20-0.26 s.
- **Keep the body well away from the wall** (hips 0.55 leg lengths, chest 0.78 arm lengths). At 0.3 and 0.5 it looked
  like a spider: there is no room for a bent knee in front of the body, so the rock forces it sideways. Turning the
  knee angle alone changed nothing (sideways knee offset 0.33 of the leg either way); distance cut it to 0.14, and the
  elbows from 0.33 to 0.16. It also halved the joint flicks. `splay()` in `probe.js` measures this.
- **Slopes** (`Slope` slider, and `Changing slopes`: a wall bending 90 > 70 > 55 > 45 > 75 > 95 > 110 > 125 degrees
  from level). The gait is the same everywhere; `posture()` shifts a few distances:
  - ramps (below about 78): hands lower, body over the feet, 25% quicker. Heels stay level behind the toes;
  - overhangs (above about 95): hips hang out and the chest is pulled in, so the torso ends up near vertical; feet
    higher and wider, up to 40% slower, and one limb at a time so that three always hold;
  - past `Steepest climbable` (140, was 130 until 18 Dec 2026): holds on and can climb down, but goes no further. The mod's limit today is 155
    (`MinWallNormalZ` -0.9); 140 is about -0.77.
    The stop is sharp (full speed up to the limit, none a degree past it). It used to fade from 4 degrees before
    to 2 past, down to an eighth of the speed: on rock leaning 128 to 131 that was a crawl at 14 cm/s, taken for slow
    motion, at the full cost in stamina until she fell. Held at the limit she now costs what hanging does.
- **Found on a tower's stonework (18 Dec 2026), all three seen in game:**
  - *A wall that leans back couldn't be grabbed.* The grab looks for the wall with a line forward from the chest; with
    the feet against a slope of 60 degrees the rock is 82 cm away there, past the reach of 73. It now also looks from
    the middle of the capsule's round bottom, where it touches. Slopes of about 55 to 65 degrees were affected.
  - *A top of laid stone wasn't climbed onto.* The move over the top wanted level ground at five spots within 25 cm of
    each other; blocks 22 cm high and their upright faces failed it, depending on where the hands landed. Now only
    the two spots where the body comes up must be level; further in and to the sides a step of up to 0.35 leg counts
    as ground. A low step further in is no longer taken for a wall behind a narrow ledge, and with both hands
    already flat and a step right behind them she stands where the hands are.
  - *Two courses of stone jutting 47 cm out, one above the other:* she squats on the first lip with the feet at hip
    height for 2 to 4 s (the prototype shows it too: scene 5). Open. Tried and dropped: a jump of her own when stuck
    (never fires in the prototype at 1 s, slows the climb at 0.6 s), and feet preferring ledge tops (the hands are on
    the top the feet would want).
  - *Two faults of the pose, seen in the prototype on those scenes.* Going over the top the chest leans up to 69
    degrees forward, tuned on upright walls; coming up a slope the hips are low over the ground and the face went
    into it. The lean now gives way until chest and head are clear. And a knee is aimed up and into the wall: with a
    foot on a lip straight in front of the hip the thigh pointed up along the chest. A thigh now keeps 60 degrees from
    the chest, the knee opening to the side (thigh past that limit: 14.3% of leg time to 1.5% on the two courses).
  - *Feet at a ledge, and a blink.* A foot's place was limited to 0.3 leg below where the hips would be when it
    lands; near a ledge the body slows and never gets there, so the foot landed at hip height. At an edge it is now
    also 0.3 leg below where the hips are, and a foot may step 0.4 leg there (was 0.6: with the new limit alone feet
    waited for a step big enough and one character no longer got up). 40 characters: crawling on the ledge scene
    1.4 to 0.7 s, a foot at hip height 3.0 to 2.4 s; the feet stand wider at times. On a course that juts out a foot
    on the lip near hip height stays: the wall below is out of a leg's reach once the hips are round the lip.
    The blink: a swinging hand or foot is pushed off the nearest rock, and at a sharp corner the nearest face changes
    between two frames (up to half a limb in one frame). The push is eased (rate 20); such frames about halved.
  - **Tools from this, for a wall that won't be grabbed or a top that won't be climbed** (all need `Debug = 1`):
    - The log says which check refused a grab (`no grab (at the chest)` and so on, twice a second while pushing),
      followed by what is in front of the character at head, chest and foot height: the distance and the normal's z
      as the climbing sees it (`seen`, only what is drawn) and as the game's collision has it (`simple`).
      `seen` further than `simple`: the collision stands in front of the drawn wall. Near at the head and far at the
      chest: an overhang. Near at the feet only: a wall that leans back.
    - Once a second while climbing, why the move over the top hasn't started.
    - After those, `in the way, of any kind`: what a capsule the character's size meets along the push, of every
      collision type, but only what blocks characters (with its type and the point hit).
    - An empty file `depth.go` in the mod's folder, while climbing (`depth.h`): how far the drawn wall is from its
      collision. A camera of the mod's own, 1 m out, draws only the thing held (64 x 64, depth); each pixel is set
      against the climbing's line along the same ray, into `depth_profile.txt` (cm, every 4th pixel). Costs nothing
      unless asked: 0.2 ms to draw and 2.6 to 2.9 ms to read back (18 to 100 ms the first time in a session).
    - An empty file `sight.go` in the mod's folder lists the components the climbing refuses nearby and writes
      `rock_profile.txt`: a cut through the rock in front of the character, every 5 cm, seen and simple. Climbing, it
      looks into the wall; on foot, the way last pushed. Scenes 4 and 5 of the prototype are built from two such cuts.
  - *An overhang jumped at wasn't grabbed.* At 132 to 139 degrees the rock was 32 cm from the head, 86 to 115 cm from
    the chest and further from the feet: past the reach of 81 at both heights looked at, so the head hit it and she
    bounced off (from the base it worked). The grab now also looks at head height, and takes that only where the
    rock leans over (normal z under -0.2), so not a lintel or a beam. Seen working in game.
  - *Pushing an object started a climb (v0.86).* Pushing is walking into the thing, which is also how a wall is
    grabbed. The game's push mode isn't an action state (`EActionStateType`): it is the anim instance's `ActionState`
    (`DENM_ActionState`: 12 pushing a prop, 13 to 16 carrying one, 17 escorting; pushing showed 12 and 13 in the log).
    The grab is off while it is any of those. `GrabWhileBusy = 1` turns that off again, and the log then says what
    was grabbed. What it was the first time isn't known (not seen again; a moving pillar, the user thinks). Things
    that move are rarely climbed: the climbing looks at WorldStatic, and at WorldDynamic only where it blocks characters (v0.88).
  - *A face whose collision stands 58 cm in front of the drawn stone* (same structure, 18 Dec 2026): seen 94 cm,
    simple 36 cm at all three heights. The drawn wall is out of reach and the capsule can't get nearer. Left
    unclimbable on purpose: better not to climb than to hold on to something invisible. A middle way if it comes up
    often: take the collision for the wall where the drawn surface of the same component is close behind it.
  - *A castle wall that stopped the character but was never seen* (v0.88, world_01, near 145390 -41800, 18 Dec 2026):
    `no grab (at the chest): nothing there`, and nothing at any height, seen or simple, while the stone was 1.95 m
    ahead and the character stood still pushing. The thing in the way: `DHIMSBaseActor_..._HISMComp`, instanced meshes
    whose collision type is **WorldDynamic**, which the climbing never looked at (only a panel inside the arch, plain
    WorldStatic, was grabbed). `IncludeDynamic = 1` didn't help: it only widens the plain traces, and then every
    volume the character stands in (weather, water, places) is hit at 0 cm. Now (`ClimbBlockingDynamic`, on) the
    climbing also looks at WorldDynamic, and takes such a thing only where it is drawn and blocks characters.
    Grabbed and held in game. Its collision is a box well in front of the carving: the hands hang short of it.
    Measured with `depth.go` on a pillar: the drawn stone 20 to 40 cm behind the collision (mean 28, most 42), in
    the shapes of its panels and frames, and within a few cm only at the box's side. The detailed shape of these
    meshes is that box too, so no line finds the carving. Hands could reach it only with the body inside the
    collision: left as it is (the user, v0.88; FAQ.md says why). Reading the mesh's triangles isn't an option either:
    a shipped game usually keeps no copy of them for the CPU.
- **Holds belong to the world, not to the body's frame.** The frame turns with the rock around the body (5/s), and
  holds, swing targets and the angle of each planted hand and foot are brought into it every step (`follow()`).
- **The only question asked of the rock is `wall.at(p)`**: how far is p from it, and which way is out (in the mod, a
  short sphere sweep). Scenes: `Corners` (seen from above) and `Ledges and top` (seen from the side). What edges needed:
  - the frame is carried by a point at hip distance from the rock, not on it (the mod's capsule). On the rock it caught
    in every inside angle;
  - the next hold is found by walking along the rock, across the direction of travel first and then along it. In the way
    of a roof, the place just past it; too far, the furthest in reach. Measured from where the chest really is;
  - **pull up first, then reach once.** A limb never gives up ground it has gained, and won't take a step smaller than
    `Smallest step` (0.45 arm lengths). Instead the body pulls on past its usual place (`pull`, `lead`) until the next
    proper hold is in reach; it eases off while a leg is nearly straight, but never for more than half a second. Before
    this, limbs shuffled for whatever they could get and ledges took up to four times the steps of a plain wall;
  - just below a lip, a hand goes over it and holds on top;
  - **letting go of the stick at an edge means hold still** (`edge`): no settling into a resting pose, the pull stays, a
    reach under way finishes. Settling there undid the progress, so a player who tapped the stick never got up;
  - at full stretch the end of a reach slows down, so the body arrives with the hand;
    a hand's only in the last fifth of its reach. It used to slow from half way, at a quarter of the speed: climbing straight up, the
    hand went at 440 cm/s, hung in the air at 80 for ten frames until the body had come up, then darted the last of the way at 200.
    Two of three hand steps did this (206 of 309 over four characters and eight ways of climbing), now none. The arm goes out long
    towards the hold instead and the body brings it there; just put down it is 0.96 of its length at most, as before. Feet are as
    they were: started this late, half of their steps got a hump of their own;
  - floors and roofs count little in which way the body faces, or the climber lies down on a ledge;
  - a reach swings out in one arc around whatever is in between, and elbows and knees turn at most 13 rad/s.
- **Over the top is one move** (`startTop()`, 1.35 s): both hands on level rock and room to stand and walk off behind
  them. Hands stay planted while the body presses up, one foot steps onto the edge, then the other, then the hands let
  go. Left to the normal climbing rules it became a 14 s crawl. A ledge too narrow to walk on is climbed past.
- **Feet not too low** (`Leg length used` 0.64). At 0.70 the trailing leg ran out of length going up and jolted the hips
  (4.6 g, now 1.4 on a vertical wall). The largest characters still take up to 5.6 g somewhere on the changing wall.
- Checked on all 40 skeletons: random steering on flat, 60 and 125 degrees and on grip points, 45 s each way round the
  corners, and the ledges up to standing on top, holding up steadily and with three stop-and-go patterns. No planted limb
  slips and everyone gets to the top every time. On the corners hands or feet pass each other for a few frames, and a
  knee or elbow is briefly in the rock. Worst hip jolts: 25 g at a ledge (Little Lute), 23 g on a corner (Viola).
  `probe.js`: `all40().then(r => console.log(sum(r)))`, `steps(name)`, `spikes(...)`, `section(...)`.
- **Proportions are the game's.** The visible body meshes of Dana and Othello have exactly the bone lengths and pose of
  their skeleton files, and Othello measured in the game matches his at 1.05x. Dana: hips at 85 cm of about 155 to the
  top of the head; her dress hides the top 25 cm of her legs, which is why they look longer on a bare figure.
- Jumps and stepping between climbing and walking were added afterwards. Climbing down over an edge from the top is not
  covered.

## 11. Hold-based climbing in the mod (v0.70)

`HoldClimbing = 1` (the normal value) uses it, 0 is v0.61. Four files, all compiled into `dllmain.cpp`:

- **`solver.h`**: `solver.js` line by line in C++. `test/parity.cpp` against the prototype page: at most 0.0006 cm apart.
  It works in right-handed [x, height, z]; Unreal is left-handed, so `to_solver` / `to_ue` swap Y and Z.
- **`rock.h`**: the solver asks how far any point is from the rock, which a game trace can't answer. So short line traces
  spread through the open air around the climber, each hit becomes a small disc of surface, and the discs fill a grid of
  signed distances. What it needed:
  - sums that don't depend on the order of the hits, and near an edge the average plus or minus the spread (inside or
    outside corner). Otherwise the distance had the wrong sign beside ribs (jolts of 161 g, people stuck);
  - traces along the grid's diagonals near rock, and surfaces seen edge-on from afar treated as air;
  - a budget per frame. The rock around a wall is looked at before grabbing it, and remembered.
- **`climb_pose.h`**: from hips, chest, holds, elbows and knees to the rotation of 22 bones. Elbow and knee hinges come
  from the rest pose; the hand turns at most 95 degrees at the wrist, and the twist is shared with the forearm.
- **`hold_mode.h`**: the part that talks to the game, and the settings file.

**Posing.** The post-process blueprint `FC_IK` has a `ModifyBone` node per bone (component space, replace; position only
for the pelvis and upper arms). The mod moves the actor, then writes alpha, position and rotation into the nodes, so
drawn hands match their holds in the same frame.

**`settings.txt`** (in the mod's folder, written by the mod when missing): all 23 sliders of the prototype plus
`HoldClimbing` and the cloth settings, each with its explanation, normal value and range. Read again within half a second of being saved, also
while climbing. Values are clamped, and unknown names and things that aren't numbers are ignored and named in the log.

**Measured in game (Othello and Dana, about 110 fps):**
- drawn hands and feet at most 0.01 cm from their holds, planted ones never moving, on all four bench routes;
- 0.4-0.6 ms per frame while climbing. Grabbing a wall costs up to 12 ms once when it wasn't looked at before;
- 15 m straight up and over the top; three climbing jumps; jumping off; climbing down to the floor.

**Offline (`test/run.sh`), 40 characters:** nobody slips on slopes and corners (up to 1.5 cm, rarely, on ledges), all get
on top, nobody ends up inside the rock. Drawn planted hands and feet within 1 cm.

**Rounded edges.** The move over the top used to wait until both hands lay on nearly level rock. On the rounded edge at
the bench wall Dana's hands stopped just short of that, and she lay flat on her stomach for two seconds. The prototype
only had sharp edges, so it never showed. Now the move starts once one hand is over the bend, the other no more than 0.7
arm lengths below the top, and there's level ground to stand on close by (at most 0.55 leg lengths above the hips). During
the move the hips don't go further than 0.85 leg lengths from a foot that still stands. `test/round_test.cpp`, edge radii
8 to 220 cm, all 40: time spent lying flat from up to 1.5 s on average to at most 0.04 s. Some characters still jolt in the
move (worst 30 g, Awaken Lute).

**Idle animations on the wall (fixed in v0.71, both climbing modes).** The game plays a random idle action, voice line
included, when the character stands still. The function at `0x1445dc630`, called from the character's tick, compares
`MotionDataAsset.WorldMotionWaitTime` (7 s for Othello) with its own count of the time at character `+0x1C24`. On a wall
it thought the character stood still all the time: 7 s of quiet, about 10 s of idle action, over and over. In the log that
shows as "game asked 26" (`CLIENT_ACTION`). While climbing the mod sets the wait to 1e9 s. It only uses the reflected
property, not the counter, whose offset could move in a game update. The counter runs on during the climb, so the wait is
restored only once the normal time has passed after it. Tested with Othello: 93 s of hanging without an action, and the
first idle on the ground 7 s after getting off.

**Calling a familiar from the wall (fixed in v0.72).** The rider sat on the familiar in the climbing pose. On a familiar the
player's pawn is the familiar, so the mod's tick saw no character of its own and dropped the climb without `end_climb`:
the modify-bone alphas stayed at 1, and the stamina hook kept turning every state the game set into a climbing one, until
the next climb ended. Every way of losing the character (familiar, switch, no controller) now goes through
`leave_character`, which gives back the bones, the capsule and the stamina state. It looks the old character up through
weak pointers, as it may be gone.
To replay it: `BenchRide = 1` in `tune.txt` (with `BenchFreeStamina = 0` to see the stamina state too), then start the
bench with plan 4. It calls `DsPlayerController:ServerRideVehicle` 2 s into the climb and gets off 5 s later. Tested with
Lute and the stag beetle.
Switching characters on the wall takes the same path.

**Weapon in hand on the wall (fixed in v0.73, `Sheathe`).** The game puts a weapon away only after it has been quiet for a
while and with the character on the ground (`0x1445d98d0`, in the character's tick): it plays the action `ActionSet.SWAP`
of the category `ActionCategory.Default`, which is "out of combat" (`ActionCategory.Combat` is the other one). The mod
now plays that same action when a climb starts with a weapon drawn; the weapon leaves the hand 0.5 s in, and the climbing
pose hides the animation.
- *Drawn* means: a weapon in `CharacterWeaponMap` has another socket in `CurWeaponData` than in the character's
  `WeaponTagDataAsset.WeaponData_NoneCombat`. For Lute's sword: `Dummy_wp_R_socket` against `Dummy_WP_B01_socket`.
- The reflected `DETUtil:ETPCPlayActionSet` (first tag `PC.PlayActionSet`) can't do it: it looks in the category the
  character is in, and Combat has no such action. The function under it takes the category too (`0x1445122a0`, slot 0x618
  of the action component's vtable). It's found by its first 26 bytes; if an update changes them, the log says so and the
  weapon stays in hand as before.
- It's looked at again during the climb, as an attack on the wall draws the weapon; three tries at most, 1.5 s apart.

**Cloth while climbing (fixed in v0.74, `native/cloth.h`).** Capes were drawn to the wall as if it were down, and flew about while climbing.
- **Cause.** Cloth is simulated in the character's linked layer `DsABP_<Name>_Physics`, on the game's hidden pose, before `FC_IK` poses the
  climb. The finished cloth was then turned rigidly with the arm, thigh or body it hangs from.
- **All characters** (53 layers read with `tools/cloth/survey.lua`): 52 use **KawaiiPhysics**, 49 of those with gravity 0 everywhere (Reina,
  Veronica, Sion have a little). 52 also have **AnimDynamics** nodes, and some capes are only on those: Charlotte, Johnny, Veronica,
  Cassius, Kalien, Othello, Cerese. No rigid-body nodes. `Abel_young` has neither.
- **Fix.** For every bone that cloth hangs from, turn = final rotation * inverse of the hidden one, and the physics gets "down" turned back by
  that. The hidden pose is the copy the engine keeps in FC_IK's `AnimNode_LinkedInputPose`, right after `InputPose` (16 bytes): the array of
  96-byte local transforms, then the bone container, which starts with the uint16 array of mesh bone indices.
  - KawaiiPhysics: the node's `Gravity`, a world direction. 0.5*g*dt^2 a step works against the stiffness (0.03-0.07), so it takes about
    30000 (`ClothGravity`). It's scaled by the stiffness and by the length of the pieces: the same pull on short pieces threw them
    against the collision shapes at every step, and two panels of Cerese's skirt trembled while hanging still.
  - AnimDynamics: `ExternalForce`, world space and read every frame, = 980 * `GravityScale` * (turned down - down). A body's mass is always
    1, so force = acceleration. `GravityOverride` is only taken up at initialization.
  - `ClothAway` leans "down" away from the wall. Without it Lute's cape falls between Lute and the rock (the physics collides with the
    hidden pose's body).
  - `ClothTrail`: the physics never sees the limbs swing, so each frame the simulated points are turned back by the change of the turn.
    AnimDynamics bodies have no reflected layout: node (0x520 bytes) +0x478 pointers to the bodies; in a body 0x00 position, 0x20
    rotation, 0x40 linear and 0x58 angular momentum, 0x70 mass. `cloth_layout` checks the sizes and leaves that system alone, with a log
    line, if a game update changes them.
  - A second after the climb the nodes get their own values back. Cost: 0.05-0.07 ms a frame.
- **Measured** on the same route, degrees away from how the cloth hangs while standing (median) / fastest swinging (worst tenth, degrees a second):

| | without | with |
| --- | --- | --- |
| Lute, cape | 84 / 290 | 18 / 86 |
| Lute, coat tails | 69, 80 / 192, 225 | 27, 32 / 198, 230 |
| Cerese, arm capes | 70, 74 / 290, 283 | 22, 18 / 265, 206 |
| Cerese, back of the skirt | 66, 74 / 166, 262 | 17, 12 / 98, 128 |
| Othello, cape (before the scaling by length) | 9, 9 / 75, 73 | 8, 7 / 96, 69 |

- **Left as it is:** fitted sleeves follow the arm. Other characters aren't checked in game.
- **Repeat runs vary.** The table is from single runs. Later ones with the fix gave up to 175 for Lute's cape and 325 for Cerese's arm capes
  (worst tenth), so compare by alternating runs in one session, at least three of each.
- **Tried and dropped: running the game's cloth after the climbing pose.** `FC_IK` ended in a tagged `LinkedAnimGraph` node, into which the
  game's own cloth class was put with `UAnimInstance::LinkAnimGraphByTag`; the game's copy was muted and the state of the cloth carried over.
  It works, at 0.03-0.06 ms a frame, but it isn't better for everyone (median off its hang / worst tenth, degrees a second):

  | | v0.74 | after the pose |
  | --- | --- | --- |
  | Lute, coat tails (2 runs) | 27-31 / 192-233 | 26-31 / 135-166 |
  | Lute, cape (2 runs) | 18 / 175 | 22-23 / 217-241 |
  | Cerese, back of the skirt, left (3 runs) | 14-15 / 96-102 | 19 / 589-684, shaking |
  | Cerese, front of the skirt (3 runs) | 27-33 / 206-210 | 36 / 381-391 |
  | Othello, coat (3 runs) | 11-13 / 41-57 | 15-22 / 116-141 |

  (v0.74 on Lute: one run in that session.) Cerese's skirt shakes as much with `ClothGravity` at 1, 3000 and 10000, so the added pull isn't
  the cause; probably it's her cloth's collision shapes against legs drawn up on the wall, which they weren't made for. Not confirmed.
  - The trap: the AnimGraph of the characters' cloth blueprints runs the cloth layer with nothing wired into it, because the game links the
    layer itself. Run by its AnimGraph, it puts out the rest pose: the character floats, and its cloth scores wonderfully. The layer's own
    `AnimNode_LinkedInputPose` has to be linked by hand (+0x20 link, +0xB0 proxy). Cerese's AnimGraph has an input too, which leads nowhere.
  - So check every score against `upperarm_l` (70-90 degrees off its hang, about 300 degrees a second) and a screenshot.
- **Per character (v0.75, `hold_mode.h`).** A setting's value is the last of: normal, `settings.txt` for everyone, built in for the character
  (`kCharacters`, written as in `settings.txt`), `[Character]` in `settings.txt`, `tune.txt`. The name is the pawn's class without `DsPC_` and
  `_V2_C`. `ClothCalm:cape_u = 40` is for the bones with "cape_u" in their name, and goes before a value without a piece.
  `ClothCalm` (1/s) takes speed out of the simulation: KawaiiPhysics' last step (`Location - PrevLocation`), AnimDynamics' momenta.
  `ClothGravity` for a piece only works on KawaiiPhysics; AnimDynamics hangs by the game's own gravity whatever it says.
- **Cerese**, with the built-in values against none, alternating runs. Off its hang / worst-tenth swing, degrees a second / shaking, degrees a frame:

  | | none | built in |
  | --- | --- | --- |
  | arm cape corners, climbing (3 runs) | 23-27 / 298-309 / 0.83-0.87 | 20-25 / 206-229 / 0.46-0.55 |
  | front of the skirt, climbing (3 runs) | 34 / 214 / 0.72 | 28 / 163 / 0.31 |
  | front of the skirt, hanging still (2 runs) | 39 / 37 / 0.69 | 31 / 17 / 0.13 |

  The corners want more pull and the skirt less: at 10000 for both, the corners swung more. Hanging still, the corners are no calmer (they
  hardly move anyway), and the back right of the skirt (`skirt_br`) still trembles a little (0.6), tweaked or not.
- **To refine later (Cerese):** the cape clips slightly through her backside while climbing. The user finds it subtle enough for now. The physics
  collides with the body of the hidden pose, so `ClothAway:cape` (further from the wall) is the first thing to try.
- **Measuring:** `tools/cloth/`. `sweep.sh` and `sweep.py` try several values in turn. Copy `FCProbe` into ue4ss/Mods with an empty `enabled.txt` and restart the game. `move.sh <label> <plan> <secs>
  ['Name = value\n']` climbs with the bench and scores the cloth of whoever is active (bones are found by name). Afterwards remove FCProbe and put
  your own tune.txt back. A line taken out of tune.txt goes back to normal only for settings that are also in `settings.txt`; **others
  keep their value until the game restarts**. `HoldClimbing` counts from the next grab. Both have spoiled comparisons, so `move.sh` writes the
  cloth settings out and waits until the character stands.

**Beware:** `Windows.h` defines `far` and `near` as empty macros, which turns variables of that name into syntax errors.
- **Jumps (v0.79, `hold::Leap` in `climb_pose.h`).** Until v0.75 a jump blended the body from the old holds to the new ones. That had two faults:
  - The legs and arms were fully stretched for half of it, since the feet stayed behind while the body flew 1.8 leg lengths.
  - Both feet pointed to one side and snapped back on landing. `Climber::reset` kept the directions of hands and feet in the world's frame where
    the wall's own was meant; on a wall that faces along an axis, as in the old tests, the two are the same.

  Now it is planned once, when the jump begins, as shares of `LeapTime` (0.9 s):
  - 0 to 0.15: crouch. Then push off with the feet until a leg is at 94% of its length; the hands push down past the chest.
  - To about 0.5: the legs trail, long. Then the knees are drawn up while the hands reach over the head.
  - About 0.56 to 0.62: the hands catch the holds of the landing pose, with the body hanging about 17 cm short of it, the chest leaning in.
  - To the end: it pulls itself up into the landing pose, and the feet go on when the hips are within 0.1 leg lengths.

  It goes `LeapHeight` (2.6 leg lengths) straight up, about 2.9 m for Othello, and 1.8 to the side. The climber looks at the rock 4 m around it
  for that (it was 2.3). Planning takes 20 to 27 ms, spread over the crouch (about 2.5 ms a frame; a slow machine holds the
  crouch until it's done). If a knee would still go into the rock, it opens sideways.
  `run.sh jump` checks all characters on walls that face various ways. Left over there: Awaken Lute's right forearm twists 55 degrees in one
  frame, jumping right at a corner.
- **Knees that swung out on landing (v0.78, fixed in v0.79).** The feet went onto their footholds while the hips still hung 25 cm low and 16 cm
  closer to the rock. That squeezed the legs to half their length, and the knees turned out to 72 degrees, then back to 42 as the body rose. Now the
  hips stay off the rock and the feet wait. On average over all characters the knees were 11 degrees wider than in the poses around them, now 0.3.
  The landing pose is also settled for a second instead of a third of one: after a sideways jump the knees used to turn on for half a second.
- `LeapTime = 6` in `tune.txt` shows a jump in slow motion. It keeps that value until the game restarts or it's set back to 0.9.
- **The jump reworked (after v0.85; tried out in the preview first).** What changed, and why:
  - **Longer:** `LeapFar` 1.3 times `LeapHeight` and the sideways length, so about 3.8 m up for Othello. It takes the root of that
    longer (`LeapTime` 0.9 s becomes 1.0 s), as a real jump would.
  - **A real crouch:** the hips go down until the arms are straight (99.5% of their length; before, by 0.1 leg lengths at most) and sit
    back from the rock by 0.3 of the drop. The hands stay on their holds. The feet step up one after the other until the legs are folded
    to 0.4 of their length, but stay 0.14 leg lengths under the hips, counted along the rock: higher, the knees could only go out to the
    sides. The crouch takes `LeapCoil` 0.2 s longer. From an overhang the hips are pulled in to the rock instead, and the chest stays.
  - **Arms:** the hands let go as the legs start to push and are long by the time the feet leave. Elbows point at the rock, under the
    hands, not outwards.
  - **No arc away from the wall** in the flight (it was 0.16 leg lengths): it looked like jumping off the wall.
  - **Landing on an overhang** (from 95 degrees, all of it from 115): it hangs from its hands, the hips swing out 0.28 leg lengths and
    back in, and the feet come on as it swings in. `LeapHang` 0.6 s is added for that, spread evenly from the catch to the end
    (`Leap::clock` turns seconds into the jump's own 0 to 1). The legs trail in the line of the jump until the hands are on.
  - **Knees could flip over in one frame** during the push (a thigh turned 106 degrees; the preview's stick figure doesn't show a twist).
    The knee's direction was blended in a straight line between the crouched one and the one from the poses around it, and went through
    the leg's own line. It is turned round the leg now, always by way of the rock (`turnedBy`), and where the leg points about the way
    the old thigh did, which says nothing about the bend, it is the crouched direction alone.
  - **Round a corner that sticks out the hips jumped 70 cm in one frame.** Their straight path goes through the rock there, and they
    were pushed out the nearest way, which changes from one face to the other deep inside the corner. The longer jump made it show. They
    are pushed out the way the body faces now (`clear`), and so is a foot in the air.
  - **The catch on a wall:** the chest leaned in to the rock and the hips went out, to give the knees room. On a vertical wall that
    turned the torso 15 to 20 degrees in the air and back. Now it leans in 30% of that (none at all looked stiff) and the hips come in
    by a quarter of what they stand off beyond 0.4 leg lengths, about 4 cm. The knees are 1 degree wider for it, on average. On an
    overhang it is as before.
  - `run.sh jump`, all characters, at 1.5 times the old length (it is 1.3 now): no bone turns 45 degrees or more in a frame on flat walls, 2 cases at corners
    (the old jump at this length: 597). 14 of 360 jumps round a corner still put a knee 2 to 8 cm into it for a few frames.
  - **A landing after the move over the top.** Stood up on top, the character crouched as if it had landed, with the splash of a
    landing. While the mod climbs, the movement mode is None and the game takes that for a fall (it keeps asking for the state
    FALLING, "game asked 17" in the log). Back in Walking, it ends the fall with its landing: a montage made on the spot from
    `DS_ch_<name>_General_jump_end_ani_Composite`, one frame later, about a second long. Going through the game's own wall-climb
    mode (Custom, 9) on the way to Walking changed nothing. Now that montage is stopped as it starts, in the 0.4 s after the mod
    has stood the character up (`StandQuiet`; 2 stops whatever starts then, `StandQuietBlend` is the blend out). With `Debug` the
    log says what the game plays in the 1.5 s after any climb ("after the climb, ...").
  - **The game's own vault in the middle of a climb.** Near the top of a low rock the game started its vault
    (`UDsVaultingComponent`): it took the movement mode ("climb ended: the game changed the movement mode"), played
    `ch_<name>_parkour_fail_ani`, and the character fell. The component's `UseParkour` is now false while the mod climbs and put
    back after (`NoVault`). Seen to work in game with Roxy; the vault works as before when not climbing.
  - **A jump that would go on over the top** (the walk along the rock that finds the landing place reaches level ground). It used to
    land with the climber put down just under the edge. Put down there, its hands are laid well in on the level rock and the body is
    pulled flat against the wall: hips 5 cm from the rock, elbows inside it. Sometimes it then took 3 seconds to begin the move over
    the top. Now the landing pose is found by climbing: a climber is put down 1.3 leg lengths lower (below where it is now, if the
    top is nearer) and climbs until the move over the top begins (`climbIn`, 17 to 67 steps of 1/30 s, in the crouch like the rest
    of the planning). The jump ends in that pose, and the move over the top goes on from there by itself, with or without the
    stick. 160 such jumps in the preview, all characters: all go over, hips 0.38 to 0.49 leg lengths off the rock, nothing in it.
    If the move doesn't begin (a ledge too narrow to stand on), it lands under the edge as before. Still as before: Space does
    nothing when the edge is nearer than 0.35 arm lengths along the rock, and a jump stops under a narrow ledge instead of passing it.
  - `run.sh jparity` and `jparity.js` compare twelve jumps between the mod and the preview, six of them at the top, as `parity` does for climbing: they agree to
    0.01 cm.

- **Scenarios for recording (v0.80, on with `ClimbReplay` since v0.81; `native/film.h`, `tools/film/README.md`).** Found on the way: the HUD is the `UserWidget`s with
  `IsInViewport()`; `SetRenderOpacity(0)` hides them. The sky shows `DsNewSkyActor_BP_C.TimeOfDay` (seconds) when `PlayTime` is off and
  `UseLocalTimeOfDay` on: looks only, the world's time isn't touched. `DsPlayerController:ServerSwitchPC(slot)` switches character.
  Never capture the game with ffmpeg's `gfxcapture`: the graphics driver failed as ffmpeg ended, twice, and the game crashed with it.
- **Replaying a recorded climb with another character.** Playing the input back isn't enough: jumps go by leg length, so Othello lands above where
  Dana did. The recording has the path too. The replay steers back to it, its clock waits for a character that's behind and runs faster for one
  ahead, and a jump always goes with the stick as recorded: a correction downwards at that moment made it a jump off the wall. Dana replayed within
  14 cm on the wall, Othello within 93 cm just after jumps.
- **Fewer, bigger moves (v0.82).** v0.81 felt like many little adjustments although each hand and foot already moved an arm's length: it was five moves
  a second with the body gliding along. Now `Stride` 2 (was 1.2), `Surge` 1 (0.6), `HandFollowsFoot` 0.1 (0.25), `ReachDuration` 0.68 (0.72), `Speed` 1 (0.9):
  a third fewer moves, 40% longer, at nearly the same speed, and the body pulls up with each. At edges and corners the stride goes back to 1.2 and
  the surge to 0.6 (`tight` in `solver.h`): long reaches round them were jerky. `run.sh steps` measures all this.
- **Stretched arms (v0.82, `ArmStretch`).** The arm was only 77% straight as the hand caught on, since holds were chosen for a level shoulder, and a reaching
  shoulder rises and slides. Holds further up make it 90%, but higher hands also drew the body up until the trailing leg ran out and yanked it back
  (5 g for everyone); the body's place now leaves that extra out (`high`). Making the body wait for the catch did little. A jump from a
  stretched arm locked it straight in the crouch, and the elbow flipped (Viola): the crouch is now only as deep as the arms allow.
- **Straighter legs (v0.83, `LegStretch`).** The leg was 88% straight as its foot let go. One fixed push gave 88% for some and a locked knee (and jolts) for
  others, as it depends on the build and the slope. So the climber corrects the push (`pushes`) at each foot that lets go, all but its first from rest:
  0.93 in the middle, 0.89 to 0.96 for most. The feet may reach 0.97 of the leg where the hands stop at 0.93 of the arm.
- **Roxy's wobbly thighs (v0.83).** The thigh itself turns as smoothly as anyone's. Roxy has `Bone_thigh_shake_L/R`, the soft part of the thigh, done with the
  same KawaiiPhysics as cloth, so it got a cape's gravity and swung up to 23 degrees (280 a second) as the leg turned. Bones with `shake` in their name are now left as the
  game has them: under 3 degrees for 99% of a climb. These bones turn in place, so their position shows nothing; the bench records how they turn. The hips
  (`Bone_hip_L/R`) jiggled for the same reason, up to 47 degrees. Roxy has no real cloth, only soft parts and hair, so the cloth changes are off for
  Roxy (`kCharacters` in `hold_mode.h`): hips under 1 degree on the bench. In play some wiggle was
  left: see the next point but one.
- **Climbing on after the key was let go (v0.83).** Seen by the user, not reproduced. The solver stops within about half a second, so the key must still have
  counted as held; the likely way is a menu or message taking the keyboard as the key comes up. A key now counts only if Windows has it down too, and
  `UE4SS.log` says `input: the game takes A for held, but it isn't` when that happens.
- **The game's pose ran on the spot under the climb (v0.84, `still_tick`).** The movement keys reach the game too. Nothing moved, as the movement mode is
  None, but the movement component still accelerated, so `CurMoveState` was 3 (running) and the hidden thighs swung 70 degrees. All cloth and soft parts
  are simulated on that pose: Roxy's thighs shook at about 340 degrees a second on average. While climbing the mod now keeps `MaxAcceleration` at 0 and
  puts it back after: about 7 a second. Walking after a climb is fine (the user). It should also silence the footsteps. The bench had missed all this, as
  its stick was only in the mod: `BenchKeys = 1` passes it on to the game (it stays on until set to 0). The log shows the hidden pose every second
  (`underneath: thigh swings ...`). Cloth measured on the bench before v0.84 was on a pose standing still.
- **A crash while loading (2026-12-16 20:30), not Free Climb:** again in UE4SS's Lua side on a loading thread, no Free Climb frame in the trace. Of the
  mods that were on, only Auto Clear registers a hook itself.
- Open: hanging still beside a corner, the body can go on trembling (a few cm, 1 stop in 15 in `run.sh stop`; v0.82 too). No hand or foot moves.
- **Onto a ledge as one move of the whole body (v0.85).** The user: the legs were fine but torso, hips and head stayed static. Hips and chest were even
  faded to level during the move. They now work along with the steps, the back bends and the eyes go over the edge. Then the user saw what those
  measurements left out: the first foot stepped up while the hips were still below the ledge, up to 0.65 of a leg above them, next to the head. The cause was
  a hand still holding the wall below the edge: that arm, straight, kept the body down. Now: the low hand comes up onto the edge, the arms press
  the body up, the *lower* foot steps up around the edge (`stepUp`) once the hips are there, the hands let go as it arrives, the other foot follows. The move
  takes 1.6 s instead of 1.35. Over 200 climbs (`run.sh step`): foot above the hips 0.33 -> 0.07 of a leg on average, worst 0.65 -> 0.22; legs turning
  over 20 degrees in a frame 166 -> 7 times; jolts over 15 g gone for nearly everyone. The foot first came down on top of the hand, knee against the arm (the
  user, in the prototype): both were aimed a shoulder's width out. It now lands outside that hand, at least 0.34 of a leg from any hand that holds (it was
  0.07), the hand comes in a little if it's far out, and the body ends up about 0.3 of a leg to that side. While arms or legs hold the body back it no longer gathers speed (it shot up as the hands
  let go). Knees go by the ledge and not by the rock's slope, which tips over on the way. Hands still flick at times as they let go.
- **Leaning over the top ledge (v0.85).** The user: it looked as if the climber avoided bending the back, and the hands stayed on the edge. Now the hands go 0.28 of a leg
  in from the edge one after the other, the chest drops over them (leaning up to about 65 degrees, the back rounded by up to 45) and the foot steps up beside them. 1.8 s.
- **Climbing past a ledge in fewer, bigger moves (v0.85).** The user: a foot came up right under the hands when a hand should have gone up first. Measured with
  `test/ledge_test.cpp` (five starts, all characters): foot landings within half a leg of a hand 4 (hundreds before), foot steps under 0.55 of a leg 711 (was 2753), every climb
  finishes (204 of 210 before). What did it: near an edge steps may be 1.4 arms (was 1.2); a foot waits for a step of at least 0.6 of a leg; if it would land less than
  0.6 of a leg below the lower hand, a hand that can goes first; a foot keeps half a leg from the hands, further out to its side if need be. Tried and worse: always the
  hand first (climbs get stuck), a foot waiting for both hands (jolts), feet reaching over the lip early (more crouching).
- **Hands going back down at a ledge (v0.85).** A hand the body had come up close to counted as badly placed and was put lower. It now stays until it can go up,
  and standing still a hand that reached high just hangs on. (Letting go of the stick every half second: 590 times down, now about 15, not counting the hands that go in over the top.)
- **The second leg over the top (v0.85).** The user's clip: it came up splayed flat to the side. It came over while the hips were still low, and its knee was always aimed
  forward and up, which for a foot behind the body means into the rock, so it swung out. Now it leaves the wall early and trails while the body stands up on the first leg, and the
  knee bends the way a knee does (down when the foot is behind, forward under the hips). Thigh straight sideways: 0.96 of the way before, 0.60 now. Its foot goes well
  around the edge and never further behind than the leg is long: otherwise it jumps from one side of the edge to the other, or drags the hips back.
- **Folding double past a ledge (v0.85).** The hips hung out over the lip while the chest bowed in to the wall further back. Now the hips come in with the chest. Trunk to thigh under
  45 degrees: 1.8 s a climb (3.9 before), the trunk leaning over 60 degrees: never (1.7 s). Only holding the trunk upright doesn't work: the hands can't reach.
- **What a step gains, at a lip.** The walk along the rock can stall at an edge and count one place many times, so the same hold "gained" 8 or 64 cm from frame to frame.
  It is now never more than the distance the limb moves.
- **A hand coming down beside the feet, climbing diagonally past a ledge (v0.85).** Seen in the preview: a leg folded double, its foot up by the hands. It was the
  hand that had come down, 50 cm and more. The walk along the rock (`Wall::walk`) took the sharp lip of a ledge for the angle where a floor meets a wall, turned outward and went
  back down the face, so "further up" for a hand that had to move was below it. Now it tells the two apart (is there a wall in the way?) and goes on around the lip; and from the
  top of a ledge "up" is in toward the wall behind, from under one it's out. Climbing diagonally (`run.sh ledge "" - 0 0.5`), 210 climbs: a foot within 0.35 of a leg of a hand
  0.9 s a climb before, never now; frames over 8 g 2135 before, 33 now; all on top. Nearly sideways along ledges (0.8) is still rough. Only ever tested straight up before.
- **Feet a leg and a half apart at a ledge (v0.85).** A foot crowded by the hands looked for room out to its own side first, then lower. Now lower first: feet over a
  leg apart sideways 0.39 s a climb before, 0.01 now, and less folding at the hips too. The knees still point out to the sides, as everywhere on a wall.
- **Tapping the stick: a foot going up and down on the spot.** With the stick let go, a foot stepped back down to its resting place; pressed again, up. Tapped every
  quarter second, 167 of 210 climbs past ledges got to the top in two minutes, with 10,000 foot steps downward. Now a foot that can stay where it is, stays (as a hand
  already did): 210 of 210, 4 steps downward, folded under 45 degrees 0.9 s a climb (10.9 before). (`run.sh ledge "" - 0.25`)
- **A foot landing just under the hips (v0.85).** A new place for a foot is never one that leaves the leg folded under 0.45 of its length (it was 0.3). Past ledges: landings
  with the leg under 0.35, 110 before, 18 now; a standing leg under 0.4, 0.43 s a climb before, 0.22 now. At 0.55 the climbing got jerky and a few climbs stalled.
  Still there: crouched on a ledge with the hands on it and the feet just below. The user's idea for that: stand up onto a ledge that has room, as at the top. Not done.
  `run.sh ledge` can now also drive the stick at random (5th argument, a seed): nearly sideways and random input are still rough at ledges.
- **An even slope taken for a ledge (v0.85).** At 45 degrees the prototype went over the top again and again: all of the slope counts as ground to stand on.
  A ledge now has to be flatter than the rock below it. In the game it hardly mattered, as slopes up to 51 degrees are walked.
- **Invisible walls (v0.85, `sight.h`, `ClimbInvisible`).** Two things: collision that isn't drawn at all (the box `BlockingVolume` in `DungeonGate_BP_C`, which is a
  hidden static mesh), and simple collision shapes that span gaps in what's drawn (temple ruins, houses, bridges, tents, fences: about one wall hit in ten). Lines for the rock now
  meet the detailed shape (`bTraceComplex`), pass through what isn't drawn, and need something solid there too. A file `sight.go` in the mod folder lists
  in `UE4SS.log` what is refused around the character, or around a point written in it (`x y z`). At the graveyard: 44 of 234 hits refused; at a plain cliff 0 of 341.
  The character is still *stopped* by the simple shapes. Not tried: standing or dropping next to one that reaches far out.
- **Don't list all components from Lua.** `FindAllOf` over every component crashed the game (2026-12-17 21:46).
- A `settings.txt` from an older version keeps that version's normal values, as it has them all written out: delete it to get the new ones.
