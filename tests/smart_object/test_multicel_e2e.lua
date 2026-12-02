-- ==============================================================================
-- Opaque-Box Multi-Cel & Smart Object Command E2E Test Suite (Tiers 1-4)
-- Headless batch runner:
--   ./build/bin/aseprite -b --script tests/smart_object/test_multicel_e2e.lua
-- Optional env filters:
--   ASEPRITE_E2E_TIER=1|2|3|4
--   ASEPRITE_E2E_FILTER=<substring>
-- ==============================================================================

local tierFilter = os.getenv("ASEPRITE_E2E_TIER") or ""
local nameFilter = os.getenv("ASEPRITE_E2E_FILTER") or ""
if tierFilter == "all" then tierFilter = "" end

local addrSeed = tonumber((tostring({}):match("0x(%x+)") or "0"), 16) or 0
math.randomseed((os.time() + math.floor(os.clock() * 1e6) + addrSeed) % 2147483647)
local tmpRoot = app.fs.joinPath(
  app.fs.tempPath,
  string.format("ase_multicel_e2e_%d_%d_%d",
    os.time(), math.floor(os.clock() * 1e6), math.random(100000, 999999)))
app.fs.makeDirectory(tmpRoot)

local stats = { passed = 0, failed = 0, skipped = 0, failures = {} }

local function assert_eq(actual, expected, msg)
  if actual ~= expected then
    error(string.format("%s (expected %s, got %s)",
      msg or "assert_eq failed", tostring(expected), tostring(actual)), 2)
  end
end

local function assert_near(actual, expected, eps, msg)
  eps = eps or 1e-3
  if math.abs((actual or 0) - expected) > eps then
    error(string.format("%s (expected %.4f +- %.4f, got %s)",
      msg or "assert_near failed", expected, eps, tostring(actual)), 2)
  end
end

local function assert_true(cond, msg)
  if not cond then
    error(msg or "expected true", 2)
  end
end

local function rgba(r, g, b, a)
  return app.pixelColor.rgba(r, g, b, a == nil and 255 or a)
end

local function image_checksum(img)
  if not img then return "nil" end
  local sum = 0
  local nz = 0
  for it in img:pixels() do
    local p = it()
    if app.pixelColor.rgbaA(p) > 0 then
      nz = nz + 1
      sum = (sum + p * (it.x + 1) + (it.y + 1) * 131) % 2147483647
    end
  end
  return string.format("%dx%d:%d:%d", img.width, img.height, nz, sum)
end

local function cel_signature(layer, frame)
  local cel = layer:cel(frame)
  if not cel then return "empty" end
  return string.format("@(%d,%d)#%s", cel.position.x, cel.position.y, image_checksum(cel.image))
end

local function sprite_pixel(layer, frame, sx, sy)
  local cel = layer:cel(frame)
  if not cel then return 0 end
  local lx = sx - cel.position.x
  local ly = sy - cel.position.y
  local img = cel.image
  if lx < 0 or ly < 0 or lx >= img.width or ly >= img.height then
    return 0
  end
  return img:getPixel(lx, ly)
end

local function frame_angle(sm, frameNum)
  local props = sm.properties("smart_object_frame_transforms")
  local key = tostring(frameNum - 1)
  if props and props[key] then
    return props[key][5]
  end
  return sm.angle
end

local function as_bool(v)
  if type(v) == "boolean" then return v end
  if type(v) == "number" then return v ~= 0 end
  return false
end

local function frame_fliph(sm, frameNum)
  local props = sm.properties("smart_object_frame_transforms")
  local key = tostring(frameNum - 1)
  if props and props[key] then
    return as_bool(props[key][6])
  end
  return sm.flipH
end

local function frame_flipv(sm, frameNum)
  local props = sm.properties("smart_object_frame_transforms")
  local key = tostring(frameNum - 1)
  if props and props[key] then
    return as_bool(props[key][7])
  end
  return sm.flipV
end

local function make_asym_source(path, w, h, topLeftCol, bodyCol)
  w = w or 16
  h = h or 16
  local sp = Sprite(w, h, ColorMode.RGB)
  local img = sp.layers[1]:cel(1).image
  local cBody = bodyCol or rgba(0, 200, 80, 255)
  local cMark = topLeftCol or rgba(255, 20, 20, 255)
  for y = 2, h - 3 do
    img:drawPixel(2, y, cBody)
  end
  for x = 2, w - 3 do
    img:drawPixel(x, h - 3, cBody)
  end
  img:drawPixel(2, 2, cMark)
  img:drawPixel(3, 2, cMark)
  sp:saveAs(path)
  sp:close()
  return path
end

local function make_tagged_source(path)
  local sp = Sprite(12, 12, ColorMode.RGB)
  for f = 2, 4 do sp:newEmptyFrame(f) end
  local colors = {
    rgba(240, 30, 30),
    rgba(240, 160, 20),
    rgba(30, 220, 60),
    rgba(40, 100, 250),
  }
  for f = 1, 4 do
    local im = Image(12, 12, ColorMode.RGB)
    for y = 2, 9 do
      for x = 2, 9 do
        im:drawPixel(x, y, colors[f])
      end
    end
    im:drawPixel(2, 2, rgba(255, 255, 255))
    if sp.layers[1]:cel(f) then sp:deleteCel(sp.layers[1], f) end
    sp:newCel(sp.layers[1], f, im)
  end
  local idle = sp:newTag(1, 2); idle.name = "Idle"
  local atk = sp:newTag(3, 4); atk.name = "Attack"
  sp:saveAs(path)
  sp:close()
  return path
end

local function fill_rect(img, x0, y0, w, h, col)
  for y = y0, y0 + h - 1 do
    for x = x0, x0 + w - 1 do
      if x >= 0 and y >= 0 and x < img.width and y < img.height then
        img:drawPixel(x, y, col)
      end
    end
  end
end

local function count_color(img, targetCol)
  if not img then return 0 end
  local n = 0
  for it in img:pixels() do
    if it() == targetCol then n = n + 1 end
  end
  return n
end

local function run_test(tier, name, fn)
  if tierFilter ~= "" and tostring(tier) ~= tierFilter then
    stats.skipped = stats.skipped + 1
    return
  end
  if nameFilter ~= "" and not string.find(name, nameFilter, 1, true) then
    stats.skipped = stats.skipped + 1
    return
  end
  local ok, err = pcall(fn)
  -- Close any leftover open sprites so tests remain isolated
  while app.activeSprite do
    pcall(function() app.activeSprite:close() end)
  end
  if ok then
    stats.passed = stats.passed + 1
    print(string.format("[PASS] [Tier %d] %s", tier, name))
  else
    stats.failed = stats.failed + 1
    table.insert(stats.failures, { tier = tier, name = name, err = tostring(err) })
    print(string.format("[FAIL] [Tier %d] %s: %s", tier, name, tostring(err)))
  end
end

-- ==============================================================================
-- TIER 1: Core Multi-Cel & Smart Object Command Paths (>= 5 tests)
-- ==============================================================================

