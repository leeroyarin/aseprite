-- ==============================================================================
-- Tier 5 White-Box Adversarial Regression Suite (Headless Batch Lua)
-- Runner:
--   ./build/bin/aseprite -b --script tests/smart_object/test_multicel_tier5.lua
-- ==============================================================================

local addrSeed = tonumber((tostring({}):match("0x(%x+)") or "0"), 16) or 0
math.randomseed((os.time() + math.floor(os.clock() * 1e6) + addrSeed) % 2147483647)
local tmpRoot = app.fs.joinPath(
  app.fs.tempPath,
  string.format("ase_multicel_tier5_%d_%d_%d",
    os.time(), math.floor(os.clock() * 1e6), math.random(100000, 999999)))
app.fs.makeDirectory(tmpRoot)

local stats = { passed = 0, failed = 0, failures = {} }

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

local function make_asym_source(path, w, h, topLeftCol, bodyCol)
  w = w or 16
  h = h or 16
  local sp = Sprite(w, h, ColorMode.RGB)
  local img = sp.layers[1]:cel(1).image
  local cBody = bodyCol or rgba(0, 200, 80, 255)
  local cMark = topLeftCol or rgba(255, 20, 20, 255)
  img:clear(cBody)
  for y = 0, math.min(3, h - 1) do
    for x = 0, math.min(3, w - 1) do
      img:drawPixel(x, y, cMark)
    end
  end
  sp:saveAs(path)
  sp:close()
end

local function make_multiframe_source(path, w, h)
  w = w or 8
  h = h or 8
  local sp = Sprite(w, h, ColorMode.RGB)
  for f = 2, 3 do sp:newEmptyFrame(f) end
  local cols = { rgba(255, 0, 0, 255), rgba(0, 255, 0, 255), rgba(0, 0, 255, 255) }
  for f = 1, 3 do
    if sp.layers[1]:cel(f) then sp:deleteCel(sp.layers[1], f) end
    local img = Image(w, h, ColorMode.RGB)
    img:clear(cols[f])
    sp:newCel(sp.layers[1], f, img)
  end
  sp:saveAs(path)
  sp:close()
end

local function run_test(name, fn)
  local ok, err = pcall(fn)
  if ok then
    stats.passed = stats.passed + 1
    print(string.format("[PASS] [Tier 5] %s", name))
  else
    stats.failed = stats.failed + 1
    table.insert(stats.failures, name .. ": " .. tostring(err))
    print(string.format("[FAIL] [Tier 5] %s: %s", name, tostring(err)))
  end
end

