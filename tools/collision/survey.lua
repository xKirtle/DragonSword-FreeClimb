-- What do the climbing mod's traces hit around here? Counts walls by component class, whether they're drawn, and how far the
-- simple collision (what the mod used up to v0.84) is from the detailed one. Run in the game with tools/cloth/p.sh (FCProbe).
-- NOTE: the game crashed once while this ran (2026-12-17). Save first.
local ch
for _, pc in ipairs(FindAllOf("DsPlayerController") or {}) do if pc:IsValid() and pc.Pawn and pc.Pawn:IsValid() then ch = pc.Pawn end end
local K = StaticFindObject("/Script/Engine.Default__KismetSystemLibrary")
local c0 = {R = 0, G = 0, B = 0, A = 0}
local function trace(a, b, complex)
  local h = {}
  local ok = K:LineTraceSingleForObjects(ch, a, b, {0}, complex, {}, 0, h, true, c0, c0, 0)
  if ok then return h end
end
local L, seen, n, walls = ch:K2_GetActorLocation(), {}, 0, 0
local function at(dx, dy, dz) return {X = L.X + dx, Y = L.Y + dy, Z = L.Z + dz} end
local function survey(R, STEP, N, LEN)
  for gx = -R, R, STEP do for gy = -R, R, STEP do
    local g = trace(at(gx, gy, 3000), at(gx, gy, -6000), false)
    if g then
      local z = g.ImpactPoint.Z - L.Z
      for k = 0, N - 1 do for _, up in ipairs({120, 400}) do
        local t = k * 2 * math.pi / N
        local a, b = at(gx, gy, z + up), at(gx + LEN * math.cos(t), gy + LEN * math.sin(t), z + up)
        local h = trace(a, b, false)
        n = n + 1
        if h and h.ImpactNormal.Z < 0.63 and h.Distance > 1 then
          walls = walls + 1
          local c = h.Component:Get()
          if c and c:IsValid() then
            local f = trace(a, b, true)
            local gap = f and math.abs(f.Distance - h.Distance) or 1e9
            local name = c:GetFullName()
            local s = seen[name]
            if not s then
              local mesh = ""
              pcall(function() mesh = c.StaticMesh:GetFName():ToString() end)
              s = {n = 0, off = 0, none = 0, class = c:GetClass():GetFName():ToString(), owner = c:GetOwner():GetClass():GetFName():ToString(), hidden = c:GetOwner().bHidden,
                   vis = c:IsVisible(), prof = c:GetCollisionProfileName():ToString(), mesh = mesh, at = h.ImpactPoint}
              s.where = string.format("%.0f %.0f %.0f", h.ImpactPoint.X, h.ImpactPoint.Y, h.ImpactPoint.Z)
              seen[name] = s
            end
            s.n = s.n + 1
            if gap == 1e9 then s.none = s.none + 1 elseif gap > 25 then s.off = s.off + 1 end
          end
        end
      end end
    end
  end end
end
survey(6000, 1000, 12, 1000)
out("from", string.format("%.0f %.0f %.0f", L.X, L.Y, L.Z), "rays", n, "walls", walls)
local by = {}
for _, s in pairs(seen) do
  local k = s.class .. " | " .. s.owner .. " | drawn " .. tostring(s.vis and not s.hidden) .. " | " .. s.prof
  local b = by[k] or {n = 0, off = 0, none = 0, parts = 0, mesh = {}}
  by[k] = b
  b.n, b.off, b.none, b.parts = b.n + s.n, b.off + s.off, b.none + s.none, b.parts + 1
  b.mesh[s.mesh] = (b.mesh[s.mesh] or 0) + s.n
end
for k, b in pairs(by) do
  local m = {}
  for x, c in pairs(b.mesh) do m[#m + 1] = {x, c} end
  table.sort(m, function(x, y) return x[2] > y[2] end)
  local t = {}
  for i = 1, math.min(5, #m) do t[i] = m[i][1] .. " " .. m[i][2] end
  out(b.n, "hits in", b.parts, "parts:", k, "| detailed elsewhere", b.off, "nothing", b.none, "|", table.concat(t, ", "))
end