run_test(1, "T1_so_rotate_mask_vs_canvas", function()
  local src = make_asym_source(app.fs.joinPath(tmpRoot, "t1_rot.aseprite"), 16, 16)
  local spr = Sprite(64, 64, ColorMode.RGB)
  for f = 2, 4 do spr:newEmptyFrame(f) end
  app.command.PlaceSmartObject{ filename = src, name = "SO", x = 16, y = 16, ui = false }
  local sm = spr.layers[2]
  app.command.PlaceSmartObject{ filename = src, name = "SO2", x = 36, y = 16, ui = false }
  local sm2 = spr.layers[3]

  local f1Before = cel_signature(sm, 1)
  local f4Before = cel_signature(sm, 4)
  local f1Before2 = cel_signature(sm2, 1)
  local f4Before2 = cel_signature(sm2, 4)

  -- Select frames 2..3 across both SO layers via app.range
  app.activeLayer = sm
  app.activeFrame = 2
  app.range:clear()
  app.range.layers = { sm, sm2 }
  app.range.frames = { 2, 3 }

  app.command.Rotate{ target = "mask", angle = 90 }
  assert_near(frame_angle(sm, 1), 0, 1e-3, "SO1 Frame 1 angle untouched")
  assert_near(frame_angle(sm, 2), 90, 1e-3, "SO1 Frame 2 rotated +90")
  assert_near(frame_angle(sm, 3), 90, 1e-3, "SO1 Frame 3 rotated +90")
  assert_near(frame_angle(sm, 4), 0, 1e-3, "SO1 Frame 4 angle untouched")
  assert_near(frame_angle(sm2, 1), 0, 1e-3, "SO2 Frame 1 angle untouched")
  assert_near(frame_angle(sm2, 2), 90, 1e-3, "SO2 Frame 2 rotated +90")
  assert_near(frame_angle(sm2, 3), 90, 1e-3, "SO2 Frame 3 rotated +90")
  assert_near(frame_angle(sm2, 4), 0, 1e-3, "SO2 Frame 4 angle untouched")
  assert_eq(cel_signature(sm, 1), f1Before, "SO1 Frame 1 pixels untouched")
  assert_eq(cel_signature(sm, 4), f4Before, "SO1 Frame 4 pixels untouched")
  assert_eq(cel_signature(sm2, 1), f1Before2, "SO2 Frame 1 pixels untouched")
  assert_eq(cel_signature(sm2, 4), f4Before2, "SO2 Frame 4 pixels untouched")
  assert_true(cel_signature(sm, 2) ~= f1Before, "SO1 Frame 2 pixels changed")
  assert_eq(cel_signature(sm, 2), cel_signature(sm, 3), "SO1 Frames 2 and 3 rotated identically")
  -- Directional pixel check under +90 CW: TL (2,2)->TR (13,2) red, BL (2,13)->TL (2,2) green, BR (13,13)<-TR (13,2) clear
  assert_eq(sprite_pixel(sm, 2, 18, 18), rgba(0, 200, 80, 255), "SO1 f2 TL received rotated BL green corner")
  assert_eq(sprite_pixel(sm, 2, 29, 29), 0, "SO1 f2 BR cleared after +90 rotation")
  assert_eq(sprite_pixel(sm, 2, 29, 18), rgba(255, 20, 20, 255), "SO1 f2 red marker rotated to TR")

  -- Rotate 180 and -90 on selected frames
  app.command.Rotate{ target = "mask", angle = 180 }
  assert_near(frame_angle(sm, 2), 270, 1e-3, "SO1 Frame 2 angle = 270 after +180")
  assert_near(frame_angle(sm2, 3), 270, 1e-3, "SO2 Frame 3 angle = 270 after +180")
  assert_near(frame_angle(sm, 1), 0, 1e-3, "SO1 Frame 1 still 0")

  app.command.Rotate{ target = "mask", angle = -90 }
  assert_near(frame_angle(sm, 2), 180, 1e-3, "SO1 Frame 2 angle = 180 after -90")
  assert_near(frame_angle(sm, 3), 180, 1e-3, "SO1 Frame 3 angle = 180 after -90")
  assert_near(frame_angle(sm2, 2), 180, 1e-3, "SO2 Frame 2 angle = 180 after -90")
  assert_near(frame_angle(sm2, 3), 180, 1e-3, "SO2 Frame 3 angle = 180 after -90")

  -- Single Undo reverts -90
  app.command.Undo()
  assert_near(frame_angle(sm, 2), 270, 1e-3, "Undo restores 270 on SO1 f2")
  assert_near(frame_angle(sm, 3), 270, 1e-3, "Undo restores 270 on SO1 f3")
  assert_near(frame_angle(sm2, 2), 270, 1e-3, "Undo restores 270 on SO2 f2")
  assert_near(frame_angle(sm2, 3), 270, 1e-3, "Undo restores 270 on SO2 f3")
  app.command.Redo()
  assert_near(frame_angle(sm, 2), 180, 1e-3, "Redo restores 180 on SO1 f2")
  assert_near(frame_angle(sm2, 3), 180, 1e-3, "Redo restores 180 on SO2 f3")

  -- Whole-sprite Rotate (no target / target=canvas) updates ALL frames including existing frame transforms
  local preWhole1 = cel_signature(sm, 1)
  local preWhole2 = cel_signature(sm, 2)
  local preWhole3 = cel_signature(sm, 3)
  app.range:clear()
  app.command.Rotate{ angle = 90 }
  assert_near(frame_angle(sm, 1), 90, 1e-3, "Whole-sprite rotate updates SO1 f1 from 0 to 90")
  assert_near(frame_angle(sm, 2), 270, 1e-3, "Whole-sprite rotate updates SO1 f2 from 180 to 270")
  assert_near(frame_angle(sm, 3), 270, 1e-3, "Whole-sprite rotate updates SO1 f3 from 180 to 270")
  assert_near(frame_angle(sm, 4), 90, 1e-3, "Whole-sprite rotate updates SO1 f4 from 0 to 90")
  assert_near(frame_angle(sm2, 1), 90, 1e-3, "Whole-sprite rotate updates SO2 f1 to 90")
  assert_near(frame_angle(sm2, 3), 270, 1e-3, "Whole-sprite rotate updates SO2 f3 to 270")
  assert_true(cel_signature(sm, 1) ~= preWhole1 and cel_signature(sm, 3) ~= preWhole3, "Whole-sprite rotate re-rendered cels")

  app.command.Undo()
  assert_near(frame_angle(sm, 1), 0, 1e-3, "Undo whole-sprite rotate restores SO1 f1")
  assert_near(frame_angle(sm, 2), 180, 1e-3, "Undo whole-sprite rotate restores SO1 f2")
  assert_near(frame_angle(sm, 3), 180, 1e-3, "Undo whole-sprite rotate restores SO1 f3")
  assert_near(frame_angle(sm2, 2), 180, 1e-3, "Undo whole-sprite rotate restores SO2 f2")
  assert_eq(cel_signature(sm, 1), preWhole1, "Undo whole-sprite rotate restores SO1 f1 pixels")
  assert_eq(cel_signature(sm, 2), preWhole2, "Undo whole-sprite rotate restores SO1 f2 pixels")
end)

run_test(1, "T1_so_flip_mask_vs_canvas", function()
  local src = make_asym_source(app.fs.joinPath(tmpRoot, "t1_flip.aseprite"), 16, 16)
  local spr = Sprite(64, 64, ColorMode.RGB)
  for f = 2, 3 do spr:newEmptyFrame(f) end
  app.command.PlaceSmartObject{ filename = src, name = "SO", x = 16, y = 16, ui = false }
  local sm = spr.layers[2]
  app.command.PlaceSmartObject{ filename = src, name = "SO2", x = 36, y = 16, ui = false }
  local sm2 = spr.layers[3]
  local f1Sig = cel_signature(sm, 1)
  local f1Sig2 = cel_signature(sm2, 1)

  app.activeLayer = sm
  app.activeFrame = 2
  app.range:clear()
  app.range.layers = { sm, sm2 }
  app.range.frames = { 2, 3 }

  app.command.Flip{ target = "mask", orientation = "horizontal" }
  assert_true(not frame_fliph(sm, 1) and not frame_fliph(sm2, 1), "Frame 1 flipH untouched")
  assert_true(frame_fliph(sm, 2) and frame_fliph(sm, 3), "SO1 f2/f3 flipH = true")
  assert_true(frame_fliph(sm2, 2) and frame_fliph(sm2, 3), "SO2 f2/f3 flipH = true")
  assert_eq(cel_signature(sm, 1), f1Sig, "SO1 f1 pixels untouched")
  assert_eq(cel_signature(sm2, 1), f1Sig2, "SO2 f1 pixels untouched")
  assert_true(cel_signature(sm, 2) ~= f1Sig, "SO1 f2 pixels flipped")
  -- Directional pixel check distinguishes Flip H from Flip V / Rotate 180
  assert_eq(sprite_pixel(sm, 2, 18, 18), 0, "SO1 f2 TL red marker cleared after Flip H")
  assert_eq(sprite_pixel(sm, 2, 29, 18), rgba(255, 20, 20, 255), "SO1 f2 TR red marker present after Flip H")
  assert_eq(sprite_pixel(sm, 2, 18, 24), 0, "SO1 f2 left vertical bar cleared after Flip H")
  assert_eq(sprite_pixel(sm, 2, 29, 24), rgba(0, 200, 80, 255), "SO1 f2 vertical bar mirrored to right after Flip H")
  assert_eq(sprite_pixel(sm, 2, 29, 29), rgba(0, 200, 80, 255), "SO1 f2 BR green corner present after Flip H")

  app.command.Flip{ target = "mask", orientation = "vertical" }
  assert_true(not frame_flipv(sm, 1) and not frame_flipv(sm2, 1), "Frame 1 flipV untouched")
  assert_true(frame_flipv(sm, 2) and frame_flipv(sm, 3), "SO1 f2/f3 flipV = true")
  assert_true(frame_flipv(sm2, 2) and frame_flipv(sm2, 3), "SO2 f2/f3 flipV = true")
  -- After Flip H + Flip V, red marker moves to BR (29, 29), TR (29, 18) gets BL green, and BL (18, 29) clears
  assert_eq(sprite_pixel(sm, 2, 29, 18), rgba(0, 200, 80, 255), "SO1 f2 TR received mirrored BL green after Flip V")
  assert_eq(sprite_pixel(sm, 2, 18, 29), 0, "SO1 f2 BL cleared after Flip V")
  assert_eq(sprite_pixel(sm, 2, 29, 29), rgba(255, 20, 20, 255), "SO1 f2 BR red present after Flip H+V")

  app.command.Undo()
  assert_true(not frame_flipv(sm, 2) and not frame_flipv(sm, 3), "Single Undo reverts flipV on SO1")
  assert_true(not frame_flipv(sm2, 2) and not frame_flipv(sm2, 3), "Single Undo reverts flipV on SO2")
  app.command.Redo()
  assert_true(frame_flipv(sm, 2) and frame_flipv(sm, 3), "Single Redo reapplies flipV on SO1")
  assert_true(frame_flipv(sm2, 2) and frame_flipv(sm2, 3), "Single Redo reapplies flipV on SO2")

  -- Whole-sprite Flip updates all frames
  local preWholeSig1 = cel_signature(sm, 1)
  local preWholeSig3 = cel_signature(sm, 3)
  app.range:clear()
  app.command.Flip{ orientation = "horizontal" }
  assert_true(frame_fliph(sm, 1) and frame_fliph(sm2, 1), "Whole-sprite flip updates f1 flipH to true")
  assert_true(not frame_fliph(sm, 2) and not frame_fliph(sm, 3), "Whole-sprite flip toggles SO1 f2/f3 flipH back to false")
  assert_true(not frame_fliph(sm2, 2) and not frame_fliph(sm2, 3), "Whole-sprite flip toggles SO2 f2/f3 flipH back to false")
  assert_true(cel_signature(sm, 1) ~= preWholeSig1 and cel_signature(sm, 3) ~= preWholeSig3, "Whole-sprite flip updated pixels")
  app.command.Undo()
  assert_true(not frame_fliph(sm, 1) and frame_fliph(sm, 3), "Undo whole-sprite flip restores SO1")
  assert_eq(cel_signature(sm, 1), preWholeSig1, "Undo whole-sprite flip restores f1 pixels")
  app.command.Redo()
  assert_true(frame_fliph(sm, 1) and not frame_fliph(sm, 3), "Redo whole-sprite flip reapplies SO1")
end)

