function kawaii(ch, root)   -- the physics nodes for a root bone, in every linked instance
  local r, mesh = {}, ch.Mesh
  for i = 1, #mesh.LinkedInstances do
    local l = mesh.LinkedInstances[i]
    if l:IsValid() then
      local c = l:GetClass()
      while c and c:IsValid() do
        c:ForEachProperty(function(p)
          if p:IsA(PropertyTypes.StructProperty) and p:GetStruct():GetFName():ToString() == "AnimNode_KawaiiPhysics" then
            local n = l[p:GetFName():ToString()]
            if n.RootBone.BoneName:ToString():lower() == root and n.Alpha > 0 then r[#r + 1] = {name = p:GetFName():ToString(), node = n} end
          end
        end)
        c = c:GetSuperStruct()
      end
    end
  end
  return r
end
function at(mesh, b) local v = mesh:GetSocketLocation(FName(b)); return {v.X, v.Y, v.Z} end
function sdir(mesh, a, b)   -- world direction a->b in the character's frame: forward, right, up
  local p, q = at(mesh, a), at(mesh, b); local ch = me(); local f = ch:GetActorForwardVector()
  local d = {q[1]-p[1], q[2]-p[2], q[3]-p[3]}; local l = math.sqrt(d[1]^2 + d[2]^2 + d[3]^2)
  local h = math.sqrt(f.X^2 + f.Y^2)
  return string.format("%+.2f %+.2f %+.2f", (d[1]*f.X + d[2]*f.Y)/h/l, (-d[1]*f.Y + d[2]*f.X)/h/l, d[3]/l)
end
function record(n, step)
  local i = 0
  LoopAsync(step, function()
    i = i + 1
    ExecuteInGameThread(function()
      local ch = me(); if not ch then return end; local m = ch.Mesh
      out(i * step, "mode", ch.CharacterMovement.MovementMode, "pitch", string.format("%.0f", ch:K2_GetActorRotation().Pitch), "arm", sdir(m, "upperarm_l", "lowerarm_l"), "| cape1", sdir(m, "Bone_cape_l_01", "Bone_cape_l_02"), "| cape", sdir(m, "Bone_cape_l_01", "Bone_cape_l_05"), "| thigh", sdir(m, "thigh_l", "calf_l"), "| skirt", sdir(m, "Bone_skirt_l_01", "Bone_skirt_l_02"))
    end)
    return i >= n
  end)
end
