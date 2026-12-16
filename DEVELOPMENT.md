# Development notes

> Older working notes. The complete, current write-up is [FINDINGS.md](FINDINGS.md).

Free Climb lets the character climb on foot, at the cost of stamina, the way familiars do. The game is Unreal
Engine 5.3.2 (`DSClient-Win64-Shipping.exe`), modded with UE4SS 4.0: a Lua script for settings and test keys, and a
C++ mod (`native/`) that does the climbing.

## What the game has (from the header dump and the paks)

- **Familiar climbing is mount-only native code.** It lives in `UDVehicleMovementComponent` (`ClimbEnableAngle`,
  `ClimbSweepForwardDistance`, `ClimbSweepUpDistance`, `ClimbSweepDownDistance`), a subclass of the player's
  `UDBaseCharacterMovementComponent`. The mount code reads fields the player's component doesn't have, so it can't
  be called on the player. States: `DENM_VehicleStateType` (CLIMB 7, CLIMB_JUMP 8), `DENM_VehicleCheckClimbType`
  (ClimbStart, ClimbEnd, ClimbUp, ClimbFalling), notifies `UDsAnimNotifyState_VehicleMoveClimbOverTop`,
  `..._CharacterClimbStart/End`, `..._ClimbJumpUp`.
- **Leftovers on the player's side.** `UDBaseCharacterMovementComponent` has `CheckClimbDistance`,
  `ExtraCollisions_Climb`, `ClimbOverlapBoxActor`; `DENM_MovementCustomMode` has `PC_StairClimb = 8` and
  `PC_WallClimb = 9`; `DENM_MovementType::Climb = 5`; `DENM_MoveInputType::Climb = 3`. None of it is wired to a
  player climb we know of.
- **Stamina.** `ADsPlayerController.StaminaComponent` (`UDsStaminaComponent`): `CharacterMaxStamina`,
  `CurrentCharacterStamina_SyncValue`, `VehicleMaxStamina`, `CurrentVehicleStamina_SyncValue`, `CurActionStateType`
  (`EActionStateType`: CLIMB_STAND 6, CLIMB 7, CLIMB_JUMP 8). Costs come from a table keyed by action state
  (`FDStaminaData`: ActionStateType, USE/HEAL, LoopStamina, OnceStamina; `CharacterStaminaDataMap`), with
  `CharacterStaminaCostReduction` per action state. Max is 240 for characters, 330 for familiars.
- **The server owns stamina.** The client predicts `CurrentCharacterStamina_SyncValue` (it heals about 3.2/s) and
  the built-in server corrects it every few seconds (`WS2GC_SEND_STAMINA_DATA`, `STAMINA_INFO`
  current/max), so a lowered value doesn't stay lowered. The unreflected float at `0xB0` (between the two sync
  values) isn't it: it stays at 240 whatever is written. Sprinting costs 20 once (action state 5); while climbing
  the game reports action state 2 (MOVE) or 1 (STAND) and heals. So climbing spends from a pool of the mod's own
  that is shown in place of the game's value (see `Pool` in `native/dllmain.cpp`).
- **Familiar climb limits** (F6 probe, from a loaded `DVehicleMovementComponent`): `ClimbEnableAngle` 40,
  `ClimbSweepForwardDistance` 250, `ClimbSweepUpDistance` 80, `ClimbSweepDownDistance` 200,
  `WalkableFloorAngle` 60.
- **Parkour.** `ADsPlayerCharacter.VaultingComponent` (`UDsVaultingComponent`, `EParkourType` LOW / MIDDLE / HIGH /
  FALL_MIDDLE / FALL_HIGH, `ParkourDataMap`). Every character has `ch_*_parkour_*` animations (vault L/R, half,
  falling, fail, fail landing): candidates for climbing over the top.
- **Animations.** No on-foot climb loop exists. Every character has rider climb animations (`*/Vehicle/`,
  `*/Vehicle2/`: `ride*_climb_start/stand/move/move_down/move_left/move_right/end/jump_back`, `rideClimb_Blendspace`),
  but they are poses for sitting on a climbing mount and don't suit climbing by hand.
- **Movement modes.** Walking 1, Falling 3, Custom 6. The game's jump is custom 6 / 1 (`Launch`), measured for Sprint
  Jump Momentum.

## Stamina (v0.7)

