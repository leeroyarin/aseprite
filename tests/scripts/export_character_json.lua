-- Aseprite 2.0
-- Copyright (C) 2026 Aseprite 2.0 contributors
--
-- SpriteSheetDataFormat.CHARACTER_JSON: frames grouped as
-- character -> base_animation -> variant_animation -> animations.

dofile('./test_utils.lua')

local ase = "_test_character_json/Cadence-Basic_Animation.aseprite"
local png = "_test_character_json/sheet.png"
local charJson = "_test_character_json/character.json"
local arrayJson = "_test_character_json/array.json"

local function read_json(filename)
  local f = io.open(filename, "r")
  assert(f, "cannot open " .. filename)
  local content = f:read("*a")
  f:close()
  return json.decode(content)
end

local function export(format, dataFilename, extra)
  local params = {
    ui=false,
    type=SpriteSheetType.PACKED,
    trim=true,
    dataFormat=format,
    dataFilename=dataFilename,
    textureFilename=png,
  }
  for k, v in pairs(extra or {}) do params[k] = v end
  app.command.ExportSpriteSheet(params)
  return read_json(dataFilename)
end

local function names(list, field)
  local out = {}
  for _, item in ipairs(list) do out[#out+1] = item[field] end
  return table.concat(out, ",")
end

local function same_rect(a, b)
  return a.x == b.x and a.y == b.y and a.w == b.w and a.h == b.h
end

do
  -- 9 frames, a small opaque square at a different spot in each one.
  local spr = Sprite(192, 128)
  for i = 2, 9 do spr:newEmptyFrame() end
  local layer = spr.layers[1]
  layer.name = "Character"
  for f = 1, 9 do
    local img = Image(8 + f, 6 + f)
    img:clear(Color{ r=255, g=0, b=0, a=255 })
    spr:newCel(layer, f, img, Point(10 * f, 5 + f))
  end
  spr.frames[5].duration = 0.24
  spr.frames[6].duration = 0.12
  spr.frames[7].duration = 0.1

  spr:newTag(1, 2).name = "Idle"
  spr:newTag(3, 4).name = "Hit-Normal"
  spr:newTag(5, 7).name = "Hit-Heavy"
  spr:newTag(8, 8).name = "Attack-Harmony"
  -- Frame 9 has no tag.

  os.execute("mkdir _test_character_json")
  spr:saveAs(ase)

  local c = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson)
  local a = export(SpriteSheetDataFormat.JSON_ARRAY, arrayJson)

  local ch = c.character
  assert(ch.name == "Cadence", ch.name)
  assert(ch.isPlayable == false)
  assert(ch.animation_pivot.x == 0 and ch.animation_pivot.y == 0)
  assert(ch.animation_center == nil, "the center is for effects only")
  assert(names(ch.base_animation, "base_animation_name") == "Idle,Hit,Attack,Untagged",
         names(ch.base_animation, "base_animation_name"))

  local idle = ch.base_animation[1]
  assert(names(idle.variant_animation, "variant_animation_name") == "Default")
  assert(#idle.variant_animation[1].animations == 2)

  local hit = ch.base_animation[2]
  assert(names(hit.variant_animation, "variant_animation_name") == "Normal,Heavy",
         names(hit.variant_animation, "variant_animation_name"))

  local heavy = hit.variant_animation[2].animations
  assert(#heavy == 3)
  local durations = { 240, 120, 100 }
  for i, frame in ipairs(heavy) do
    assert(frame.filename == "Heavy-" .. (i - 1), frame.filename)
    assert(frame.duration == durations[i], frame.duration)
    assert(frame.trimmed == true)
    assert(frame.rotated == false)
    -- Same packing as the JSON Array export of the same sprite (frames 5..7).
    local ref = a.frames[4 + i]
    assert(same_rect(frame.frame, ref.frame))
    assert(same_rect(frame.spriteSourceSize, ref.spriteSourceSize))
    assert(frame.sourceSize.w == 192 and frame.sourceSize.h == 128)
  end

  local attack = ch.base_animation[3]
  assert(attack.variant_animation[1].variant_animation_name == "Harmony")
  assert(attack.variant_animation[1].animations[1].filename == "Harmony-0")

  local untagged = ch.base_animation[4].variant_animation[1]
  assert(untagged.variant_animation_name == "Default")
  assert(#untagged.animations == 1)
  assert(untagged.animations[1].filename == "Untagged-0")

  -- "meta" is the same block JSON Array writes.
  assert(c.meta.image == a.meta.image)
  assert(c.meta.size.w == a.meta.size.w and c.meta.size.h == a.meta.size.h)
  assert(names(c.meta.frameTags, "name") == names(a.meta.frameTags, "name"))
  assert(names(c.meta.frameTags, "name") == "Idle,Hit-Normal,Hit-Heavy,Attack-Harmony")
  assert(names(c.meta.layers, "name") == "Character")

  -- Explicit name and pivot, one tag only.
  local only = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson,
                      { characterName="Minnie", pivotX=96, pivotY=128,
                        tag="Hit-Heavy" })
  local och = only.character
  assert(och.name == "Minnie")
  assert(och.animation_pivot.x == 96 and och.animation_pivot.y == 128)
  assert(#och.base_animation == 1, #och.base_animation)
  assert(och.base_animation[1].base_animation_name == "Hit")
  assert(#och.base_animation[1].variant_animation == 1)
  local ov = och.base_animation[1].variant_animation[1]
  assert(ov.variant_animation_name == "Heavy")
  assert(#ov.animations == 3)
  assert(ov.animations[1].filename == "Heavy-0")

  spr:close()
  os.remove(charJson)
  os.remove(arrayJson)
  os.remove(png)
  os.remove(ase)
end

-- Nested tags: a tag that covers other tags (drawn above them in the
-- timeline) is the base animation, the tags inside it are its variants.
do
  local nestedAse = "_test_character_json/Cadence-Nested.aseprite"
  local spr = Sprite(64, 64)
  for i = 2, 14 do spr:newEmptyFrame() end
  local layer = spr.layers[1]
  for f = 1, 14 do
    local img = Image(4 + f, 4)
    img:clear(Color{ r=0, g=255, b=0, a=255 })
    spr:newCel(layer, f, img, Point(f, 2 * f))
  end

  spr:newTag(1, 6).name = "Hit"         -- base; frame 6 is its Default
  spr:newTag(1, 2).name = "Normal"
  spr:newTag(3, 5).name = "Hit-Heavy"   -- "Hit-" is dropped: variant "Heavy"
  spr:newTag(7, 8).name = "Idle"        -- on its own: Idle/Default
  spr:newTag(9, 10).name = "Block"      -- same range, created first: base
  spr:newTag(9, 10).name = "Guard"
  spr:newTag(11, 14).name = "Run"       -- frames 11-12 are its Default
  spr:newTag(13, 14).name = "Fast"
  spr:saveAs(nestedAse)

  local ch = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson).character
  assert(names(ch.base_animation, "base_animation_name") == "Hit,Idle,Block,Run",
         names(ch.base_animation, "base_animation_name"))

  local hit = ch.base_animation[1].variant_animation
  assert(names(hit, "variant_animation_name") == "Normal,Heavy,Default",
         names(hit, "variant_animation_name"))
  assert(#hit[1].animations == 2 and #hit[2].animations == 3 and #hit[3].animations == 1)
  assert(hit[1].animations[2].filename == "Normal-1", hit[1].animations[2].filename)
  assert(hit[2].animations[1].filename == "Heavy-0", hit[2].animations[1].filename)
  assert(hit[3].animations[1].filename == "Hit-0", hit[3].animations[1].filename)

  local idle = ch.base_animation[2].variant_animation
  assert(names(idle, "variant_animation_name") == "Default")
  assert(idle[1].animations[1].filename == "Idle-0")

  local block = ch.base_animation[3].variant_animation
  assert(names(block, "variant_animation_name") == "Guard", names(block, "variant_animation_name"))
  assert(#block[1].animations == 2)

  local run = ch.base_animation[4].variant_animation
  assert(names(run, "variant_animation_name") == "Default,Fast", names(run, "variant_animation_name"))
  assert(run[1].animations[2].filename == "Run-1")
  assert(run[2].animations[1].filename == "Fast-0")

  -- The Item Filename format does not apply: frames keep their variant names.
  local fmt = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson,
                     { filenameFormat="{tag}-{tagframe}.aseprite" }).character
  assert(fmt.base_animation[1].variant_animation[2].animations[1].filename == "Heavy-0",
         fmt.base_animation[1].variant_animation[2].animations[1].filename)

  -- Exporting an inner tag keeps its base.
  local only = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson, { tag="Normal" }).character
  assert(names(only.base_animation, "base_animation_name") == "Hit")
  assert(names(only.base_animation[1].variant_animation, "variant_animation_name") == "Normal")
  assert(#only.base_animation[1].variant_animation[1].animations == 2)

  -- Exporting the base tag keeps its variants.
  local whole = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson, { tag="Hit" }).character
  assert(names(whole.base_animation, "base_animation_name") == "Hit")
  assert(names(whole.base_animation[1].variant_animation, "variant_animation_name") ==
         "Normal,Heavy,Default")

  -- File > Export > Export Character Animation (no UI in batch mode):
  -- Character JSON next to the sprite.
  app.command.ExportCharacterAnimation()
  local auto = read_json("_test_character_json/Cadence-Nested.json")
  assert(auto.character.name == "Cadence")
  assert(names(auto.character.base_animation, "base_animation_name") == "Hit,Idle,Block,Run")

  spr:close()
  os.remove(charJson)
  os.remove(png)
  os.remove("_test_character_json/Cadence-Nested.json")
  os.remove("_test_character_json/Cadence-Nested.png")
  os.remove(nestedAse)
  os.remove("_test_character_json")
end

-- Three levels: base > persona > variant, and the character is playable.
do
  local ase3 = "_test_character_json/Cadence-Personas.aseprite"
  os.execute("mkdir _test_character_json")
  local spr = Sprite(64, 64)
  for i = 2, 16 do spr:newEmptyFrame() end
  local layer = spr.layers[1]
  for f = 1, 16 do
    local img = Image(4 + f, 4)
    img:clear(Color{ r=0, g=0, b=255, a=255 })
    spr:newCel(layer, f, img, Point(f, f))
  end

  spr:newTag(1, 12).name = "Attack"           -- base (three levels)
  spr:newTag(1, 6).name = "Garen"             -- persona
  spr:newTag(1, 2).name = "Harmony"           -- variant
  spr:newTag(3, 4).name = "Garen-Rhythm"      -- "Garen-" dropped: "Rhythm"
  -- frames 5-6: Garen's Default variant
  spr:newTag(7, 10).name = "Attack-Hiroto"    -- "Attack-" dropped: persona "Hiroto"
  spr:newTag(7, 9).name = "Beat"
  -- frame 10: Hiroto's Default; frames 11-12: Attack's Default persona
  spr:newTag(13, 16).name = "Hit"             -- two levels: no persona
  spr:newTag(13, 14).name = "Light"
  spr:saveAs(ase3)

  local ch = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson).character
  assert(ch.isPlayable == true)
  assert(names(ch.base_animation, "base_animation_name") == "Attack,Hit")

  local attack = ch.base_animation[1]
  assert(attack.variant_animation == nil, "three-level base has no variant_animation")
  assert(names(attack.persona, "persona_name") == "Garen,Hiroto,Default",
         names(attack.persona, "persona_name"))
  local garen = attack.persona[1].variant_animation
  assert(names(garen, "variant_animation_name") == "Harmony,Rhythm,Default",
         names(garen, "variant_animation_name"))
  assert(garen[1].animations[2].filename == "Harmony-1", garen[1].animations[2].filename)
  assert(garen[2].animations[1].filename == "Rhythm-0")
  assert(garen[3].animations[1].filename == "Garen-0", garen[3].animations[1].filename)
  local hiroto = attack.persona[2].variant_animation
  assert(names(hiroto, "variant_animation_name") == "Beat,Default")
  assert(#hiroto[1].animations == 3 and #hiroto[2].animations == 1)
  local rest = attack.persona[3].variant_animation
  assert(names(rest, "variant_animation_name") == "Default")
  assert(#rest[1].animations == 2)
  assert(rest[1].animations[1].filename == "Attack-0", rest[1].animations[1].filename)

  -- Playable: a two-level base gets the persona level too, its variants
  -- under a "Default" persona.
  local hit = ch.base_animation[2]
  assert(hit.variant_animation == nil, "playable: base variants move under a persona")
  assert(names(hit.persona, "persona_name") == "Default", names(hit.persona, "persona_name"))
  local hitVariants = hit.persona[1].variant_animation
  assert(names(hitVariants, "variant_animation_name") == "Light,Default")
  assert(hitVariants[1].animations[1].filename == "Light-0", hitVariants[1].animations[1].filename)
  assert(hitVariants[2].animations[1].filename == "Hit-0", hitVariants[2].animations[1].filename)

  -- Exporting a variant keeps its persona and base.
  local only = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson, { tag="Beat" }).character
  assert(only.isPlayable == true)
  assert(names(only.base_animation, "base_animation_name") == "Attack")
  assert(names(only.base_animation[1].persona, "persona_name") == "Hiroto")
  assert(names(only.base_animation[1].persona[1].variant_animation,
               "variant_animation_name") == "Beat")

  -- Exporting a two-level base only: not playable.
  local hitOnly = export(SpriteSheetDataFormat.CHARACTER_JSON, charJson, { tag="Hit" }).character
  assert(hitOnly.isPlayable == false)
  assert(hitOnly.base_animation[1].persona == nil, "not playable: no persona level")
  assert(names(hitOnly.base_animation[1].variant_animation, "variant_animation_name") ==
         "Light,Default")

  spr:close()
  os.remove(charJson)
  os.remove(png)
  os.remove(ase3)
  os.remove("_test_character_json")
end

print("export_character_json.lua: OK")