run_test(1, "T1_multicel_fill_single_tx", function()
  local spr = Sprite(32, 32, ColorMode.RGB)
  local bg = spr.layers[1]
  local l1 = spr:newLayer()
  local l2 = spr:newLayer()
  local l3 = spr:newLayer()
  spr:deleteLayer(bg)
  spr:newEmptyFrame(2)
  spr:newEmptyFrame(3)

  local baseCol = rgba(10, 20, 30)
  local fillCol = rgba(230, 40, 40)
  for _, lyr in ipairs({l1, l3}) do
    for f = 1, 3 do
      local im = Image(32, 32, ColorMode.RGB)
      fill_rect(im, 0, 0, 32, 32, baseCol)
      if lyr:cel(f) then spr:deleteCel(lyr, f) end
      spr:newCel(lyr, f, im)
    end
  end
  -- l2 uses trimmed offset cels (12x12 at Point(2, 2)) covering (2..13, 2..13)
  for f = 1, 3 do
    local im = Image(12, 12, ColorMode.RGB)
    fill_rect(im, 0, 0, 12, 12, baseCol)
    if l2:cel(f) then spr:deleteCel(l2, f) end
    spr:newCel(l2, f, im, Point(2, 2))
  end

  app.activeLayer = l1
  app.activeFrame = 1
  app.fgColor = Color{ r = 230, g = 40, b = 40, a = 255 }
  spr.selection:select(Rectangle(4, 4, 8, 8)) -- 64 px

  app.range:clear()
  app.range.layers = { l1, l2 }
  app.range.frames = { 1, 2 }

  app.command.Fill()

  -- Selected cels (l1/l2 x f1/f2) must have 64 red pixels
  for _, lyr in ipairs({l1, l2}) do
    for f = 1, 2 do
      assert_eq(count_color(lyr:cel(f).image, fillCol), 64,
        string.format("Selected %s f%d must be filled", lyr.name, f))
    end
    assert_eq(count_color(lyr:cel(3).image, fillCol), 0,
      string.format("Unselected %s f3 untouched", lyr.name))
  end
  for f = 1, 3 do
    assert_eq(count_color(l3:cel(f).image, fillCol), 0,
      string.format("Unselected l3 f%d untouched", f))
  end

  -- Single Undo reverts all 4 cels
  app.command.Undo()
  for _, lyr in ipairs({l1, l2}) do
    for f = 1, 2 do
      assert_eq(count_color(lyr:cel(f).image, fillCol), 0, "Single Undo clears " .. lyr.name .. " f" .. f)
    end
  end
  app.command.Redo()
  for _, lyr in ipairs({l1, l2}) do
    for f = 1, 2 do
      assert_eq(count_color(lyr:cel(f).image, fillCol), 64, "Single Redo restores " .. lyr.name .. " f" .. f)
    end
  end
end)

run_test(1, "T1_multicel_stroke_single_tx", function()
  local spr = Sprite(32, 32, ColorMode.RGB)
  local bg = spr.layers[1]
  local l1 = spr:newLayer()
  local l2 = spr:newLayer()
  spr:deleteLayer(bg)
  spr:newEmptyFrame(2)
  spr:newEmptyFrame(3)

  for f = 1, 3 do
    local im = Image(32, 32, ColorMode.RGB)
    if l1:cel(f) then spr:deleteCel(l1, f) end
    spr:newCel(l1, f, im)
    -- l2 uses trimmed offset cels (16x16 at Point(4, 4)) covering (4..19, 4..19)
    local im2 = Image(16, 16, ColorMode.RGB)
    if l2:cel(f) then spr:deleteCel(l2, f) end
    spr:newCel(l2, f, im2, Point(4, 4))
  end

  app.activeLayer = l1
  app.activeFrame = 2
  local strokeCol = rgba(20, 220, 40)
  app.fgColor = Color{ r = 20, g = 220, b = 40, a = 255 }
  spr.selection:select(Rectangle(6, 6, 10, 10))

  app.range:clear()
  app.range.layers = { l1, l2 }
  app.range.frames = { 2, 3 }

  app.command.Stroke()

  -- A 10x10 rectangle border has 36 perimeter pixels and empty center
  for _, lyr in ipairs({l1, l2}) do
    assert_eq(count_color(lyr:cel(1).image, strokeCol), 0, lyr.name .. " f1 untouched")
    for f = 2, 3 do
      local im = lyr:cel(f).image
      assert_eq(count_color(im, strokeCol), 36, lyr.name .. " f" .. f .. " stroked perimeter = 36")
      assert_eq(sprite_pixel(lyr, f, 10, 10), 0, "Interior of stroked rect stays empty")
    end
  end

  app.command.Undo()
  for _, lyr in ipairs({l1, l2}) do
    for f = 2, 3 do
      assert_eq(count_color(lyr:cel(f).image, strokeCol), 0, "Single Undo removes stroke from " .. lyr.name .. " f" .. f)
    end
  end
  app.command.Redo()
  for _, lyr in ipairs({l1, l2}) do
    for f = 2, 3 do
      assert_eq(count_color(lyr:cel(f).image, strokeCol), 36, "Single Redo restores stroke on " .. lyr.name .. " f" .. f)
    end
  end
end)

run_test(1, "T1_multicel_rotate_normal_and_so_single_tx", function()
  local src = make_asym_source(app.fs.joinPath(tmpRoot, "t1_rot_mix.aseprite"), 16, 16)
  local spr = Sprite(32, 32, ColorMode.RGB)
  local bg = spr.layers[1]
  local l1 = spr:newLayer(); l1.name = "FullNorm"
  local l2 = spr:newLayer(); l2.name = "TrimNorm"
  spr:deleteLayer(bg)
  spr:newEmptyFrame(2)
  spr:newEmptyFrame(3)

  local red = rgba(240, 30, 30)
  local blue = rgba(30, 80, 240)
  for f = 1, 3 do
    local i1 = Image(32, 32, ColorMode.RGB)
    fill_rect(i1, 4, 4, 4, 4, red)
    spr:newCel(l1, f, i1)

    local i2 = Image(12, 12, ColorMode.RGB)
    fill_rect(i2, 2, 2, 4, 4, blue) -- sprite (6..9, 6..9)
    spr:newCel(l2, f, i2, Point(4, 4))
  end

  app.command.PlaceSmartObject{ filename = src, name = "SO", x = 8, y = 8, ui = false }
  local sm = app.activeLayer

  spr.selection:deselect()
  app.activeLayer = l1
  app.activeFrame = 1
  app.range:clear()
  app.range.layers = { l1, l2, sm }
  app.range.frames = { 1, 2 }

  app.command.Rotate{ target = "mask", angle = 90 }

  for f = 1, 2 do
    assert_eq(sprite_pixel(l1, f, 4, 4), 0, "l1 f" .. f .. " old origin cleared")
    assert_eq(sprite_pixel(l1, f, 24, 4), red, "l1 f" .. f .. " rotated +90 CW TL")
    assert_eq(sprite_pixel(l1, f, 27, 7), red, "l1 f" .. f .. " rotated +90 CW BR")
    assert_eq(sprite_pixel(l2, f, 6, 6), 0, "l2 f" .. f .. " old trimmed origin cleared")
    assert_eq(sprite_pixel(l2, f, 22, 6), blue, "l2 f" .. f .. " trimmed rotated +90 CW TL")
    assert_eq(sprite_pixel(l2, f, 25, 9), blue, "l2 f" .. f .. " trimmed rotated +90 CW BR")
    assert_near(frame_angle(sm, f), 90, 1e-3, "SO f" .. f .. " rotated +90")
    assert_eq(sprite_pixel(sm, f, 10, 10), rgba(0, 200, 80), "SO f" .. f .. " TL green after +90")
    assert_eq(sprite_pixel(sm, f, 21, 10), rgba(255, 20, 20), "SO f" .. f .. " TR red after +90")
    assert_eq(sprite_pixel(sm, f, 21, 21), 0, "SO f" .. f .. " BR clear after +90")
  end
  -- Frame 3 untouched across all 3 layers
  assert_eq(sprite_pixel(l1, 3, 4, 4), red, "l1 f3 untouched")
  assert_eq(sprite_pixel(l1, 3, 24, 4), 0, "l1 f3 not rotated")
  assert_eq(sprite_pixel(l2, 3, 6, 6), blue, "l2 f3 untouched")
  assert_eq(sprite_pixel(l2, 3, 22, 6), 0, "l2 f3 not rotated")
  assert_near(frame_angle(sm, 3), 0, 1e-3, "SO f3 untouched")
  assert_eq(sprite_pixel(sm, 3, 10, 10), rgba(255, 20, 20), "SO f3 TL red untouched")

  -- Single Undo reverts all 6 selected cels
  app.command.Undo()
  for f = 1, 2 do
    assert_eq(sprite_pixel(l1, f, 4, 4), red, "Undo restores l1 f" .. f)
    assert_eq(sprite_pixel(l1, f, 24, 4), 0, "Undo clears rotated l1 f" .. f)
    assert_eq(sprite_pixel(l2, f, 6, 6), blue, "Undo restores l2 f" .. f)
    assert_eq(sprite_pixel(l2, f, 22, 6), 0, "Undo clears rotated l2 f" .. f)
    assert_near(frame_angle(sm, f), 0, 1e-3, "Undo restores SO f" .. f)
  end

  -- Single Redo reapplies all 6 selected cels
  app.command.Redo()
  for f = 1, 2 do
    assert_eq(sprite_pixel(l1, f, 24, 4), red, "Redo rotates l1 f" .. f)
    assert_eq(sprite_pixel(l2, f, 22, 6), blue, "Redo rotates l2 f" .. f)
    assert_near(frame_angle(sm, f), 90, 1e-3, "Redo rotates SO f" .. f)
  end
end)