-- ---------------------------------------------------------------------------
-- 1. Nested 2-level LayerGroup (RootGrp -> SubGrp -> {Norm, SO, Locked, Hidden})
-- ---------------------------------------------------------------------------
run_test("T5_nested_2level_layergroup_fill_stroke_rotate_flip", function()
  local srcPath = app.fs.joinPath(tmpRoot, "nested_src.aseprite")
  make_asym_source(srcPath, 8, 12)

  local spr = Sprite(32, 32, ColorMode.RGB)
  spr:newEmptyFrame(2)

  local sibLocked = spr.layers[1]
  sibLocked.name = "SibLocked"
  for f = 1, 2 do
    local im = Image(32, 32, ColorMode.RGB)
    im:clear(0)
    im:drawPixel(6, 6, rgba(200, 200, 200, 255))
    if sibLocked:cel(f) then spr:deleteCel(sibLocked, f) end
    spr:newCel(sibLocked, f, im)
  end
  sibLocked.isEditable = false

  local sibHidden = spr:newLayer()
  sibHidden.name = "SibHidden"
  for f = 1, 2 do
    local im = Image(32, 32, ColorMode.RGB)
    im:clear(0)
    im:drawPixel(6, 6, rgba(150, 150, 150, 255))
    spr:newCel(sibHidden, f, im)
  end
  sibHidden.isVisible = false

  local rootGrp = spr:newGroup()
  rootGrp.name = "RootGrp"
  local subGrp = spr:newGroup()
  subGrp.name = "SubGrp"
  subGrp.parent = rootGrp

  local norm = spr:newLayer()
  norm.name = "Norm"
  norm.parent = subGrp
  for f = 1, 2 do
    local im = Image(32, 32, ColorMode.RGB)
    im:clear(0)
    im:drawPixel(4, 4, rgba(0, 255, 0, 255))
    spr:newCel(norm, f, im)
  end

  local grpLocked = spr:newLayer()
  grpLocked.name = "GrpLocked"
  grpLocked.parent = subGrp
  local lkIm = Image(32, 32, ColorMode.RGB)
  lkIm:clear(0)
  lkIm:drawPixel(6, 6, rgba(10, 20, 30, 255))
  spr:newCel(grpLocked, 1, lkIm)
  grpLocked.isEditable = false

  local grpHidden = spr:newLayer()
  grpHidden.name = "GrpHidden"
  grpHidden.parent = subGrp
  local hdIm = Image(32, 32, ColorMode.RGB)
  hdIm:clear(0)
  hdIm:drawPixel(6, 6, rgba(40, 50, 60, 255))
  spr:newCel(grpHidden, 1, hdIm)
  grpHidden.isVisible = false

  app.activeLayer = subGrp
  app.command.PlaceSmartObject{ filename = srcPath, x = 8, y = 8, ui = false }
  local so = app.activeLayer
  so.parent = subGrp

  -- Fill & Stroke with visible selection and RootGrp selected
  spr.selection:select(Rectangle(4, 4, 8, 8))
  app.fgColor = Color{ r = 0, g = 0, b = 255, a = 255 }
  app.activeLayer = rootGrp
  app.activeFrame = 1
  app.range:clear()
  app.range.layers = { rootGrp }
  app.range.frames = { 1, 2 }

  app.command.Fill()
  for f = 1, 2 do
    assert_eq(sprite_pixel(norm, f, 6, 6), rgba(0, 0, 255, 255), "Fill reached Norm frame " .. f)
  end
  assert_eq(sprite_pixel(sibLocked, 1, 6, 6), rgba(200, 200, 200, 255), "SibLocked untouched")
  assert_eq(sprite_pixel(sibHidden, 1, 6, 6), rgba(150, 150, 150, 255), "SibHidden untouched")
  assert_eq(sprite_pixel(grpLocked, 1, 6, 6), rgba(10, 20, 30, 255), "GrpLocked untouched")
  assert_eq(sprite_pixel(grpHidden, 1, 6, 6), rgba(40, 50, 60, 255), "GrpHidden untouched")

  app.fgColor = Color{ r = 255, g = 255, b = 0, a = 255 }
  app.command.Stroke()
  assert_eq(sprite_pixel(norm, 1, 4, 4), rgba(255, 255, 0, 255), "Stroke border on Norm f1")
  assert_eq(sprite_pixel(norm, 2, 4, 4), rgba(255, 255, 0, 255), "Stroke border on Norm f2")

  -- Deselect mask so Rotate/Flip target="mask" operates on cels (Norm + SO)
  spr.selection:deselect()
  app.range:clear()
  app.range.layers = { rootGrp }
  app.range.frames = { 1 }
  app.command.Rotate{ target = "mask", angle = 90, ui = false }
  assert_near(frame_angle(so, 1), 90.0, 1e-4, "SO frame 1 rotated via nested RootGrp")
  assert_near(frame_angle(so, 2), 0.0, 1e-4, "SO frame 2 untouched")
  assert_eq(so:cel(1).image.width, 12, "SO frame 1 swapped dims")
  assert_eq(so:cel(1).image.height, 8, "SO frame 1 swapped dims")

  app.command.Flip{ target = "mask", orientation = "horizontal" }
  assert_true(frame_fliph(so, 1), "SO frame 1 flipped H via nested RootGrp")
  assert_true(not frame_fliph(so, 2), "SO frame 2 flipH untouched")

  spr:close()
end)

