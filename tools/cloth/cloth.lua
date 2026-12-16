local ch = me()
local mesh = ch.Mesh
out("who", ch:GetFullName():match("[^.]+$"), "mode", ch.CharacterMovement.MovementMode)
local ai = mesh:GetAnimInstance(); out("anim", ai:GetClass():GetFullName())
local pp = mesh.PostProcessAnimInstance; out("post", pp:IsValid() and pp:GetClass():GetFullName() or "none")
for i = 1, #mesh.LinkedInstances do local l = mesh.LinkedInstances[i]; if l:IsValid() then out("linked", i, l:GetClass():GetFullName()) end end
local function nodes(inst)
  local c = inst:GetClass()
  while c and c:IsValid() do
    c:ForEachProperty(function(p)
      if p:IsA(PropertyTypes.StructProperty) and p:GetStruct():GetFName():ToString() == "AnimNode_KawaiiPhysics" then
        local n = inst[p:GetFName():ToString()]
        local g = n.Gravity
        out("  kawaii", n.RootBone.BoneName:ToString(), "alpha", n.Alpha, string.format("gravity %.0f,%.0f,%.0f stiff %.3f damp %.2f limit %.0f", g.X, g.Y, g.Z, n.PhysicsSettings.Stiffness, n.PhysicsSettings.Damping, n.PhysicsSettings.LimitAngle), "extra", #n.AdditionalRootBones)
      end
    end)
    c = c:GetSuperStruct()
  end
end
nodes(ai)
for i = 1, #mesh.LinkedInstances do local l = mesh.LinkedInstances[i]; if l:IsValid() then nodes(l) end end