-- ==============================================================================
-- TIER 2: Boundaries, Guards, Locked/Hidden, Linked & Empty Cels (>= 5 tests)
-- ==============================================================================

run_test(2, "T2_locked_hidden_layers_skipped", function()
  local src = make_asym_source(app.fs.joinPath(tmpRoot, "t2_guard.aseprite"), 16, 16)
  local spr = Sprite(48, 48, ColorMode.RGB)
  local lEdit = spr.layers[1]
  local lLock = spr:newLayer()
  local lHide = spr:newLayer()
  local grpLock = spr:newGroup(); grpLock.name = "LockedGroup"
  local childInLockGrp = spr:newLayer(); childInLockGrp.name = "ChildInLock"; childInLockGrp.parent = grpLock
  local grpHide = spr:newGroup(); grpHide.name = "HiddenGroup"
  local childInHideGrp = spr:newLayer(); childInHideGrp.name = "ChildInHide"; childInHideGrp.parent = grpHide
  spr:newEmptyFrame(2)

  local origCol = rgba(30, 30, 200)
  for _, lyr in ipairs({lEdit, lLock, lHide, childInLockGrp, childInHideGrp}) do
    for f = 1, 2 do
      local im = Image(48, 48, ColorMode.RGB)
      fill_rect(im, 4, 4, 8, 8, origCol)
      if lyr:cel(f) then spr:deleteCel(lyr, f) end
      spr:newCel(lyr, f, im)
    end
  end

  app.command.PlaceSmartObject{ filename = src, name = "LockedSO", x = 16, y = 16, ui = false }
  local smLocked = app.activeLayer
  smLocked.isEditable = false

  app.command.PlaceSmartObject{ filename = src, name = "HiddenSO", x = 24, y = 16, ui = false }
  local smHidden = app.activeLayer
  smHidden.isVisible = false

  app.command.PlaceSmartObject{ filename = src, name = "SOInLockGrp", x = 8, y = 24, ui = false }
  local soInLockGrp = app.activeLayer
  soInLockGrp.parent = grpLock

  app.command.PlaceSmartObject{ filename = src, name = "SOInHideGrp", x = 28, y = 24, ui = false }
  local soInHideGrp = app.activeLayer
  soInHideGrp.parent = grpHide

  lLock.isEditable = false
  lHide.isVisible = false
  grpLock.isEditable = false
  grpHide.isVisible = false

  local protected = {
    { lLock, "Locked normal" },
    { lHide, "Hidden normal" },
    { smLocked, "Locked SO" },
    { smHidden, "Hidden SO" },
    { childInLockGrp, "Normal in locked group" },
    { soInLockGrp, "SO in locked group" },
    { childInHideGrp, "Normal in hidden group" },
    { soInHideGrp, "SO in hidden group" },
  }
  local beforeSigs = {}
  for i, entry in ipairs(protected) do
    beforeSigs[i] = { cel_signature(entry[1], 1), cel_signature(entry[1], 2) }
  end

  app.activeLayer = lEdit
  app.activeFrame = 1
  local fillCol = rgba(240, 50, 50)
  app.fgColor = Color{ r = 240, g = 50, b = 50, a = 255 }
  spr.selection:select(Rectangle(10, 18, 6, 6))

  app.range:clear()
  app.range.layers = {
    lEdit, lLock, lHide, smLocked, smHidden,
    childInLockGrp, soInLockGrp, childInHideGrp, soInHideGrp
  }
  app.range.frames = { 1, 2 }

  app.command.Fill()
  app.command.Stroke()
  spr.selection:deselect()
  app.command.Rotate{ target = "mask", angle = 90 }
  app.command.Flip{ target = "mask", orientation = "horizontal" }

  for i, entry in ipairs(protected) do
    local lyr, label = entry[1], entry[2]
    assert_eq(cel_signature(lyr, 1), beforeSigs[i][1], label .. " f1 untouched")
    assert_eq(cel_signature(lyr, 2), beforeSigs[i][2], label .. " f2 untouched")
    if lyr.isSmartObject then
      assert_near(frame_angle(lyr, 1), 0, 1e-3, label .. " f1 angle=0")
      assert_near(frame_angle(lyr, 2), 0, 1e-3, label .. " f2 angle=0")
    end
  end
  assert_true(count_color(lEdit:cel(1).image, fillCol) == 36, "Editable visible layer f1 received fill/stroke")
  assert_true(count_color(lEdit:cel(2).image, fillCol) == 36, "Editable visible layer f2 received fill/stroke")
  -- (10..15, 18..23) -> Rotate +90 CW (24..29, 10..15) -> Flip H (18..23, 10..15)
  assert_eq(sprite_pixel(lEdit, 1, 10, 18), 0, "Editable f1 pre-transform pos cleared")
  assert_eq(sprite_pixel(lEdit, 1, 20, 12), fillCol, "Editable f1 rotated+flipped to (18..23, 10..15)")
  assert_eq(sprite_pixel(lEdit, 2, 20, 12), fillCol, "Editable f2 rotated+flipped to (18..23, 10..15)")
end)

