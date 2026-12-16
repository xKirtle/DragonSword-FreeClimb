function me()
  for _, pc in ipairs(FindAllOf("DsPlayerController") or {}) do if pc:IsValid() and pc.Pawn and pc.Pawn:IsValid() then return pc.Pawn, pc end end
end
function weapons(tag)
  local ch = me()
  ch.CharacterWeaponMap:ForEach(function(k, v)
    local w = v:get()
    out(tag or "", k:get(), w:GetClass():GetFName():ToString(), "socket", w:GetAttachParentSocketName():ToString(), "data", w.CurWeaponData.AttachSocket:ToString(), "hidden", w.bHidden)
  end)
end
function play(tag, force)
  local ch = me()
  local u = StaticFindObject("/Script/DS.Default__DETUtil")
  return u:ETPCPlayActionSet(ch, ch, {TagName = FName("PC.PlayActionSet")}, {TagName = FName(tag)}, force)
end
function watch(n, step)   -- log the sword and the montage whenever they change
  local last, i = "", 0
  LoopAsync(step or 50, function()
    i = i + 1
    ExecuteInGameThread(function()
      local ch = me(); if not ch then return end
      local s = "mode " .. tostring(ch.CharacterMovement.MovementMode)
      ch.CharacterWeaponMap:ForEach(function(k, v) local w = v:get(); s = s .. " " .. k:get() .. ":" .. w:GetAttachParentSocketName():ToString() .. (w.bHidden and "(hidden)" or "") end)
      local m = ch.Mesh:GetAnimInstance():GetCurrentActiveMontage()
      s = s .. " montage " .. ((m and m:IsValid()) and m:GetFName():ToString() or "none")
      if s ~= last then last = s; out(i * (step or 50), "ms", s) end
    end)
    return i >= n
  end)
end