Stamina is worked out **on the client**, by the character's `UDsStaminaComponent`. Offline, the built-in server's
handler for GC2WS_BEGIN_ACTION_NTY (`0x146567f60`) only takes the position; its action state machine and stamina
code (`0x1464d09c0`, `0x14655e770`) never ran in a diagnostic test, not even for a dodge that cost stamina.

Component (Dec 10 build, image base 0x140000000):

- `0xB0` float: working stamina (not reflected). The tick copies it to `CurrentCharacterStamina_SyncValue`
  (0xAC, the HUD) when they differ by more than the float at 0x100 (20).
- `0xDB` `CurActionStateType`. `0xE0`/`0xE8`: character stamina rows (TArray of 12 bytes: +1 action state,
  +2 working type 1 USE / 2 HEAL / 3 BYPASS, +4 LoopStamina, +8 OnceStamina), the client copy of
  CharacterStaminaData (CLIMB 8/s, CLIMB_STAND 0, CLIMB_JUMP 16 once). `0xF0`/`0xF8`: familiar rows.
- Tick: `0x14459d040` → `0x1445a3b90` → `0x1445a33d0` (character): for a USE row,
  `0xB0 -= Loop * (1 - modifier) * dt`; HEAL in `0x1445a3620`.
- `0x14458e700` SetActionState(component, character, state): ignores 0 and SWIM_DIE, sets 0xDB, then
  `0x1445a3950` charges the new row's OnceStamina. Bound as a delegate (reference at `0x144575ef2`).

While climbing, the game keeps setting MOVE / STAND (both HEAL), so stamina never went down. The mod hooks
SetActionState (pattern: its first 31 bytes, one match), swaps the game's states for CLIMB / CLIMB_STAND while the
character climbs, sets CLIMB_JUMP for a climb jump, and FALLING / STAND when the climb ends.

Dead ends, kept for reference: writing 0xAC (overwritten), an overlay pool (HUD doesn't follow),
`DsCheatManager:SetStamina` (does nothing in shipping), reporting states to the server through
`0x145f32ae0` → GC2WS_BEGIN_ACTION_NTY (offline the server ignores stamina; online it would refuse CLIMB from a
character anyway: `0x1464f5870` returns ACTION_ERR_ACTOR_NOT_RIDE_VEHICLE_STATE).

Tools: `research/fn.py` (whole-function disassembly from .pdata, `--raw`, `--callers`), `research/sig.py`
(unique byte pattern for a function).

## How the native part climbs

Once per frame (`UEngine::Tick` pre-callback, game thread): `GameplayStatics:GetPlayerCharacter`; only
`DsPlayerCharacter` (not a mount). Input is read raw (`IsInputKeyDown` W/A/S/D, `GetInputAnalogKeyState`
Gamepad_LeftX/Y) and turned camera-relative with the control rotation. Walls are traced with
`KismetSystemLibrary:LineTraceSingleForObjects` against WorldStatic (and WorldDynamic with `IncludeDynamic`).

- Grab: walking, falling or jumping, input into a wall steeper than `MaxWallNormalZ` and at least head high.
- Climb: `SetMovementMode(None)`, then each frame trace along the wall normal, smooth the normal, move with a sweeping
  `K2_SetActorLocation`, keep `WallGap` from the wall, face it.
- Leave: top (chest trace misses, hip trace hits) climbs over; floor under the feet when climbing down stands up;
  X / pad B lets go; jump climbs up faster (holding back: jumps off); no wall, overhang, no stamina, or the game
  changing the movement mode ends the climb.

No byte patterns: functions are reflected UFunctions, fields are found by name.

## To do

- [ ] First in-game test: grabbing, following the wall, top, floor, let go, climb jump
- [x] Stamina: a written value doesn't stick (server corrections); replaced by the climbing pool
- [ ] Pool: does the HUD bar follow it, and does it stop dashes at 0?
- [ ] Animation: a climbing pose / loop. Options: parkour animations for the top, a montage on the character's
      slot, procedural IK on the character's own anim instance, or new animations in a pak
- [ ] Block the game's own actions while climbing (attacks, dodge) or end the climb when one starts
- [ ] Invisible walls (BlockingVolume is WorldStatic) and things that shouldn't be climbable
- [ ] Use the game's key bindings instead of fixed keys