-- ---------------------------------------------------------------------------
-- 2. Batch Flip{target="mask"} with visible Mask across mixed {Norm, SO}
-- ---------------------------------------------------------------------------
run_test("T5_batch_flip_mask_visible_mixed_norm_and_so", function()
  local srcPath = app.fs.joinPath(tmpRoot, "flip_mask_src.aseprite")
  make_asym_source(srcPath, 8, 8)

  local spr = Sprite(16, 16, ColorMode.RGB)
  local norm = spr.layers[1]
  norm.name = "Norm"
  local im = norm:cel(1).image
  im:clear(0)
  im:drawPixel(2, 2, rgba(255, 0, 0, 255))

  app.command.PlaceSmartObject{ filename = srcPath, x = 4, y = 4, ui = false }
  local so = app.activeLayer

  spr.selection:select(Rectangle(2, 2, 6, 6))
  app.range:clear()
  app.range.layers = { norm, so }
  app.range.frames = { 1 }
  app.activeLayer = so

  app.command.Flip{ target = "mask", orientation = "horizontal" }
  assert_eq(sprite_pixel(norm, 1, 7, 2), rgba(255, 0, 0, 255), "Norm masked pixel flipped H")
  assert_eq(sprite_pixel(norm, 1, 2, 2), 0, "Norm old pixel cleared")
  assert_true(not frame_fliph(so, 1), "SO untouched by masked Flip")

  app.undo()
  assert_eq(sprite_pixel(norm, 1, 2, 2), rgba(255, 0, 0, 255), "Undo restores Norm")
  assert_true(not frame_fliph(so, 1), "Undo keeps SO untouched")

  spr:close()
end)

