-- every cloth layer of the game: its KawaiiPhysics (K) and AnimDynamics (D) nodes and their settings, to the file OUT
local path = OUT
local ar = StaticFindObject("/Script/AssetRegistry.Default__AssetRegistryHelpers"):GetAssetRegistry()
local found, list, seen = {}, {}, {}
ar:GetAssetsByPath(FName("/Game/Design/DsCharacter/DsPhysics/PC"), found, true, false)
for _, a in ipairs(found) do local p = a:get().PackageName:ToString(); if p:find("DsABP_") and not p:find("Constraint") and not seen[p] then seen[p] = true; list[#list+1] = p end end
local fh = io.open(path, "w"); fh:write("# " .. #list .. "\n"); fh:close()
local i = 0
local function one(p)
  local name = p:match("[^/]+$")
  local cls = LoadAsset(p .. "." .. name .. "_C")
  cls = StaticFindObject(p .. "." .. name .. "_C")
  if not cls or not cls:IsValid() then return "L " .. name .. " FAILED\n" end
  local o, cdo = {"L " .. name}, cls:GetCDO()
  local c, kinds = cls, {}
  while c and c:IsValid() and c:GetFName():ToString() ~= "AnimInstance" do
    c:ForEachProperty(function(pr)
      if not pr:IsA(PropertyTypes.StructProperty) then return end
      local t = pr:GetStruct():GetFName():ToString()
      if t:find("^AnimNode_") then kinds[t] = (kinds[t] or 0) + 1 end
      if t == "AnimNode_KawaiiPhysics" then
        local n = cdo[pr:GetFName():ToString()]
        local r = {n.RootBone.BoneName:ToString()}
        for k = 1, #n.AdditionalRootBones do r[#r+1] = n.AdditionalRootBones[k].RootBone.BoneName:ToString() end
        local s = n.PhysicsSettings
        o[#o+1] = string.format("K %s | a%.1f g%.0f,%.0f,%.0f st%.3f d%.2f wl%.2f wr%.2f lim%.0f ext%d con%d phys%d", table.concat(r, " "), n.Alpha, n.Gravity.X, n.Gravity.Y, n.Gravity.Z, s.Stiffness, s.Damping, s.WorldDampingLocation, s.WorldDampingRotation, s.LimitAngle, #n.ExternalForces, #n.BoneConstraints + #n.BoneConstraintsData, n.bAllowWorldCollision and 1 or 0)
      elseif t == "AnimNode_AnimDynamics" then
        local n = cdo[pr:GetFName():ToString()]
        o[#o+1] = string.format("D %s > %s | a%.1f g%.2f space%d rel %s chain%s spring%s/%.0f", n.BoundBone.BoneName:ToString(), n.ChainEnd.BoneName:ToString(), n.Alpha, n.GravityScale, n.SimulationSpace, n.RelativeSpaceBone.BoneName:ToString(), tostring(n.bChain), tostring(n.bAngularSpring), n.AngularSpringConstant)
      elseif t == "AnimNode_RigidBody" then o[#o+1] = "R rigid body" end
    end)
    c = c:GetSuperStruct()
  end
  local k = {}; for t, n in pairs(kinds) do k[#k+1] = t:sub(10) .. "=" .. n end
  o[#o+1] = "N " .. table.concat(k, " ")
  return table.concat(o, "\n") .. "\n"
end
LoopAsync(60, function()
  i = i + 1; local n = i
  if n > #list then return true end
  ExecuteInGameThread(function()
    local ok, r = pcall(one, list[n])
    local f = io.open(path, "a"); f:write(ok and r or ("L " .. list[n] .. " ERROR " .. tostring(r) .. "\n")); f:close()
    if n == #list then out("survey done", n) end
  end)
  return false
end)
