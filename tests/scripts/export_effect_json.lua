-- Aseprite 2.0
-- Copyright (C) 2026 Aseprite 2.0 contributors
--
-- SpriteSheetDataFormat.EFFECT_JSON (File > Export > Export Special Effect):
-- an "effect" object with the effect's name, its animation center, the
-- character it is made for (array: name, pivot, offset) and its states (one
-- per tag; no base/persona/variant levels).

dofile('./test_utils.lua')

local dir = "_test_effect_json"
local ase = dir .. "/Cadence-Slash.aseprite"
local png = dir .. "/sheet.png"
local data = dir .. "/effect.json"

local function read_json(filename)
  local f = io.open(filename, "r")
  assert(f, "cannot open " .. filename)
  local content = f:read("*a")
  f:close()
  return json.decode(content)
end

local function names(list, field)
  local out = {}
  for _, item in ipairs(list) do out[#out+1] = item[field] end
  return table.concat(out, ",")
end

local function export(extra)
  local params = {
    ui=false,
    type=SpriteSheetType.PACKED,
    dataFormat=SpriteSheetDataFormat.EFFECT_JSON,
    dataFilename=data,
    textureFilename=png,
  }
  for k, v in pairs(extra or {}) do params[k] = v end
  app.command.ExportSpriteSheet(params)
  return read_json(data)
end

do
  app.fs.makeAllDirectories(dir)
  local spr = Sprite(64, 64)
  for i = 2, 7 do spr:newEmptyFrame() end
  for f = 1, 7 do
    local img = Image(4 + f, 4)
    img:clear(Color{ r=255, g=200, b=0, a=255 })
    spr:newCel(spr.layers[1], f, img, Point(f, f))
  end
  spr:newTag(1, 2).name = "Start"
  spr:newTag(3, 5).name = "Loop"
  spr:newTag(4, 5).name = "Flash"      -- nested: still just a state
  spr:newTag(6, 6).name = "End"
  -- frame 7 has no tag: the "Default" state
  spr:saveAs(ase)

  local doc = export({ centerX=32, centerY=40, pivotX=96, pivotY=128 })
  assert(doc.character == nil, "an effect JSON has no character object")
  local fx = doc.effect
  assert(fx.name == "Slash", fx.name)
  -- One entry per character the effect is made for (combined later).
  assert(#fx.character == 1, #fx.character)
  local c = fx.character[1]
  assert(c.name == "Cadence", c.name)
  assert(c.animation_pivot.x == 96 and c.animation_pivot.y == 128)
  assert(c.offset.x == 64 and c.offset.y == 88, c.offset.x .. "," .. c.offset.y)
  assert(fx.animation_center.x == 32 and fx.animation_center.y == 40)
  assert(fx.animation_pivot == nil, "the pivot is in the character entry")
  assert(fx.isPlayable == nil)

  assert(fx.base_animation == nil, "effects have states, not base animations")
  assert(names(fx.states, "state_name") == "Start,Loop,Flash,End,Default",
         names(fx.states, "state_name"))
  local loop = fx.states[2].animations
  assert(#loop == 3)
  assert(loop[3].filename == "Loop-2", loop[3].filename)
  assert(fx.states[3].animations[1].filename == "Flash-0")
  assert(#fx.states[5].animations == 1)
  assert(fx.states[5].animations[1].filename == "Default-0")
  assert(doc.meta.image == "sheet.png", doc.meta.image)

  -- One tag: only that state.
  local one = export({ tag="Loop" }).effect
  assert(names(one.states, "state_name") == "Loop", names(one.states, "state_name"))

  -- Explicit names.
  local named = export({ effectName="Spark", characterName="Minnie" }).effect
  assert(named.name == "Spark" and named.character[1].name == "Minnie")

  -- File > Export > Export Special Effect (no UI in batch mode): next to the
  -- sprite, with the effect format.
  app.command.ExportSpecialEffect()
  local auto = read_json(dir .. "/Cadence-Slash.json")
  assert(auto.effect and auto.effect.name == "Slash")

  spr:close()
  os.remove(data)
  os.remove(png)
  os.remove(dir .. "/Cadence-Slash.json")
  os.remove(dir .. "/Cadence-Slash.png")
  os.remove(ase)
  app.fs.removeDirectory(dir)
end

print("export_effect_json.lua: OK")
