-- TEMPORARY test helper: runs run.lua dropped in this mod's folder, on the game thread
local dir = debug.getinfo(1, "S").source:sub(2):gsub("[/\\]Scripts[/\\]main%.lua$", "")
function out(...)
  local t = {}
  for i = 1, select("#", ...) do t[i] = tostring((select(i, ...))) end
  print("[FCProbe] " .. table.concat(t, " ") .. "\n")
end
LoopAsync(200, function()
  local p = dir .. "/run.lua"
  local f = io.open(p, "r")
  if f then
    local src = f:read("a"); f:close(); os.remove(p)
    ExecuteInGameThread(function()
      local fn, err = load(src, "run")
      if not fn then out("error", err) return end
      local ok, e = pcall(fn); out(ok and "ok" or "error " .. tostring(e))
    end)
  end
  return false
end)