-- ---------------------------------------------------------------------------
-- 3. ClearCel + setTimelineMapping / setTransform / resetTransform non-resurrection
-- ---------------------------------------------------------------------------
run_test("T5_clearcel_no_resurrection_setTimelineMapping_setTransform_resetTransform", function()
  local srcPath = app.fs.joinPath(tmpRoot, "resurrect_src.aseprite")
  make_multiframe_source(srcPath, 4, 4)

  local hostPath = app.fs.joinPath(tmpRoot, "resurrect_host.aseprite")
  local spr = Sprite(16, 16, ColorMode.RGB)
  for f = 2, 4 do spr:newEmptyFrame(f) end
  app.command.PlaceSmartObject{ filename = srcPath, x = 2, y = 2, ui = false }
  local so = app.activeLayer
  assert_eq(#so.cels, 4, "initial 4 cels")

  -- Clear frame 1 via ClearCel
  app.activeLayer = so
  app.activeFrame = 1
  app.range:clear()
  app.command.ClearCel()
  assert_eq(so:cel(1), nil, "frame 1 cleared")
  assert_eq(#so.cels, 3, "3 cels remain")

  -- Switch timelineMapping -> must NOT resurrect frame 1
  so.smartObjectTimelineMapping = "fixed"
  assert_eq(so:cel(1), nil, "frame 1 still nil after Fixed")
  assert_eq(#so.cels, 3, "count remains 3 after Fixed")
  assert_eq(so:cel(2).image:getPixel(0, 0), rgba(255, 0, 0, 255), "Fixed renders source f1 on host f2")

  so.smartObjectTimelineMapping = "loop"
  assert_eq(so:cel(1), nil, "frame 1 still nil after Loop")
  assert_eq(#so.cels, 3, "count remains 3 after Loop")
  assert_eq(so:cel(2).image:getPixel(0, 0), rgba(0, 255, 0, 255), "Loop restores source f2 on host f2")

  -- Clear remaining cels -> setTransform / resetTransform / timelineMapping must NOT resurrect
  for _, f in ipairs({ 2, 3, 4 }) do
    app.activeFrame = f
    app.command.ClearCel()
  end
  assert_eq(#so.cels, 0, "all cels cleared")

  so:setTransform(4, 4, 2.0, 2.0, 90.0, true, false)
  assert_eq(#so.cels, 0, "setTransform did not resurrect")
  so:resetTransform()
  assert_eq(#so.cels, 0, "resetTransform did not resurrect")
  so.smartObjectTimelineMapping = "hold"
  assert_eq(#so.cels, 0, "setTimelineMapping did not resurrect")

  -- Save & reopen empty SO, then call setTransform / resetTransform / setTimelineMapping
  spr:saveAs(hostPath)
  spr:close()

  local reopened = app.open(hostPath)
  local rso = reopened.layers[2]
  assert_eq(#rso.cels, 0, "reopened empty SO has 0 cels")
  rso:setTransform(1, 1, 1.5, 1.5, 90.0, false, false)
  assert_eq(#rso.cels, 0, "reopened setTransform did not resurrect")
  rso:resetTransform()
  assert_eq(#rso.cels, 0, "reopened resetTransform did not resurrect")
  rso.smartObjectTimelineMapping = "loop"
  assert_eq(#rso.cels, 0, "reopened setTimelineMapping did not resurrect")
  reopened:close()
end)

-- ---------------------------------------------------------------------------
-- 4. Rotate{angle=45} mixed & whole-sprite zero-undo-leak
-- ---------------------------------------------------------------------------
run_test("T5_rotate_45_mixed_and_whole_sprite_zero_undo_leak", function()
  local srcPath = app.fs.joinPath(tmpRoot, "rot45_src.aseprite")
  make_asym_source(srcPath, 8, 8)

  local spr = Sprite(32, 32, ColorMode.RGB)
  local norm = spr.layers[1]
  local im = norm:cel(1).image
  im:clear(0)
  im:drawPixel(4, 4, rgba(0, 255, 0, 255))

  app.command.PlaceSmartObject{ filename = srcPath, x = 8, y = 8, ui = false }
  local so = app.activeLayer

  -- Mixed {norm, so} Rotate(45) must push 0 undo steps and leave both unchanged
  app.range:clear()
  app.range.layers = { norm, so }
  app.range.frames = { 1 }
  local u0 = spr.undoHistory.undoSteps
  app.command.Rotate{ target = "mask", angle = 45, ui = false }
  local u1 = spr.undoHistory.undoSteps
  assert_eq(u1, u0, "mixed Rotate(45) pushed 0 undo steps")
  assert_near(frame_angle(so, 1), 0.0, 1e-4, "SO angle unchanged on mixed Rotate(45)")
  assert_eq(sprite_pixel(norm, 1, 4, 4), rgba(0, 255, 0, 255), "Norm unchanged on mixed Rotate(45)")

  -- Whole-sprite Rotate(45) must push 0 undo steps and leave sprite unchanged
  app.range:clear()
  u0 = spr.undoHistory.undoSteps
  app.command.Rotate{ angle = 45, ui = false }
  u1 = spr.undoHistory.undoSteps
  assert_eq(u1, u0, "whole-sprite Rotate(45) pushed 0 undo steps")
  assert_near(so.angle, 0.0, 1e-4, "SO global angle unchanged on whole-sprite Rotate(45)")
  assert_eq(spr.width, 32, "sprite width unchanged")

  -- SO-only Rotate(target="mask", angle=45) still succeeds
  app.range:clear()
  app.range.layers = { so }
  app.range.frames = { 1 }
  app.activeLayer = so
  app.command.Rotate{ target = "mask", angle = 45, ui = false }
  assert_near(frame_angle(so, 1), 45.0, 1e-4, "SO-only Rotate(45) succeeded")
  assert_eq(spr.undoHistory.undoSteps, u1 + 1, "SO-only Rotate(45) pushed 1 undo step")

  spr:close()
end)

-- ---------------------------------------------------------------------------
-- 5. MoveMask(wrap=true) zero-delta no-op & LayerTilemap guard
-- ---------------------------------------------------------------------------
run_test("T5_movemask_zero_delta_noop_and_tilemap_guard", function()
  local spr = Sprite(16, 16, ColorMode.RGB)
  local norm = spr.layers[1]
  norm:cel(1).image:drawPixel(2, 2, rgba(255, 0, 0, 255))

  -- Create tilemap layer
  app.command.NewLayer{ tilemap = true }
  local tm = app.activeLayer
  assert_true(tm.isTilemap, "created tilemap layer")
  local tmCel = tm:cel(1)
  if not tmCel then
    local ti = Image(2, 2, ColorMode.TILEMAP)
    ti:clear(0)
    ti:drawPixel(0, 0, 1)
    ti:drawPixel(1, 1, 1)
    tmCel = spr:newCel(tm, 1, ti)
  end
  local origTmSize = Size(tmCel.image.width, tmCel.image.height)

  spr.selection:select(Rectangle(0, 0, 16, 16))
  app.range:clear()
  app.range.layers = { norm, tm }
  app.range.frames = { 1 }
  app.activeLayer = norm

  -- In headless batch mode MoveThing::getDelta returns (0,0) -> must be 0-undo no-op & tilemap safe
  local u0 = spr.undoHistory.undoSteps
  app.command.MoveMask{ target = "content", direction = "right", units = "pixel", quantity = 4, wrap = true }
  local u1 = spr.undoHistory.undoSteps
  assert_eq(u1, u0, "headless MoveMask(wrap=true) delta=(0,0) pushed 0 undo steps")
  assert_eq(tm:cel(1).image.width, origTmSize.width, "tilemap width preserved")
  assert_eq(tm:cel(1).image.height, origTmSize.height, "tilemap height preserved")
  assert_eq(sprite_pixel(norm, 1, 2, 2), rgba(255, 0, 0, 255), "norm pixel preserved")

  spr:close()
end)

-- ---------------------------------------------------------------------------
-- 6. Near-zero angle 0.0005 / 359.9995 with scale=(2,2) position continuity
-- ---------------------------------------------------------------------------
run_test("T5_near_zero_angle_scale_position_continuity", function()
  local srcPath = app.fs.joinPath(tmpRoot, "nearzero_src.aseprite")
  make_asym_source(srcPath, 16, 16)

  local spr = Sprite(64, 64, ColorMode.RGB)
  app.command.PlaceSmartObject{ filename = srcPath, x = 20, y = 20, ui = false }
  local so = app.activeLayer

  so:setTransform(20, 20, 2.0, 2.0, 0.0, false, false)
  local c0 = so:cel(1)
  assert_eq(c0.position.x, 20, "angle=0 x")
  assert_eq(c0.position.y, 20, "angle=0 y")
  assert_eq(c0.image.width, 32, "angle=0 w")
  assert_eq(c0.image.height, 32, "angle=0 h")

  for _, ang in ipairs({ 0.0005, 359.9995, -0.0005, 360.0 }) do
    so:setTransform(20, 20, 2.0, 2.0, ang, false, false)
    local c = so:cel(1)
    assert_eq(c.position.x, 20, "angle=" .. ang .. " x")
    assert_eq(c.position.y, 20, "angle=" .. ang .. " y")
    assert_eq(c.image.width, 32, "angle=" .. ang .. " w")
    assert_eq(c.image.height, 32, "angle=" .. ang .. " h")
  end

  spr:close()
end)

-- ---------------------------------------------------------------------------
-- 7. ClearCel + RefreshSmartObject{force=true} non-resurrection (in-memory & save/reopen)
-- ---------------------------------------------------------------------------
run_test("T5_clearcel_no_resurrection_refresh_smart_object", function()
  local srcPath = app.fs.joinPath(tmpRoot, "refresh_src.aseprite")
  make_multiframe_source(srcPath, 4, 4)

  local hostPath = app.fs.joinPath(tmpRoot, "refresh_host.aseprite")
  local spr = Sprite(16, 16, ColorMode.RGB)
  for f = 2, 3 do spr:newEmptyFrame(f) end
  app.command.PlaceSmartObject{ filename = srcPath, x = 2, y = 2, ui = false }
  local so = app.activeLayer
  assert_eq(#so.cels, 3, "initial 3 cels")

  -- Partial ClearCel on frame 1 -> RefreshSmartObject{force=true} must NOT resurrect frame 1
  app.activeLayer = so
  app.activeFrame = 1
  app.range:clear()
  app.command.ClearCel()
  assert_eq(so:cel(1), nil, "frame 1 cleared")
  assert_eq(#so.cels, 2, "2 cels remain")

  app.command.RefreshSmartObject{ force = true }
  assert_eq(so:cel(1), nil, "frame 1 still nil after RefreshSmartObject partial")
  assert_eq(#so.cels, 2, "count remains 2 after RefreshSmartObject partial")

  -- Modify source on disk -> RefreshSmartObject{force=true} updates frames 2 & 3, keeps f1 nil
  make_asym_source(srcPath, 4, 4, rgba(255, 255, 0, 255), rgba(255, 255, 0, 255))
  app.command.RefreshSmartObject{ force = true }
  assert_eq(so:cel(1), nil, "frame 1 still nil after source edit RefreshSmartObject")
  assert_eq(#so.cels, 2, "count remains 2 after source edit")
  assert_eq(so:cel(2).image:getPixel(0, 0), rgba(255, 255, 0, 255), "frame 2 refreshed")
  assert_eq(so:cel(3).image:getPixel(0, 0), rgba(255, 255, 0, 255), "frame 3 refreshed")

  -- Save partial host & reopen -> RefreshSmartObject{force=true} keeps frame 1 nil
  spr:saveAs(hostPath)
  spr:close()
  local reopenedPartial = app.open(hostPath)
  local rsoPartial = reopenedPartial.layers[2]
  app.activeLayer = rsoPartial
  app.command.RefreshSmartObject{ force = true }
  assert_eq(rsoPartial:cel(1), nil, "reopened partial frame 1 still nil after RefreshSmartObject")
  assert_eq(#rsoPartial.cels, 2, "reopened partial count remains 2")

  -- Clear all remaining cels -> RefreshSmartObject{force=true} keeps 0 cels in-memory
  for _, f in ipairs({ 2, 3 }) do
    app.activeFrame = f
    app.command.ClearCel()
  end
  assert_eq(#rsoPartial.cels, 0, "all cels cleared")
  app.command.RefreshSmartObject{ force = true }
  assert_eq(#rsoPartial.cels, 0, "in-memory full ClearCel not resurrected by RefreshSmartObject")

  -- Save empty host & reopen -> RefreshSmartObject{force=true} keeps 0 cels after reopen
  reopenedPartial:saveAs(hostPath)
  reopenedPartial:close()

  local reopenedEmpty = app.open(hostPath)
  local rsoEmpty = reopenedEmpty.layers[2]
  assert_eq(#rsoEmpty.cels, 0, "reopened empty SO has 0 cels")
  app.activeLayer = rsoEmpty
  app.command.RefreshSmartObject{ force = true }
  assert_eq(#rsoEmpty.cels, 0, "reopened empty SO not resurrected by RefreshSmartObject")
  reopenedEmpty:close()
end)

for _, f in ipairs(app.fs.listFiles(tmpRoot)) do
  os.remove(app.fs.joinPath(tmpRoot, f))
end
app.fs.removeDirectory(tmpRoot)

print("---------------------------------------------------------------------------")
print(string.format("TOTAL: %d Passed, %d Failed", stats.passed, stats.failed))
if stats.failed > 0 then
  for _, f in ipairs(stats.failures) do
    print("  FAIL DETAIL: " .. f)
  end
  os.exit(1)
end
