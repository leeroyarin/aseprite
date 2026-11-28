-- Six Surface lighting bands must affect the Diffuse image without changing
-- the existing smooth render or reducing painted colors to a shared palette.
local passed, failed = 0, 0
local function check(ok, name)
  if ok then passed = passed + 1; print("PASS " .. name)
  else failed = failed + 1; print("FAIL " .. name) end
end

local spr = Sprite(48, 32)
app.activeSprite = spr
app.command.EasymetricStudio{ action = "setupSurfaces" }
app.command.EasymetricStudio{
  action = "blockLayout", width = 16, height = 16, depth = 16,
  r = 220, g = 30, b = 30
}

local function render(shades)
  local prefix = app.fs.joinPath(app.fs.tempPath, "six-surface-shades-" .. shades)
  local report, raw = prefix .. ".json", prefix .. ".rgba"
  app.command.EasymetricStudio{ action = "previewStats", shades = shades,
                               out = report, raw = raw }
  local f = assert(io.open(report, "rb"))
  local stats = json.decode(f:read("a")); f:close()
  f = assert(io.open(raw, "rb"))
  local pixels = f:read("a"); f:close()
  os.remove(report); os.remove(raw)
  return stats, pixels
end

local smooth, smoothPixels = render(0)
local two, twoPixels = render(2)
local three, threePixels = render(3)
check(smooth.shades == 0 and two.shades == 2 and three.shades == 3,
      "headless shade setting is reported")
check(#smoothPixels == smooth.outW * smooth.outH * 4 and
      #twoPixels == #smoothPixels and #threePixels == #smoothPixels,
      "all outputs have the same dimensions")
check(smooth.hash ~= two.hash and two.hash ~= three.hash,
      "shade counts change the rendered Diffuse image")

local function redLevels(bytes)
  local seen = {}
  for i = 1, #bytes - 3, 4 do
    local r, g, b = bytes:byte(i, i + 2)
    -- Ignore the outline and pale top-edge accent; the block's source
    -- texture is red, so only its shaded red pixels count.
    if r > 80 and g < 50 and b < 50 then seen[r] = true end
  end
  local values = {}
  for value in pairs(seen) do values[#values + 1] = value end
  table.sort(values)
  return #values, table.concat(values, ",")
end

local n2, levels2 = redLevels(twoPixels)
local n3, levels3 = redLevels(threePixels)
print("Two-shade red levels: " .. levels2)
print("Three-shade red levels: " .. levels3)
check(n2 >= 1 and n2 <= 2, "two shades produce at most two light levels")
check(n3 >= n2 and n3 <= 3, "three shades produce at most three light levels")
spr:close()
print(string.format("TOTAL: %d Passed, %d Failed", passed, failed))
