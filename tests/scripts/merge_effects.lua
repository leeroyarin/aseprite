-- Aseprite 2.0
-- Copyright (C) 2026 Aseprite 2.0 contributors
--
-- File > Export > Merge Effects: effect JSONs (Export Special Effect) become
-- one JSON with an "effects" list. Exports of the same effect for different
-- characters become one effect with each character in its "character" list.

dofile('./test_utils.lua')

local dir = "_test_merge_effects"

local function read_text(filename)
  local f = io.open(filename, "r")
  assert(f, "cannot open " .. filename)
  local content = f:read("*a")
  f:close()
  return content
end

local function read_json(filename)
  return json.decode(read_text(filename))
end

local function names(list, field)
  local out = {}
  for _, item in ipairs(list) do out[#out+1] = item[field] end
  return table.concat(out, ",")
end

local function find(list, name)
  for _, item in ipairs(list) do
    if item.name == name then return item end
  end
end

local function export(data, png, extra)
  local params = {
    ui=false,
    type=SpriteSheetType.PACKED,
    dataFormat=SpriteSheetDataFormat.EFFECT_JSON,
    dataFilename=data,
    textureFilename=png,
  }
  for k, v in pairs(extra or {}) do params[k] = v end
  app.command.ExportSpriteSheet(params)
end

local function merge(effects, output)
  app.command.MergeEffects{ ui=false, effects=table.concat(effects, ";"), output=output }
end

do
  app.fs.makeAllDirectories(dir .. "/a")
  app.fs.makeAllDirectories(dir .. "/b")
  app.fs.makeAllDirectories(dir .. "/out")

  local spr = Sprite(64, 64)
  for i = 2, 3 do spr:newEmptyFrame() end
  for f = 1, 3 do
    local img = Image(4 + f, 4)
    img:clear(Color{ r=255, g=200, b=0, a=255 })
    spr:newCel(spr.layers[1], f, img, Point(f, f))
  end
  spr:newTag(1, 1).name = "Start"
  spr:newTag(2, 3).name = "Loop"
  spr:saveAs(dir .. "/Cadence-Slash.aseprite")

  -- Slash for Cadence and for Minnie (same frames, own pivots)
  local slashCadence = dir .. "/a/slash-cadence.json"
  local slashMinnie = dir .. "/b/slash-minnie.json"
  export(slashCadence, dir .. "/a/slash.png",
         { characterName="Cadence", effectName="Slash", centerX=32, centerY=40, pivotX=96, pivotY=128 })
  export(slashMinnie, dir .. "/b/slash-minnie.png",
         { characterName="Minnie", effectName="Slash", centerX=32, centerY=40, pivotX=50, pivotY=60 })
  -- Spark for Cadence: another effect
  local spark = dir .. "/spark.json"
  export(spark, dir .. "/spark.png",
         { characterName="Cadence", effectName="Spark", centerX=5, centerY=5, pivotX=10, pivotY=12 })
  -- Slash for Cadence again, with a new pivot: replaces the first entry
  local slashCadence2 = dir .. "/a/slash-cadence2.json"
  export(slashCadence2, dir .. "/a/slash2.png",
         { characterName="Cadence", effectName="Slash", centerX=32, centerY=40, pivotX=100, pivotY=130 })

  local out = dir .. "/out/merged.json"
  merge({ slashCadence, slashMinnie, spark, slashCadence2 }, out)
  local doc = read_json(out)
  assert(doc.effect == nil and doc.meta == nil)
  assert(#doc.effects == 2, #doc.effects)
  assert(names(doc.effects, "name") == "Slash,Spark", names(doc.effects, "name"))

  local slash = doc.effects[1]
  assert(slash.animation_center.x == 32 and slash.animation_center.y == 40)
  -- The first export gives the frames; its image is relative to the output
  assert(slash.image == "../a/slash.png", slash.image)
  assert(slash.size.w > 0 and slash.size.h > 0)
  assert(names(slash.states, "state_name") == "Start,Loop", names(slash.states, "state_name"))
  assert(#slash.states[2].animations == 2)
  assert(slash.states[2].animations[1].filename == "Loop-0", slash.states[2].animations[1].filename)
  assert(slash.animation_pivot == nil and slash.offset == nil, "pivots are per character")

  assert(names(slash.character, "name") == "Cadence,Minnie", names(slash.character, "name"))
  local cadence = slash.character[1]
  assert(cadence.animation_pivot.x == 100 and cadence.animation_pivot.y == 130,
         "a later export of the same character replaces it")
  assert(cadence.offset.x == 68 and cadence.offset.y == 90, cadence.offset.x .. "," .. cadence.offset.y)
  local minnie = slash.character[2]
  assert(minnie.animation_pivot.x == 50 and minnie.animation_pivot.y == 60)
  assert(minnie.offset.x == 18 and minnie.offset.y == 20, minnie.offset.x .. "," .. minnie.offset.y)

  local sp = doc.effects[2]
  assert(sp.image == "../spark.png", sp.image)
  assert(#sp.character == 1 and sp.character[1].name == "Cadence")
  assert(sp.character[1].offset.x == 5 and sp.character[1].offset.y == 7)

  assert(#doc.sources == 4, #doc.sources)
  assert(doc.sources[2].name == "Slash" and doc.sources[2].file == "../b/slash-minnie.json",
         doc.sources[2].file)

  -- Keys in export order
  local text = read_text(out)
  local function before(a, b)
    local i, j = text:find('"' .. a .. '"', 1, true), text:find('"' .. b .. '"', 1, true)
    assert(i and j and i < j, a .. " should come before " .. b)
  end
  before("effects", "sources")
  before("name", "animation_center")
  before("animation_center", "image")
  before("image", "size")
  before("size", "character")
  before("character", "states")
  before("animation_pivot", "offset")
  before("state_name", "animations")

  -- A merged file can be merged again with more effects. Images and the
  -- center of the first export stay; Glow is a new effect for Minnie.
  local glow = dir .. "/b/glow.json"
  export(glow, dir .. "/b/glow.png",
         { characterName="Minnie", effectName="Glow", centerX=1, centerY=2, pivotX=50, pivotY=60 })
  -- Slash for Garen with a different center: the offset uses Slash's center
  local slashGaren = dir .. "/b/slash-garen.json"
  export(slashGaren, dir .. "/b/slash-garen.png",
         { characterName="Garen", effectName="Slash", centerX=0, centerY=0, pivotX=40, pivotY=40 })
  local out2 = dir .. "/all.json"
  merge({ out, glow, slashGaren }, out2)
  local all = read_json(out2)
  assert(names(all.effects, "name") == "Slash,Spark,Glow", names(all.effects, "name"))
  assert(all.effects[1].image == "a/slash.png", all.effects[1].image)
  assert(all.effects[2].image == "spark.png", all.effects[2].image)
  assert(all.effects[3].image == "b/glow.png", all.effects[3].image)
  local s = all.effects[1]
  assert(names(s.character, "name") == "Cadence,Minnie,Garen", names(s.character, "name"))
  assert(s.character[3].offset.x == 8 and s.character[3].offset.y == 0,
         s.character[3].offset.x .. "," .. s.character[3].offset.y)
  assert(all.sources[1].file == "out/merged.json", all.sources[1].file)
  assert(all.sources[1].name[1] == "Slash" and all.sources[1].name[2] == "Spark")

  -- An export with other frames of the same effect: the first one's are kept
  local slashLoop = dir .. "/b/slash-loop.json"
  export(slashLoop, dir .. "/b/slash-loop.png",
         { characterName="Hiroto", effectName="Slash", tag="Loop", centerX=32, centerY=40, pivotX=32, pivotY=40 })
  local out3 = dir .. "/other-frames.json"
  merge({ slashCadence, slashLoop }, out3)
  local other = read_json(out3)
  assert(#other.effects == 1)
  assert(names(other.effects[1].states, "state_name") == "Start,Loop")
  assert(names(other.effects[1].character, "name") == "Cadence,Hiroto")

  -- A file that is not an effect: nothing is written
  local bad = dir .. "/bad.json"
  local f = io.open(bad, "w") f:write('{ "character": { "name": "X" } }') f:close()
  local out4 = dir .. "/bad-out.json"
  merge({ slashCadence, bad }, out4)
  assert(not app.fs.isFile(out4), "no output for a non-effect JSON")

  spr:close()
  local function remove_all(path)
    for _, name in ipairs(app.fs.listFiles(path)) do
      local full = app.fs.joinPath(path, name)
      if app.fs.isDirectory(full) then remove_all(full) else os.remove(full) end
    end
    app.fs.removeDirectory(path)
  end
  remove_all(dir)
end

print("merge_effects.lua: OK")
