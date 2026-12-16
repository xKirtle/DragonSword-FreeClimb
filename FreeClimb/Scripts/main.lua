-- FreeClimb: climb walls on foot, at the cost of stamina, without a familiar.
--
-- The climbing runs in the native part (dlls/main.dll), once per frame on the game thread. This script passes the
-- settings below to it and, with DEBUG = true, adds test keys:
--   F7  climbing on / off        F6  log the character's movement mode and stamina to UE4SS.log
--   F8  legs: full-body leg rig / older two-bone IK; Ctrl+F8 knee mode (two-bone only); Shift+F8 PoseTime (old pose test)
--
-- Controls while climbing: move = climb (forward is up), jump = climb jump (holding back: jump off the wall),
-- X / gamepad B = let go. Push into a wall from the ground, or jump at it, to grab it.
local CONFIG = {
    DEBUG = false,          -- true: F6/F7 test keys, and the native part logs its state once a second

    ClimbTempo = 1.45,      -- climbing speed, as a multiple of each character's own climbing animation (0: use ClimbSpeed)
    ClimbSpeed = 100,       -- cm/s along the wall, when ClimbTempo is 0 or the character has no climbing animation
    ClimbJumpSpeed = 520,   -- cm/s during a climb jump
    AttachDelay = 0.2,      -- seconds of pushing into a wall from the ground before grabbing it
    StaminaMode = 1,        -- 0 climbing is free, 1 climbing costs stamina (the game's own climbing rates)

    Animate = 1,            -- 1: use the character's parkour climb-up animation on the wall and over the top
    PoseTime = 0.3,         -- the frame held on the wall, as a share of that animation (0..1)
    PoseSwing = 0.04,       -- how far around that frame the pose rocks while moving
    MantleTime = 0.8,       -- seconds to climb over the top
}

local function log(s) print("[FreeClimb] " .. s .. "\n") end

if type(FC_Ready) ~= "function" then
    log("ERROR: the native part (dlls\\main.dll) is missing or did not load; climbing is off")
    return
end
log("native part: " .. FC_Status())
if not FC_Ready() then
    log("ERROR: the native part could not find what it needs in the game (a game update?); climbing is off")
    return
end

for name, value in pairs(CONFIG) do
    if name ~= "DEBUG" and not FC_Set(name, value) then log("unknown setting " .. name) end
end
FC_Set("Debug", CONFIG.DEBUG and 1 or 0)

if CONFIG.DEBUG then
    RegisterKeyBind(Key.F7, function()
        local on = FC_Get("Enabled") == 0
        FC_Set("Enabled", on and 1 or 0)
        log("climbing " .. (on and "on" or "off"))
    end)
    RegisterKeyBind(Key.F6, function()
        ExecuteInGameThread(function() log("probe: " .. FC_Probe()) end)
    end)
    local function step_pose(d)
        local t = math.floor((FC_Get("PoseTime") + d) * 20 + 0.5) / 20
        if t > 1 then t = 0 elseif t < 0 then t = 1 end
        FC_Set("PoseTime", t)
        log(string.format("climbing pose: PoseTime = %.2f", t))
    end
    RegisterKeyBind(Key.F11, function()
        ExecuteInGameThread(function()
            FC_Set("BenchGo", 1)
            log("test bench started")
        end)
    end)
    RegisterKeyBind(Key.F10, function()
        local on = FC_Get("IK") == 0 and 1 or 0
        FC_Set("IK", on)
        log("IK layer: " .. (on == 1 and "on" or "off"))
    end)
    RegisterKeyBind(Key.F9, function()
        local on = FC_Get("IKTest") == 0 and 1 or 0
        FC_Set("IKTest", on)
        log("IK test (left hand up): " .. (on == 1 and "on" or "off"))
    end)
    local knee_modes = {[0] = "aim from the animation's knee", [1] = "aim above the middle of the leg, out to the side",
                        [2] = "no leg IK (the animation's legs)"}
    RegisterKeyBind(Key.F8, function()
        local on = FC_Get("LegSolver") == 0 and 1 or 0
        FC_Set("LegSolver", on)
        log("legs: " .. (on == 1 and "full-body leg rig (one-way knees)" or "two-bone IK (older)"))
    end)
    RegisterKeyBind(Key.F8, {ModifierKey.CONTROL}, function()
        local m = (FC_Get("KneeMode") + 1) % 3
        FC_Set("KneeMode", m)
        log(string.format("knee mode %d: %s", m, knee_modes[m]))
    end)
    RegisterKeyBind(Key.F8, {ModifierKey.SHIFT}, function() step_pose(0.05) end)
    log("debug keys: F7 climbing on/off, F6 probe, F8 leg solver, Ctrl+F8 knee mode, Shift+F8 climbing pose, F9 IK test, F10 IK layer on/off, F11 test bench")
end

log("loaded")
