-- every 33 ms: the world rotation of each cloth bone, to a file (any character)
local ch0 = me(); local mesh0 = ch0.Mesh
local list = {}
for i = 0, mesh0:GetNumBones() - 1 do
  local n = mesh0:GetBoneName(i); local s = n:ToString():lower()
  if not s:find("dummy") and not s:find("hair") and (s:find("cape") or s:find("skirt") or s:find("coat") or s:find("sleeve") or s:find("scarf") or s:find("mante") or s:find("cloak") or s:find("ribb") or s:find("cloth") or s:find("robe") or s:find("apron") or s:find("shirt")) then list[#list+1] = {s, n} end
end
list[#list+1] = {"upperarm_l", FName("upperarm_l")}; list[#list+1] = {"head", FName("head")}
local fh, i = io.open(OUT, "w"), 0
fh:write("# " .. ch0:GetFullName():match("[^.]+$") .. "\n")
LoopAsync(33, function()
  i = i + 1; if i > N then return true end
  ExecuteInGameThread(function()
    local ch = me(); if not ch or ch:GetAddress() ~= ch0:GetAddress() then return end
    local m, t = ch.Mesh, {tostring(os.clock()), tostring(ch.CharacterMovement.MovementMode)}
    for _, p in ipairs(list) do local r = m:GetSocketRotation(p[2]); t[#t+1] = string.format("%s %.1f %.1f %.1f", p[1], r.Pitch, r.Yaw, r.Roll) end
    fh:write(table.concat(t, " | ") .. "\n"); if i == N then fh:close() end
  end)
  return false
end)