run_test(2, "T2_linked_cels_no_double_op", function()
  local src = make_asym_source(app.fs.joinPath(tmpRoot, "t2_link_so.aseprite"), 16, 16)
  local spr = Sprite(48, 48, ColorMode.RGB)
  local bg = spr.layers[1]
  local l1 = spr:newLayer()
  spr:deleteLayer(bg)
  local im = Image(48, 48, ColorMode.RGB)
  local marker = rgba(250, 200, 10)
  fill_rect(im, 4, 4, 4, 4, marker)
  spr:newCel(l1, 1, im)
  app.activeLayer = l1
  app.activeFrame = 1
  app.command.NewFrame{ content = "cellinked" }
  app.command.NewFrame{ content = "cellinked" }
  assert_eq(#spr.frames, 3, "3 linked frames created")

  app.range:clear()
  app.range.layers = { l1 }
  app.range.frames = { 1, 2, 3 }

  -- Fill on linked cels must fill cleanly once
  local red = rgba(220, 20, 20)
  app.fgColor = Color{ r = 220, g = 20, b = 20, a = 255 }
  spr.selection:select(Rectangle(0, 0, 3, 3))
  app.command.Fill()
  assert_eq(count_color(l1:cel(1).image, red), 9, "Linked cels filled cleanly")
  assert_eq(count_color(l1:cel(2).image, red), 9, "Linked frame 2 shares filled cel")
  app.command.Undo()
  assert_eq(count_color(l1:cel(1).image, red), 0, "Undo linked Fill")
  app.command.Redo()
  assert_eq(count_color(l1:cel(3).image, red), 9, "Redo linked Fill")

  -- Stroke on linked cels
  local green = rgba(20, 220, 40)
  app.fgColor = Color{ r = 20, g = 220, b = 40, a = 255 }
  spr.selection:select(Rectangle(10, 10, 6, 6))
  app.command.Stroke()
  assert_eq(count_color(l1:cel(1).image, green), 20, "Linked cels stroked cleanly")
  app.command.Undo()
  assert_eq(count_color(l1:cel(1).image, green), 0, "Undo linked Stroke")
  app.command.Redo()
  assert_eq(count_color(l1:cel(2).image, green), 20, "Redo linked Stroke")

  -- Rotate +90 CW on 3 linked frames: must apply ONCE (+90 -> (40..43, 4..7)), NOT 3x (+270 -> (4..7, 40..43))!
  spr.selection:deselect()
  app.command.Rotate{ target = "mask", angle = 90 }
  assert_eq(sprite_pixel(l1, 1, 4, 4), 0, "Linked rotate old origin cleared")
  assert_eq(sprite_pixel(l1, 1, 40, 4), marker, "Linked f1 rotated once (+90)")
  assert_eq(sprite_pixel(l1, 2, 40, 4), marker, "Linked f2 shares +90 rotation")
  assert_eq(sprite_pixel(l1, 1, 4, 40), 0, "Not triple-rotated (+270)")
  app.command.Undo()
  assert_eq(sprite_pixel(l1, 1, 4, 4), marker, "Undo linked Rotate restores (4,4)")
  app.command.Redo()
  assert_eq(sprite_pixel(l1, 1, 40, 4), marker, "Redo linked Rotate restores (40,4)")

  -- Part B: Linked 1-frame SO placed across 3 host frames; select frames {2, 3} -> no double rotate, f1 untouched
  app.command.PlaceSmartObject{ filename = src, name = "LinkedSO", x = 16, y = 16, ui = false }
  local sm = app.activeLayer
  app.activeFrame = 2
  app.range:clear()
  app.range.layers = { sm }
  app.range.frames = { 2, 3 }
  app.command.Rotate{ target = "mask", angle = 90 }
  assert_near(frame_angle(sm, 1), 0, 1e-3, "Linked SO unselected f1 untouched")
  assert_near(frame_angle(sm, 2), 90, 1e-3, "Linked SO f2 rotated once (+90)")
  assert_near(frame_angle(sm, 3), 90, 1e-3, "Linked SO f3 rotated once (+90)")
  app.command.Undo()
  assert_near(frame_angle(sm, 2), 0, 1e-3, "Undo linked SO rotate f2")
  assert_near(frame_angle(sm, 3), 0, 1e-3, "Undo linked SO rotate f3")
  app.command.Redo()
  assert_near(frame_angle(sm, 2), 90, 1e-3, "Redo linked SO rotate f2")
  assert_near(frame_angle(sm, 3), 90, 1e-3, "Redo linked SO rotate f3")
end)

run_test(2, "T2_empty_cels_in_range", function()
  local spr = Sprite(32, 32, ColorMode.RGB)
  local bg = spr.layers[1]
  local l1 = spr:newLayer()
  local l2 = spr:newLayer()
  spr:deleteLayer(bg)
  spr:newEmptyFrame(2)
  spr:newEmptyFrame(3)

  -- Leave l1 frame 2 empty and l2 frames 1,3 empty; populate l1 f1, f3 and l2 f2
  local cA = rgba(200, 40, 200)
  local im1 = Image(32, 32, ColorMode.RGB); fill_rect(im1, 2, 2, 4, 4, cA)
  local im3 = Image(32, 32, ColorMode.RGB); fill_rect(im3, 2, 2, 4, 4, cA)
  spr:newCel(l1, 1, im1)
  spr:newCel(l1, 3, im3)
  local im2 = Image(32, 32, ColorMode.RGB); fill_rect(im2, 10, 10, 4, 4, cA)
  spr:newCel(l2, 2, im2)

  assert_true(l1:cel(2) == nil, "l1 f2 is empty")
  assert_true(l2:cel(1) == nil, "l2 f1 is empty")
  assert_true(l2:cel(3) == nil, "l2 f3 is empty")

  app.activeLayer = l1
  app.activeFrame = 1
  app.range:clear()
  app.range.layers = { l1, l2 }
  app.range.frames = { 1, 2, 3 }

  local blue = rgba(30, 80, 240)
  app.fgColor = Color{ r = 30, g = 80, b = 240, a = 255 }
  spr.selection:select(Rectangle(20, 20, 4, 4))
  app.command.Fill()
  assert_true(l1:cel(2) == nil, "l1 f2 remained nil after Fill")
  assert_true(l2:cel(1) == nil, "l2 f1 remained nil after Fill")
  assert_true(l2:cel(3) == nil, "l2 f3 remained nil after Fill")
  assert_eq(count_color(l1:cel(1).image, blue), 16, "l1 f1 filled")
  assert_eq(count_color(l1:cel(3).image, blue), 16, "l1 f3 filled")
  assert_eq(count_color(l2:cel(2).image, blue), 16, "l2 f2 filled")

  app.command.Undo()
  assert_eq(count_color(l1:cel(3).image, blue), 0, "Undo Fill l1 f3")
  assert_eq(count_color(l2:cel(2).image, blue), 0, "Undo Fill l2 f2")
  assert_true(l1:cel(2) == nil and l2:cel(1) == nil and l2:cel(3) == nil, "Empty cels stay nil on Undo")
  app.command.Redo()
  assert_eq(count_color(l1:cel(3).image, blue), 16, "Redo Fill l1 f3")
  assert_eq(count_color(l2:cel(2).image, blue), 16, "Redo Fill l2 f2")

  local yellow = rgba(240, 220, 30)
  app.fgColor = Color{ r = 240, g = 220, b = 30, a = 255 }
  spr.selection:select(Rectangle(14, 14, 5, 5))
  app.command.Stroke()
  assert_true(l1:cel(2) == nil and l2:cel(1) == nil and l2:cel(3) == nil, "Empty cels stay nil after Stroke")
  assert_eq(count_color(l1:cel(1).image, yellow), 16, "l1 f1 stroked")
  assert_eq(count_color(l2:cel(2).image, yellow), 16, "l2 f2 stroked")

  spr.selection:deselect()
  app.command.Rotate{ target = "mask", angle = 90 }
  assert_true(l1:cel(2) == nil and l2:cel(1) == nil and l2:cel(3) == nil, "Empty cels stay nil after Rotate")
  assert_eq(sprite_pixel(l1, 1, 2, 2), 0, "l1 f1 old origin cleared on Rotate")
  assert_eq(sprite_pixel(l1, 1, 27, 3), cA, "l1 f1 rotated +90 CW")
  assert_eq(sprite_pixel(l1, 3, 27, 3), cA, "l1 f3 rotated +90 CW")
  assert_eq(sprite_pixel(l2, 2, 10, 10), 0, "l2 f2 old origin cleared on Rotate")
  assert_eq(sprite_pixel(l2, 2, 19, 11), cA, "l2 f2 rotated +90 CW")

  app.command.Undo()
  assert_eq(sprite_pixel(l1, 1, 2, 2), cA, "Undo sparse Rotate restores l1 f1")
  assert_eq(sprite_pixel(l2, 2, 10, 10), cA, "Undo sparse Rotate restores l2 f2")
  assert_true(l1:cel(2) == nil and l2:cel(1) == nil and l2:cel(3) == nil, "Empty cels stay nil on Undo Rotate")
  app.command.Redo()
  assert_eq(sprite_pixel(l1, 1, 27, 3), cA, "Redo sparse Rotate l1 f1")
  assert_eq(sprite_pixel(l2, 2, 19, 11), cA, "Redo sparse Rotate l2 f2")
end)

run_test(2, "T2_mixed_normal_and_so_commands", function()
  local src = make_asym_source(app.fs.joinPath(tmpRoot, "t2_mixed.aseprite"), 16, 16)
  local spr = Sprite(64, 64, ColorMode.RGB)
  local norm = spr.layers[1]
  spr:newEmptyFrame(2)
  for f = 1, 2 do
    local im = Image(64, 64, ColorMode.RGB)
    fill_rect(im, 4, 4, 6, 6, rgba(20, 200, 200))
    if norm:cel(f) then spr:deleteCel(norm, f) end
    spr:newCel(norm, f, im)
  end
  app.command.PlaceSmartObject{ filename = src, name = "MixedSO", x = 24, y = 24, ui = false }
  local sm = spr.layers[2]

  app.activeLayer = norm
  app.activeFrame = 1
  spr.selection:select(Rectangle(4, 4, 6, 6))
  app.range:clear()
  app.range.layers = { norm, sm }
  app.range.frames = { 1, 2 }

  local green = rgba(30, 240, 30)
  app.fgColor = Color{ r = 30, g = 240, b = 30, a = 255 }
  app.command.Fill()
  assert_eq(count_color(norm:cel(1).image, green), 36, "Normal cel f1 filled")
  assert_eq(count_color(norm:cel(2).image, green), 36, "Normal cel f2 filled")
  assert_true(sm.isSmartObject, "SO remained intact during Fill")

  -- Rotate target=mask with no active marquee selection rotates BOTH normal & SO
  spr.selection:deselect()
  app.command.Rotate{ target = "mask", angle = 90 }
  assert_near(frame_angle(sm, 1), 90, 1e-3, "SO frame 1 rotated 90")
  assert_near(frame_angle(sm, 2), 90, 1e-3, "SO frame 2 rotated 90")
  -- Normal 64x64 top-left (4..9, 4..9) rotated +90 CW -> top-right (54..59, 4..9)
  assert_eq(sprite_pixel(norm, 1, 5, 5), 0, "Normal f1 old top-left cleared on Rotate 90")
  assert_eq(sprite_pixel(norm, 2, 5, 5), 0, "Normal f2 old top-left cleared on Rotate 90")
  assert_eq(sprite_pixel(norm, 1, 55, 5), green, "Normal f1 rotated to top-right")
  assert_eq(sprite_pixel(norm, 2, 55, 5), green, "Normal f2 rotated to top-right")

  app.command.Undo()
  assert_near(frame_angle(sm, 1), 0, 1e-3, "Undo mixed Rotate restores SO f1")
  assert_eq(sprite_pixel(norm, 2, 5, 5), green, "Undo mixed Rotate restores norm f2")
  app.command.Redo()
  assert_near(frame_angle(sm, 2), 90, 1e-3, "Redo mixed Rotate restores SO f2")
  assert_eq(sprite_pixel(norm, 2, 55, 5), green, "Redo mixed Rotate restores norm f2")
end)

run_test(2, "T2_nonsquare_1x1_and_frame_transforms_preserved", function()
  local nsPath = make_asym_source(app.fs.joinPath(tmpRoot, "t2_16x32.aseprite"), 16, 32)
  local onePath = app.fs.joinPath(tmpRoot, "t2_1x1.aseprite")
  do
    local s = Sprite(1, 1, ColorMode.RGB)
    s.layers[1]:cel(1).image:drawPixel(0, 0, rgba(255, 128, 0))
    s:saveAs(onePath)
    s:close()
  end

  local spr = Sprite(64, 64, ColorMode.RGB)
  spr:newEmptyFrame(2)
  spr:newEmptyFrame(3)
  app.command.PlaceSmartObject{ filename = nsPath, name = "NS16x32", x = 16, y = 8, ui = false }
  local smNS = spr.layers[2]
  app.command.PlaceSmartObject{ filename = onePath, name = "One1x1", x = 4, y = 4, ui = false }
  local sm1 = spr.layers[3]

  -- Rotate frame 2 of NS16x32 and One1x1 by 90 deg via per-frame transform
  app.activeLayer = smNS
  app.activeFrame = 2
  app.range:clear()
  app.range.layers = { smNS, sm1 }
  app.range.frames = { 2 }
  app.command.Rotate{ target = "mask", angle = 90 }
  assert_near(frame_angle(smNS, 1), 0, 1e-3, "NS16x32 frame 1 remains 0")
  assert_near(frame_angle(smNS, 2), 90, 1e-3, "NS16x32 frame 2 = 90 deg")
  assert_near(frame_angle(smNS, 3), 0, 1e-3, "NS16x32 frame 3 remains 0")
  assert_near(frame_angle(sm1, 1), 0, 1e-3, "One1x1 frame 1 remains 0")
  assert_near(frame_angle(sm1, 2), 90, 1e-3, "One1x1 frame 2 = 90 deg")
  assert_near(frame_angle(sm1, 3), 0, 1e-3, "One1x1 frame 3 remains 0")
  assert_eq(smNS:cel(2).image.width, 32, "NS16x32 frame 2 rotated width = 32")
  assert_eq(smNS:cel(2).image.height, 16, "NS16x32 frame 2 rotated height = 16")
  assert_eq(smNS:cel(1).image.width, 16, "NS16x32 frame 1 width still 16")
  assert_true(sm1:cel(2).image:getPixel(0, 0) ~= 0, "1x1 SO rendered pixel at frame 2")

  -- Whole-sprite Rotate 90 preserves per-frame transform delta across all frames
  app.range:clear()
  app.command.Rotate{ angle = 90 }
  assert_near(frame_angle(smNS, 1), 90, 1e-3, "Whole-sprite rotate: NS f1 = 90")
  assert_near(frame_angle(smNS, 2), 180, 1e-3, "Whole-sprite rotate: NS f2 = 180 (90 + 90)")
  assert_near(frame_angle(smNS, 3), 90, 1e-3, "Whole-sprite rotate: NS f3 = 90")
  assert_near(frame_angle(sm1, 1), 90, 1e-3, "Whole-sprite rotate: One1x1 f1 = 90")
  assert_near(frame_angle(sm1, 2), 180, 1e-3, "Whole-sprite rotate: One1x1 f2 = 180")
  assert_near(frame_angle(sm1, 3), 90, 1e-3, "Whole-sprite rotate: One1x1 f3 = 90")
  app.command.Undo()
  assert_near(frame_angle(smNS, 2), 90, 1e-3, "Undo restores NS f2 = 90")
  assert_near(frame_angle(smNS, 1), 0, 1e-3, "Undo restores NS f1 = 0")
  assert_near(frame_angle(sm1, 2), 90, 1e-3, "Undo restores One1x1 f2 = 90")
  assert_near(frame_angle(sm1, 1), 0, 1e-3, "Undo restores One1x1 f1 = 0")
  app.command.Redo()
  assert_near(frame_angle(smNS, 2), 180, 1e-3, "Redo restores NS f2 = 180")
  assert_near(frame_angle(sm1, 2), 180, 1e-3, "Redo restores One1x1 f2 = 180")
end)

-- ==============================================================================
-- TIER 3: Pairwise Cross-Feature Combinations (>= 2 tests)
-- ==============================================================================

run_test(3, "T3_layer_group_hierarchy_ops", function()
  local src = make_asym_source(app.fs.joinPath(tmpRoot, "t3_grp.aseprite"), 16, 16)
  local spr = Sprite(64, 64, ColorMode.RGB)
  local grp = spr:newGroup(); grp.name = "CharGroup"
  local childEdit = spr:newLayer(); childEdit.name = "Body"; childEdit.parent = grp
  local childHide = spr:newLayer(); childHide.name = "Hidden"; childHide.parent = grp
  local childLock = spr:newLayer(); childLock.name = "Locked"; childLock.parent = grp
  local lockedGrp = spr:newGroup(); lockedGrp.name = "LockedParentGroup"
  local lockedGrpChild = spr:newLayer(); lockedGrpChild.name = "LGChild"; lockedGrpChild.parent = lockedGrp
  local hiddenGrp = spr:newGroup(); hiddenGrp.name = "HiddenParentGroup"
  local hiddenGrpChild = spr:newLayer(); hiddenGrpChild.name = "HGChild"; hiddenGrpChild.parent = hiddenGrp
  spr:newEmptyFrame(2)

  local baseCol = rgba(50, 50, 150)
  for _, lyr in ipairs({childEdit, childHide, childLock, lockedGrpChild, hiddenGrpChild}) do
    for f = 1, 2 do
      local im = Image(64, 64, ColorMode.RGB)
      fill_rect(im, 4, 4, 6, 6, baseCol)
      if lyr:cel(f) then spr:deleteCel(lyr, f) end
      spr:newCel(lyr, f, im)
    end
  end
  childHide.isVisible = false
  childLock.isEditable = false
  app.activeLayer = childEdit
  app.command.PlaceSmartObject{ filename = src, name = "HeadSO", x = 24, y = 24, ui = false }
  local childSO = app.activeLayer
  assert_true(childSO.isSmartObject, "Placed SO layer active")
  if childSO.parent ~= grp then childSO.parent = grp end

  app.command.PlaceSmartObject{ filename = src, name = "LGSO", x = 40, y = 24, ui = false }
  local lockedGrpSO = app.activeLayer
  lockedGrpSO.parent = lockedGrp

  app.command.PlaceSmartObject{ filename = src, name = "HGSO", x = 40, y = 40, ui = false }
  local hiddenGrpSO = app.activeLayer
  hiddenGrpSO.parent = hiddenGrp

  lockedGrp.isEditable = false
  hiddenGrp.isVisible = false

  local hideSig1, hideSig2 = cel_signature(childHide, 1), cel_signature(childHide, 2)
  local lockSig1, lockSig2 = cel_signature(childLock, 1), cel_signature(childLock, 2)
  local lgCh1, lgCh2 = cel_signature(lockedGrpChild, 1), cel_signature(lockedGrpChild, 2)
  local lgSo1, lgSo2 = cel_signature(lockedGrpSO, 1), cel_signature(lockedGrpSO, 2)
  local hgCh1, hgCh2 = cel_signature(hiddenGrpChild, 1), cel_signature(hiddenGrpChild, 2)
  local hgSo1, hgSo2 = cel_signature(hiddenGrpSO, 1), cel_signature(hiddenGrpSO, 2)

  app.activeLayer = childEdit
  app.activeFrame = 1
  local fillCol = rgba(230, 200, 20)
  app.fgColor = Color{ r = 230, g = 200, b = 20, a = 255 }
  spr.selection:select(Rectangle(12, 12, 6, 6))

  app.range:clear()
  app.range.layers = {
    childEdit, childHide, childLock, childSO,
    lockedGrpChild, lockedGrpSO, hiddenGrpChild, hiddenGrpSO
  }
  app.range.frames = { 1, 2 }

  app.command.Fill()
  spr.selection:deselect()
  app.command.Rotate{ target = "mask", angle = 90 }

  assert_eq(cel_signature(childHide, 1), hideSig1, "Hidden group child f1 untouched")
  assert_eq(cel_signature(childHide, 2), hideSig2, "Hidden group child f2 untouched")
  assert_eq(cel_signature(childLock, 1), lockSig1, "Locked group child f1 untouched")
  assert_eq(cel_signature(childLock, 2), lockSig2, "Locked group child f2 untouched")
  assert_eq(cel_signature(lockedGrpChild, 1), lgCh1, "Child in locked LayerGroup f1 untouched")
  assert_eq(cel_signature(lockedGrpChild, 2), lgCh2, "Child in locked LayerGroup f2 untouched")
  assert_eq(cel_signature(lockedGrpSO, 1), lgSo1, "SO in locked LayerGroup f1 untouched")
  assert_eq(cel_signature(lockedGrpSO, 2), lgSo2, "SO in locked LayerGroup f2 untouched")
  assert_eq(cel_signature(hiddenGrpChild, 1), hgCh1, "Child in hidden LayerGroup f1 untouched")
  assert_eq(cel_signature(hiddenGrpChild, 2), hgCh2, "Child in hidden LayerGroup f2 untouched")
  assert_eq(cel_signature(hiddenGrpSO, 1), hgSo1, "SO in hidden LayerGroup f1 untouched")
  assert_eq(cel_signature(hiddenGrpSO, 2), hgSo2, "SO in hidden LayerGroup f2 untouched")

  assert_eq(count_color(childEdit:cel(1).image, fillCol), 36, "Editable group child f1 filled")
  assert_eq(count_color(childEdit:cel(2).image, fillCol), 36, "Editable group child f2 filled")
  -- Fill (12..17, 12..17) rotated +90 CW on 64x64 -> (64-1-17..64-1-12, 12..17) = (46..51, 12..17)
  assert_eq(sprite_pixel(childEdit, 1, 12, 12), 0, "Editable child f1 pre-rotate pos cleared")
  assert_eq(sprite_pixel(childEdit, 2, 12, 12), 0, "Editable child f2 pre-rotate pos cleared")
  assert_eq(sprite_pixel(childEdit, 1, 48, 14), fillCol, "Editable child f1 rotated 90")
  assert_eq(sprite_pixel(childEdit, 2, 48, 14), fillCol, "Editable child f2 rotated 90")
  assert_near(frame_angle(childSO, 1), 90, 1e-3, "SO inside group f1 rotated 90")
  assert_near(frame_angle(childSO, 2), 90, 1e-3, "SO inside group f2 rotated 90")

  app.command.Undo()
  assert_near(frame_angle(childSO, 1), 0, 1e-3, "Undo restores SO inside group f1")
  assert_near(frame_angle(childSO, 2), 0, 1e-3, "Undo restores SO inside group f2")
  assert_eq(sprite_pixel(childEdit, 1, 12, 12), fillCol, "Undo restores childEdit f1 pre-rotate pos")
  assert_eq(sprite_pixel(childEdit, 2, 12, 12), fillCol, "Undo restores childEdit f2 pre-rotate pos")
  app.command.Redo()
  assert_near(frame_angle(childSO, 1), 90, 1e-3, "Redo restores SO inside group f1")
  assert_near(frame_angle(childSO, 2), 90, 1e-3, "Redo restores SO inside group f2")
  assert_eq(sprite_pixel(childEdit, 1, 48, 14), fillCol, "Redo restores childEdit f1 rotated")
  assert_eq(sprite_pixel(childEdit, 2, 48, 14), fillCol, "Redo restores childEdit f2 rotated")
end)

run_test(3, "T3_two_sos_animation_states_per_frame_save_reopen", function()
  local src = make_tagged_source(app.fs.joinPath(tmpRoot, "t3_tagged.aseprite"))
  local savePath = app.fs.joinPath(tmpRoot, "t3_host_saved.aseprite")

  local spr = Sprite(64, 64, ColorMode.RGB)
  for f = 2, 4 do spr:newEmptyFrame(f) end
  app.command.PlaceSmartObject{ filename = src, name = "SO_A", x = 8, y = 8, ui = false }
  local smA = spr.layers[2]
  app.command.PlaceSmartObject{ filename = src, name = "SO_B", x = 36, y = 8, ui = false }
  local smB = spr.layers[3]

  smA.smartObjectAnimationStates = "1=Idle;3=Attack"
  smB.smartObjectAnimationStates = "1=Attack;3=Idle"

  app.activeLayer = smA
  app.activeFrame = 2
  app.range:clear()
  app.range.layers = { smA, smB }
  app.range.frames = { 2, 3 }

  app.command.Rotate{ target = "mask", angle = 90 }
  app.command.Flip{ target = "mask", orientation = "horizontal" }

  local sigA2 = cel_signature(smA, 2)
  local sigA3 = cel_signature(smA, 3)
  local sigB2 = cel_signature(smB, 2)
  local sigB4 = cel_signature(smB, 4)

  spr:saveAs(savePath)
  spr:close()

  local reloaded = Sprite{ fromFile = savePath }
  local rA = reloaded.layers[2]
  local rB = reloaded.layers[3]
  assert_eq(rA.smartObjectAnimationStates, "1=Idle;3=Attack", "SO_A states persisted")
  assert_eq(rB.smartObjectAnimationStates, "1=Attack;3=Idle", "SO_B states persisted")
  assert_near(frame_angle(rA, 1), 0, 1e-3, "SO_A f1 angle=0 persisted")
  assert_near(frame_angle(rA, 2), -90, 1e-3, "SO_A f2 angle persisted (Flip H negated 90 -> -90)")
  assert_true(frame_fliph(rA, 2), "SO_A f2 flipH persisted")
  assert_near(frame_angle(rB, 3), -90, 1e-3, "SO_B f3 angle persisted")
  assert_eq(cel_signature(rA, 2), sigA2, "SO_A f2 pixels persisted")
  assert_eq(cel_signature(rA, 3), sigA3, "SO_A f3 pixels persisted")
  assert_eq(cel_signature(rB, 2), sigB2, "SO_B f2 pixels persisted")
  assert_eq(cel_signature(rB, 4), sigB4, "SO_B f4 pixels persisted")
  assert_true(cel_signature(rA, 2) ~= cel_signature(rB, 2), "SO_A f2 and SO_B f2 signatures must differ")
  assert_true(image_checksum(rA:cel(2).image) ~= image_checksum(rB:cel(2).image),
    "SO_A f2 (Idle) and SO_B f2 (Attack) image checksums must differ")
  local idlePxA2 = count_color(rA:cel(2).image, rgba(240, 30, 30)) + count_color(rA:cel(2).image, rgba(240, 160, 20))
  local atkPxB2 = count_color(rB:cel(2).image, rgba(30, 220, 60)) + count_color(rB:cel(2).image, rgba(40, 100, 250))
  assert_true(idlePxA2 > 30 and atkPxB2 > 30,
    string.format("Animation state tag colors wrong (idlePxA2=%d, atkPxB2=%d)", idlePxA2, atkPxB2))
end)

-- ==============================================================================
-- TIER 4: Realistic Multi-Step E2E Workflow (>= 1 test)
-- ==============================================================================

run_test(4, "T4_sprite_sheet_batch_pipeline", function()
  local srcHead = make_tagged_source(app.fs.joinPath(tmpRoot, "t4_head.aseprite"))
  local srcShield = make_asym_source(app.fs.joinPath(tmpRoot, "t4_shield.aseprite"), 16, 16)
  local outFile = app.fs.joinPath(tmpRoot, "t4_spritesheet_out.aseprite")

  local spr = Sprite(64, 64, ColorMode.RGB)
  local bg = spr.layers[1]; bg.name = "Background"
  fill_rect(bg:cel(1).image, 0, 0, 64, 64, rgba(25, 25, 35))
  bg.isEditable = false

  local body = spr:newLayer(); body.name = "Body"
  local bodyImg = Image(64, 64, ColorMode.RGB)
  fill_rect(bodyImg, 20, 28, 12, 16, rgba(90, 140, 210))
  spr:newCel(body, 1, bodyImg)

  -- Linked frames 1..4 on Body
  app.activeLayer = body
  app.activeFrame = 1
  for _ = 2, 4 do app.command.NewFrame{ content = "cellinked" } end

  local fxGrp = spr:newGroup(); fxGrp.name = "Effects"
  local glow = spr:newLayer(); glow.name = "Glow"; glow.parent = fxGrp
  for f = 1, 4 do
    local gi = Image(64, 64, ColorMode.RGB)
    fill_rect(gi, 8, 8, 4, 4, rgba(255, 240, 80))
    spr:newCel(glow, f, gi)
  end

  app.activeLayer = body
  app.command.PlaceSmartObject{ filename = srcHead, name = "HeadSO", x = 20, y = 12, ui = false }
  local headSO = app.activeLayer
  headSO.smartObjectAnimationStates = "1=Idle;3=Attack"

  app.command.PlaceSmartObject{ filename = srcShield, name = "ShieldSO", x = 36, y = 26, ui = false }
  local shieldSO = app.activeLayer

  local bgBefore = cel_signature(bg, 1)

  -- Step 1: Select Body, Glow, HeadSO, ShieldSO + locked Background across frames 2..3; Fill highlight & Stroke glow frame
  app.activeLayer = glow
  app.activeFrame = 2
  local hiCol = rgba(255, 100, 220)
  local strokeCol = rgba(80, 240, 255)
  local u0 = spr.undoHistory.undoSteps
  app.fgColor = Color{ r = 255, g = 100, b = 220, a = 255 }
  spr.selection:select(Rectangle(22, 30, 4, 4))
  assert_eq(spr.undoHistory.undoSteps, u0 + 1, "Select(22,30,4,4) pushes 1 selection Tx")
  app.range:clear()
  app.range.layers = { bg, body, glow, headSO, shieldSO }
  app.range.frames = { 2, 3 }

  app.command.Fill()
  assert_eq(spr.undoHistory.undoSteps, u0 + 2, "Fill pushes strictly 1 Tx")
  app.fgColor = Color{ r = 80, g = 240, b = 255, a = 255 }
  spr.selection:select(Rectangle(6, 6, 8, 8)) -- 8x8 border = 28 px around Glow (8..11, 8..11)
  assert_eq(spr.undoHistory.undoSteps, u0 + 3, "Select(6,6,8,8) pushes 1 selection Tx")
  app.command.Stroke()
  assert_eq(spr.undoHistory.undoSteps, u0 + 4, "Stroke pushes strictly 1 Tx")
  spr.selection:deselect()
  assert_eq(spr.undoHistory.undoSteps, u0 + 5, "Deselect pushes 1 selection Tx")

  -- Step 2: Rotate & Flip HeadSO + ShieldSO on frames 2..3 only
  app.range:clear()
  app.range.layers = { headSO, shieldSO }
  app.range.frames = { 2, 3 }
  app.command.Rotate{ target = "mask", angle = 90 }
  assert_eq(spr.undoHistory.undoSteps, u0 + 6, "Rotate pushes strictly 1 Tx")
  app.command.Flip{ target = "mask", orientation = "horizontal" }
  assert_eq(spr.undoHistory.undoSteps, u0 + 7, "Flip pushes strictly 1 Tx")

  assert_eq(cel_signature(bg, 1), bgBefore, "Locked Background untouched throughout pipeline")
  assert_near(frame_angle(headSO, 1), 0, 1e-3, "HeadSO f1 angle untouched")
  assert_near(frame_angle(headSO, 2), -90, 1e-3, "HeadSO f2 rotated & flipped")
  assert_near(frame_angle(headSO, 3), -90, 1e-3, "HeadSO f3 rotated & flipped")
  assert_near(frame_angle(shieldSO, 2), -90, 1e-3, "ShieldSO f2 rotated & flipped")
  assert_near(frame_angle(shieldSO, 3), -90, 1e-3, "ShieldSO f3 rotated & flipped")
  assert_true(frame_fliph(headSO, 2) and frame_fliph(headSO, 3), "HeadSO f2/f3 flipH")
  assert_true(frame_fliph(shieldSO, 2) and frame_fliph(shieldSO, 3), "ShieldSO f2/f3 flipH")
  assert_eq(count_color(glow:cel(2).image, strokeCol), 28, "Glow f2 received 28-px stroke border")
  assert_eq(count_color(glow:cel(3).image, strokeCol), 28, "Glow f3 received 28-px stroke border")
  assert_eq(count_color(glow:cel(2).image, hiCol), 16, "Glow f2 received 16-px highlight fill")
  assert_eq(count_color(glow:cel(4).image, strokeCol), 0, "Glow f4 untouched by Stroke")
  assert_eq(count_color(glow:cel(4).image, hiCol), 0, "Glow f4 untouched by Fill")
  assert_eq(sprite_pixel(glow, 4, 8, 8), rgba(255, 240, 80), "Glow f4 core intact")
  assert_eq(count_color(body:cel(1).image, hiCol), 16, "Linked Body received highlight fill")
  assert_eq(count_color(body:cel(1).image, strokeCol), 28, "Linked Body received stroke border")

  local preUndoHead2 = cel_signature(headSO, 2)
  local preUndoShield3 = cel_signature(shieldSO, 3)
  local preUndoGlow2 = cel_signature(glow, 2)
  local preUndoGlow3 = cel_signature(glow, 3)

  -- Step 3: Full Undo/Redo verification directly on spr (all 6 Undo and 6 Redo Txs including selection Txs)
  app.command.Undo() -- Tx 7: Undo Flip
  assert_near(frame_angle(headSO, 2), 90, 1e-3, "Undo Flip restores HeadSO f2 angle=90")
  assert_near(frame_angle(headSO, 3), 90, 1e-3, "Undo Flip restores HeadSO f3 angle=90")
  assert_true(not frame_fliph(headSO, 2), "Undo Flip restores HeadSO f2 flipH=false")
  assert_true(not frame_fliph(headSO, 3), "Undo Flip restores HeadSO f3 flipH=false")
  assert_near(frame_angle(shieldSO, 2), 90, 1e-3, "Undo Flip restores ShieldSO f2 angle=90")
  assert_near(frame_angle(shieldSO, 3), 90, 1e-3, "Undo Flip restores ShieldSO f3 angle=90")
  assert_true(not frame_fliph(shieldSO, 2), "Undo Flip restores ShieldSO f2 flipH=false")
  assert_true(not frame_fliph(shieldSO, 3), "Undo Flip restores ShieldSO f3 flipH=false")

  app.command.Undo() -- Tx 6: Undo Rotate
  assert_near(frame_angle(headSO, 2), 0, 1e-3, "Undo Rotate restores HeadSO f2 angle=0")
  assert_near(frame_angle(headSO, 3), 0, 1e-3, "Undo Rotate restores HeadSO f3 angle=0")
  assert_near(frame_angle(shieldSO, 2), 0, 1e-3, "Undo Rotate restores ShieldSO f2 angle=0")
  assert_near(frame_angle(shieldSO, 3), 0, 1e-3, "Undo Rotate restores ShieldSO f3 angle=0")
  assert_true(spr.selection.bounds.isEmpty, "Selection still empty after Undo Rotate")

  app.command.Undo() -- Tx 5: Undo Deselect
  assert_eq(spr.selection.bounds, Rectangle(6, 6, 8, 8), "Undo Deselect restores stroke selection")
  assert_eq(count_color(glow:cel(2).image, strokeCol), 28, "Glow f2 stroke unchanged on Undo Deselect")
  assert_eq(count_color(glow:cel(3).image, strokeCol), 28, "Glow f3 stroke unchanged on Undo Deselect")
  assert_eq(count_color(body:cel(1).image, strokeCol), 28, "Body stroke unchanged on Undo Deselect")

  app.command.Undo() -- Tx 4: Undo Stroke
  assert_eq(count_color(glow:cel(2).image, strokeCol), 0, "Undo Stroke clears Glow f2 border")
  assert_eq(count_color(glow:cel(3).image, strokeCol), 0, "Undo Stroke clears Glow f3 border")
  assert_eq(count_color(body:cel(1).image, strokeCol), 0, "Undo Stroke clears Body border")
  assert_eq(count_color(body:cel(1).image, hiCol), 16, "Body highlight still present before Undo Fill")
  assert_eq(count_color(glow:cel(2).image, hiCol), 16, "Glow f2 highlight still present before Undo Fill")
  assert_eq(count_color(glow:cel(3).image, hiCol), 16, "Glow f3 highlight still present before Undo Fill")

  app.command.Undo() -- Tx 3: Undo Select(6, 6, 8, 8)
  assert_eq(spr.selection.bounds, Rectangle(22, 30, 4, 4), "Undo Select restores fill selection")
  assert_eq(count_color(body:cel(1).image, hiCol), 16, "Body highlight unchanged on Undo Select")
  assert_eq(count_color(glow:cel(2).image, hiCol), 16, "Glow f2 highlight unchanged on Undo Select")
  assert_eq(count_color(glow:cel(3).image, hiCol), 16, "Glow f3 highlight unchanged on Undo Select")

  app.command.Undo() -- Tx 2: Undo Fill
  assert_eq(count_color(body:cel(1).image, hiCol), 0, "Undo Fill clears Body highlight")
  assert_eq(count_color(glow:cel(2).image, hiCol), 0, "Undo Fill clears Glow f2 highlight")
  assert_eq(count_color(glow:cel(3).image, hiCol), 0, "Undo Fill clears Glow f3 highlight")
  assert_eq(spr.undoHistory.undoSteps, u0 + 1, "Exact undo depth after undoing Fill")

  app.command.Redo() -- Tx 2: Redo Fill
  assert_eq(count_color(body:cel(1).image, hiCol), 16, "Redo Fill restores Body highlight")
  assert_eq(count_color(glow:cel(2).image, hiCol), 16, "Redo Fill restores Glow f2 highlight")
  assert_eq(count_color(glow:cel(3).image, hiCol), 16, "Redo Fill restores Glow f3 highlight")

  app.command.Redo() -- Tx 3: Redo Select(6, 6, 8, 8)
  assert_eq(spr.selection.bounds, Rectangle(6, 6, 8, 8), "Redo Select restores stroke selection")

  app.command.Redo() -- Tx 4: Redo Stroke
  assert_eq(count_color(glow:cel(2).image, strokeCol), 28, "Redo Stroke restores Glow f2 border")
  assert_eq(count_color(glow:cel(3).image, strokeCol), 28, "Redo Stroke restores Glow f3 border")
  assert_eq(count_color(body:cel(1).image, strokeCol), 28, "Redo Stroke restores Body border")

  app.command.Redo() -- Tx 5: Redo Deselect
  assert_true(spr.selection.bounds.isEmpty, "Redo Deselect clears selection")

  app.command.Redo() -- Tx 6: Redo Rotate
  assert_near(frame_angle(headSO, 2), 90, 1e-3, "Redo Rotate restores HeadSO f2")
  assert_near(frame_angle(headSO, 3), 90, 1e-3, "Redo Rotate restores HeadSO f3")
  assert_near(frame_angle(shieldSO, 2), 90, 1e-3, "Redo Rotate restores ShieldSO f2")
  assert_near(frame_angle(shieldSO, 3), 90, 1e-3, "Redo Rotate restores ShieldSO f3")

  app.command.Redo() -- Tx 7: Redo Flip
  assert_near(frame_angle(headSO, 2), -90, 1e-3, "Redo Flip restores HeadSO f2")
  assert_near(frame_angle(headSO, 3), -90, 1e-3, "Redo Flip restores HeadSO f3")
  assert_near(frame_angle(shieldSO, 2), -90, 1e-3, "Redo Flip restores ShieldSO f2")
  assert_near(frame_angle(shieldSO, 3), -90, 1e-3, "Redo Flip restores ShieldSO f3")
  assert_true(frame_fliph(headSO, 2) and frame_fliph(headSO, 3), "Redo Flip restores HeadSO f2/f3 flipH")
  assert_true(frame_fliph(shieldSO, 2) and frame_fliph(shieldSO, 3), "Redo Flip restores ShieldSO f2/f3 flipH")
  assert_eq(spr.undoHistory.undoSteps, u0 + 7, "Exact undo depth restored after Redo Flip")
  assert_eq(spr.undoHistory.redoSteps, 0, "No leftover redo steps after Redo Flip")

  local sigHead2 = cel_signature(headSO, 2)
  local sigShield3 = cel_signature(shieldSO, 3)
  local sigGlow2 = cel_signature(glow, 2)
  local sigGlow3 = cel_signature(glow, 3)
  assert_eq(sigHead2, preUndoHead2, "HeadSO f2 exact pixel parity after Undo/Redo")
  assert_eq(sigShield3, preUndoShield3, "ShieldSO f3 exact pixel parity after Undo/Redo")
  assert_eq(sigGlow2, preUndoGlow2, "Glow f2 exact pixel parity after Undo/Redo")
  assert_eq(sigGlow3, preUndoGlow3, "Glow f3 exact pixel parity after Undo/Redo")

  -- Step 4: Save & reopen in fresh Sprite to verify full persistence
  spr:saveAs(outFile)
  spr:close()

  local reopened = Sprite{ fromFile = outFile }
  local rHead = nil
  local rShield = nil
  local rGlow = nil
  for _, lyr in ipairs(reopened.layers) do
    if lyr.name == "HeadSO" then rHead = lyr end
    if lyr.name == "ShieldSO" then rShield = lyr end
    if lyr.name == "Effects" then
      for _, ch in ipairs(lyr.layers) do
        if ch.name == "Glow" then rGlow = ch end
      end
    end
  end
  assert_true(rHead ~= nil and rShield ~= nil and rGlow ~= nil, "All pipeline layers reloaded")
  assert_eq(rHead.smartObjectAnimationStates, "1=Idle;3=Attack", "HeadSO tag states persisted")
  assert_eq(cel_signature(rHead, 2), sigHead2, "HeadSO f2 pixel checksum persisted")
  assert_eq(cel_signature(rShield, 3), sigShield3, "ShieldSO f3 pixel checksum persisted")
  assert_eq(cel_signature(rGlow, 2), sigGlow2, "Glow f2 pixel checksum persisted")
  assert_eq(cel_signature(rGlow, 3), sigGlow3, "Glow f3 pixel checksum persisted")
  assert_eq(count_color(rGlow:cel(2).image, strokeCol), 28, "Glow f2 stroke persisted")
  assert_eq(count_color(rGlow:cel(4).image, strokeCol), 0, "Glow f4 stayed clean on disk")
  reopened:close()
end)

-- Cleanup temp files and directory recursively
local function remove_dir_recursive(dir)
  if not app.fs.isDirectory(dir) then return end
  for _, entry in ipairs(app.fs.listFiles(dir)) do
    local p = app.fs.joinPath(dir, entry)
    if app.fs.isDirectory(p) then
      remove_dir_recursive(p)
    else
      pcall(os.remove, p)
    end
  end
  pcall(function() app.fs.removeDirectory(dir) end)
end
pcall(remove_dir_recursive, tmpRoot)

if stats.passed + stats.failed == 0 then
  stats.failed = stats.failed + 1
  print(string.format("[FAIL] [Harness] no_tests_matched: 0 tests matched (tier=%s, filter=%s)",
    tostring(tierFilter), tostring(nameFilter)))
end

print(string.format("\nTOTAL: %d Passed, %d Failed (Skipped %d)", stats.passed, stats.failed, stats.skipped))
if stats.failed > 0 then
  error(string.format("%d test(s) failed in test_multicel_e2e.lua", stats.failed))
end
