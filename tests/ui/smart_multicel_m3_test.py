"""M3 UI tests for Feature F7 (Layer Properties multi-SO) and Feature F9 (MoveMask, Timeline Cut, Pencil replay)."""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402


def walk_widgets(t):
    out = []

    def rec(w):
        out.append(w)
        for c in w.get("children", []):
            rec(c)

    for w in t.ui(all=True).get("windows", []):
        rec(w)
    return out


def find_widget_by_id(t, widget_id):
    for w in walk_widgets(t):
        if w.get("id") == widget_id and w.get("visible", True):
            return w
    return None


def find_widget_by_text(t, text):
    for w in walk_widgets(t):
        if w.get("text") == text and w.get("visible", True):
            return w
    return None


def focus_timeline(t):
    t.lua("app.command.Timeline{ open=true }")
    t.sleep(100)
    tl = t.wait_for(lambda: find_widget_by_id(t, "timeline"), timeout=5.0)
    rx, ry, rw, rh = tl["rect"]
    scr = t.ui()["screen"]
    cx = min(scr[2] - 20, rx + min(rw - 48, max(120, rw // 2)))
    cy = min(scr[3] - 8, ry + rh - 12)
    t.click(cx, cy)
    t.sleep(80)


def open_layer_properties(t):
    try:
        t.lua("app.command.LayerProperties()")
    except UiTestError as err:
        if "no result" not in str(err):
            raise
    t.wait_for(lambda: find_widget_by_id(t, "sm_angle"), timeout=5.0)


def enter_field(t, widget_id, value):
    w = t.wait_for(lambda: find_widget_by_id(t, widget_id), timeout=5.0)
    rx, ry, rw, rh = w["rect"]
    t.click(rx + rw // 2, ry + rh // 2)
    t.key("a", mods="ctrl")
    t.type(value)


def click_widget_id(t, widget_id):
    w = t.wait_for(lambda: find_widget_by_id(t, widget_id), timeout=5.0)
    rx, ry, rw, rh = w["rect"]
    t.click(rx + rw // 2, ry + rh // 2)


def make_source_sprite(exe, env, path, w, h, r, g, b, with_tags=False):
    script = path + ".setup.lua"
    tags_code = ""
    if with_tags:
        tags_code = """
s:newEmptyFrame(2)
local img2 = Image(%d, %d)
img2:clear(Color{r=0, g=255, b=0, a=255})
if s.layers[1]:cel(2) then s:deleteCel(s.layers[1], 2) end
s:newCel(s.layers[1], 2, img2)
local a = s:newTag(1, 1); a.name = "Idle"
local b = s:newTag(2, 2); b.name = "Attack"
""" % (w, h)
    with open(script, "w") as f:
        f.write("""
local s = Sprite(%d, %d)
local img = Image(%d, %d)
img:clear(Color{r=%d, g=%d, b=%d, a=255})
s:newCel(s.layers[1], 1, img)
%s
s:saveAs(%s)
""" % (w, h, w, h, r, g, b, tags_code, json.dumps(path)))
    subprocess.run([exe, "-b", "--script", script], env=env, check=True)


def run_m3_suite(exe):
    with UiTest(exe=exe, timeout=120) as t:
        env = dict(os.environ, ASEPRITE_USER_FOLDER=t.user_dir)
        red_src = os.path.join(t.workdir, "m3_src_red.aseprite").replace("\\", "/")
        blue_src = os.path.join(t.workdir, "m3_src_blue.aseprite").replace("\\", "/")
        make_source_sprite(exe, env, red_src, 4, 6, 255, 0, 0, with_tags=True)
        make_source_sprite(exe, env, blue_src, 4, 6, 0, 0, 255, with_tags=True)

        # =====================================================================
        # 1. F7 Multi-SO Layer Properties + Dirty-Field Isolation + Reset + Undo
        # =====================================================================
        t.lua("""
local h = Sprite(32, 32)
h:newEmptyFrame(2)
h:newEmptyFrame(3)
h:newEmptyFrame(4)
app.activeFrame = 1

app.command.PlaceSmartObject{filename=%s, ui=false}
local so1 = app.activeLayer
so1.name = "SO_1"
so1:setTransform(4, 4, 1.0, 1.0, 0.0, false, false)

app.command.PlaceSmartObject{filename=%s, ui=false}
local so2 = app.activeLayer
so2.name = "SO_2"
so2:setTransform(18, 12, 2.0, 1.0, 0.0, true, false)

local lockedGrp = h:newGroup()
lockedGrp.name = "LockedGrp"
app.command.PlaceSmartObject{filename=%s, ui=false}
local soLocked = app.activeLayer
soLocked.name = "SO_Locked"
soLocked.parent = lockedGrp
lockedGrp.isEditable = false

app.command.PlaceSmartObject{filename=%s, ui=false}
local soHidden = app.activeLayer
soHidden.name = "SO_Hidden"
soHidden.isVisible = false

app.command.Timeline{open=true}
app.activeLayer = so1
app.activeFrame = 2
app.range:clear()
app.range.layers = { so1, so2, soLocked, soHidden }
app.range.frames = { 2, 3 }
""" % (json.dumps(red_src), json.dumps(blue_src), json.dumps(red_src), json.dumps(red_src)))
        t.sleep(120)

        open_layer_properties(t)
        # Edit ONLY angle -> must preserve distinct scale/flipH/position across SO_1 & SO_2
        enter_field(t, "sm_angle", "90")
        t.sleep(450)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local h = app.activeSprite
local so1 = find_layer(h, "SO_1")
local so2 = find_layer(h, "SO_2")
local soLocked = find_layer(h, "SO_Locked")
local soHidden = find_layer(h, "SO_Hidden")

for _, f in ipairs({"1", "2"}) do
  local t1 = so1.properties("smart_object_frame_transforms")[f]
  local t2 = so2.properties("smart_object_frame_transforms")[f]
  assert(t1 and math.abs(t1[5] - 90) < 1e-3, "SO_1 angle must be 90")
  assert(math.abs(t1[1] - 4) < 1e-3 and math.abs(t1[3] - 1.0) < 1e-3 and (t1[6] == 0 or t1[6] == false),
    "SO_1 pos/scale/flipH must be preserved")
  assert(t2 and math.abs(t2[5] - 90) < 1e-3, "SO_2 angle must be 90")
  assert(math.abs(t2[1] - 18) < 1e-3 and math.abs(t2[3] - 2.0) < 1e-3 and (t2[6] == 1 or t2[6] == true),
    "SO_2 pos/scale/flipH must be preserved without clobbering!")
end
assert(not so1.properties("smart_object_frame_transforms")["0"], "frame 1 must stay untouched")
assert(not so1.properties("smart_object_frame_transforms")["3"], "frame 4 must stay untouched")
assert(not soLocked.properties("smart_object_frame_transforms")["1"], "locked group SO must skip")
assert(not soHidden.properties("smart_object_frame_transforms")["1"], "hidden SO must skip")
""")

        # Apply animation states across both SOs
        enter_field(t, "sm_states", "1=Idle;2=Attack")
        click_widget_id(t, "sm_states_apply")
        t.sleep(250)
        t.lua("""
local h = app.activeSprite
local so1, so2
for _, l in ipairs(h.layers) do
  if l.name == "SO_1" then so1 = l end
  if l.name == "SO_2" then so2 = l end
end
assert(so1.smartObjectAnimationStates == "1=Idle;2=Attack")
assert(so2.smartObjectAnimationStates == "1=Idle;2=Attack")
""")

        # Reset transforms across both SOs & frames 2,3 and verify single Ctrl+Z / Ctrl+Y
        click_widget_id(t, "sm_reset")
        t.sleep(200)
        t.key("esc")
        t.sleep(100)
        t.lua("""
local h = app.activeSprite
local so1, so2
for _, l in ipairs(h.layers) do
  if l.name == "SO_1" then so1 = l end
  if l.name == "SO_2" then so2 = l end
end
for _, f in ipairs({"1", "2"}) do
  local t1 = so1.properties("smart_object_frame_transforms")[f]
  local t2 = so2.properties("smart_object_frame_transforms")[f]
  assert(math.abs(t1[5]) < 1e-3 and math.abs(t1[3] - 1.0) < 1e-3 and (t1[6] == 0 or t1[6] == false))
  assert(math.abs(t2[5]) < 1e-3 and math.abs(t2[3] - 1.0) < 1e-3 and (t2[6] == 0 or t2[6] == false))
  assert(math.abs(t1[1] - 4) < 1e-3 and math.abs(t2[1] - 18) < 1e-3, "Reset must preserve pos")
end
""")
        t.key("z", mods="ctrl")
        t.sleep(120)
        t.lua("""
local h = app.activeSprite
local so1, so2
for _, l in ipairs(h.layers) do
  if l.name == "SO_1" then so1 = l end
  if l.name == "SO_2" then so2 = l end
end
assert(math.abs(so1.properties("smart_object_frame_transforms")["1"][5] - 90) < 1e-3)
assert(math.abs(so2.properties("smart_object_frame_transforms")["2"][5] - 90) < 1e-3)
assert(so2.properties("smart_object_frame_transforms")["2"][6] == 1 or so2.properties("smart_object_frame_transforms")["2"][6] == true)
""")
        t.key("y", mods="ctrl")
        t.sleep(120)
        t.lua("""
local h = app.activeSprite
local so2
for _, l in ipairs(h.layers) do
  if l.name == "SO_2" then so2 = l end
end
assert(math.abs(so2.properties("smart_object_frame_transforms")["2"][5]) < 1e-3)
""")
        print("PASS 1: F7 multi-SO Layer Properties, dirty-field isolation, Tag states, Reset & Undo/Redo")

        # =====================================================================
        # 2. F9 MoveMask(wrap=true), Timeline Ctrl+X preemption, Pencil multi-cel
        # =====================================================================
        t.lua("""
local s = Sprite(16, 16)
s:newEmptyFrame(2)
s:newEmptyFrame(3)

local n1 = s.layers[1]
n1.name = "N1"
local n2 = s:newLayer()
n2.name = "N2"

local red = Color{r=255, g=0, b=0, a=255}
local blue = Color{r=0, g=0, b=255, a=255}
for _, f in ipairs({1, 2, 3}) do
  local i1 = Image(16, 16)
  i1:drawPixel(2, 2, red)
  if n1:cel(f) then s:deleteCel(n1, f) end
  s:newCel(n1, f, i1)

  local i2 = Image(16, 16)
  i2:drawPixel(2, 2, blue)
  s:newCel(n2, f, i2)
end

s.selection = Selection(Rectangle(2, 2, 6, 6))
app.command.Timeline{open=true}
app.activeLayer = n1
app.activeFrame = 1
app.range:clear()
app.range.layers = { n1, n2 }
app.range.frames = { 1, 2 }

app.command.MoveMask{target="content", wrap=true, direction="right", quantity=2}
""")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local n1, n2 = s.layers[1], s.layers[2]
for _, f in ipairs({1, 2}) do
  local c1 = n1:cel(f)
  local c2 = n2:cel(f)
  assert(c1.image:getPixel(4 - c1.position.x, 2 - c1.position.y) == app.pixelColor.rgba(255,0,0,255))
  assert(c2.image:getPixel(4 - c2.position.x, 2 - c2.position.y) == app.pixelColor.rgba(0,0,255,255))
end
local c1f3 = n1:cel(3)
assert(c1f3.image:getPixel(2 - c1f3.position.x, 2 - c1f3.position.y) == app.pixelColor.rgba(255,0,0,255))
""")
        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local c1 = s.layers[1]:cel(1)
local c2 = s.layers[2]:cel(2)
assert(c1.image:getPixel(2 - c1.position.x, 2 - c1.position.y) == app.pixelColor.rgba(255,0,0,255))
assert(c2.image:getPixel(2 - c2.position.x, 2 - c2.position.y) == app.pixelColor.rgba(0,0,255,255))
""")

        # Timeline Ctrl+X preemption even with visible marquee selection
        t.lua("""
local s = app.activeSprite
app.command.PlaceSmartObject{filename=%s, ui=false}
local so = app.activeLayer
so.name = "SO_Cut"

local locked = s:newLayer()
locked.name = "N_Locked"
for _, f in ipairs({1, 2, 3}) do
  local img = Image(4, 4)
  img:clear(Color{r=0, g=255, b=0, a=255})
  s:newCel(locked, f, img, Point(1, 1))
end
locked.isEditable = false

local hidden = s:newLayer()
hidden.name = "N_Hidden"
for _, f in ipairs({1, 2, 3}) do
  local img = Image(4, 4)
  img:clear(Color{r=0, g=255, b=0, a=255})
  s:newCel(hidden, f, img, Point(1, 1))
end
hidden.isVisible = false

s.selection = Selection(Rectangle(0, 0, 8, 8))
app.activeLayer = s.layers[1]
app.activeFrame = 2
app.range:clear()
app.range.layers = { s.layers[1], so, locked, hidden }
app.range.frames = { 2, 3 }
""" % json.dumps(red_src))
        t.sleep(100)
        focus_timeline(t)
        t.key("x", mods="ctrl")
        t.sleep(120)
        t.lua("""
local s = app.activeSprite
local n1 = s.layers[1]
local so, locked, hidden
for _, l in ipairs(s.layers) do
  if l.name == "SO_Cut" then so = l end
  if l.name == "N_Locked" then locked = l end
  if l.name == "N_Hidden" then hidden = l end
end
assert(n1:cel(1) ~= nil and n1:cel(2) == nil and n1:cel(3) == nil, "N1 frames 2,3 must be cut")
assert(so:cel(1) ~= nil and so:cel(2) == nil and so:cel(3) == nil, "SO frames 2,3 must be cut")
assert(locked:cel(2) ~= nil and hidden:cel(2) ~= nil, "locked/hidden must not be cut")
""")
        t.key("z", mods="ctrl")
        t.sleep(120)
        t.lua("""
local s = app.activeSprite
local n1 = s.layers[1]
local so
for _, l in ipairs(s.layers) do
  if l.name == "SO_Cut" then so = l end
end
assert(n1:cel(2) ~= nil and n1:cel(3) ~= nil, "Undo must restore cut N1 cels")
assert(so:cel(2) ~= nil and so:cel(3) ~= nil, "Undo must restore cut SO cels")
""")

        # Cut SO_Cut frame 1 via Timeline Ctrl+X, then Rotate{target="mask"} on frame 2 -> must NOT resurrect frame 1
        t.lua("""
local s = app.activeSprite
local so
for _, l in ipairs(s.layers) do
  if l.name == "SO_Cut" then so = l end
end
s.selection:deselect()
app.activeLayer = so
app.activeFrame = 1
app.range:clear()
app.range.layers = { so }
app.range.frames = { 1 }
""")
        t.sleep(80)
        focus_timeline(t)
        t.key("x", mods="ctrl")
        t.sleep(120)
        t.lua("""
local s = app.activeSprite
local so
for _, l in ipairs(s.layers) do
  if l.name == "SO_Cut" then so = l end
end
assert(so:cel(1) == nil, "SO_Cut frame 1 must be nil after Timeline Ctrl+X")
app.activeLayer = so
app.activeFrame = 2
app.range:clear()
app.range.layers = { so }
app.range.frames = { 2 }
app.command.Rotate{target="mask", angle=90, ui=false}
assert(so:cel(1) == nil, "Rotate(target=mask) on frame 2 must NOT resurrect cut frame 1")
assert(so:cel(2) ~= nil and so:cel(2).image.width == 6 and so:cel(2).image.height == 4,
  "SO_Cut frame 2 must rotate to 6x4")
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.key("z", mods="ctrl")
        t.sleep(100)

        # Pencil multi-cel drag with mixed [SO, N1, N2] (activeLayer = SO!)
        t.lua("""
local s = app.activeSprite
s.selection:deselect()
local n1, n2, so
for _, l in ipairs(s.layers) do
  if l.name == "N1" then n1 = l end
  if l.name == "N2" then n2 = l end
  if l.name == "SO_Cut" then so = l end
end
app.activeTool = 'pencil'
app.fgColor = Color{r=255, g=255, b=0, a=255}
app.editor.zoom = 8
app.activeLayer = so
app.activeFrame = 1
app.range:clear()
app.range.layers = { so, n1, n2 }
app.range.frames = { 1, 2 }
""")
        t.sleep(120)
        acs = t.call("active_cel_screen")
        bx, by, bw, bh = acs["bounds"]
        cx, cy = bx + bw // 2, by + bh // 2
        t.drag(cx - 24, cy, cx + 24, cy, steps=8)
        t.sleep(120)
        t.lua("""
local s = app.activeSprite
local n1, n2, so
for _, l in ipairs(s.layers) do
  if l.name == "N1" then n1 = l end
  if l.name == "N2" then n2 = l end
  if l.name == "SO_Cut" then so = l end
end
local yellow = app.pixelColor.rgba(255, 255, 0, 255)
local function count_yellow(cel)
  local count = 0
  for it in cel.image:pixels() do
    if it() == yellow then count = count + 1 end
  end
  return count
end
assert(count_yellow(n1:cel(1)) >= 3, "N1 f1 must receive pencil stroke")
assert(count_yellow(n1:cel(2)) == count_yellow(n1:cel(1)), "N1 f2 must match N1 f1")
assert(count_yellow(n2:cel(1)) == count_yellow(n1:cel(1)), "N2 f1 must match N1 f1")
assert(count_yellow(n2:cel(2)) == count_yellow(n1:cel(1)), "N2 f2 must match N1 f1")
assert(count_yellow(n1:cel(3)) == 0, "unselected frame 3 must stay untouched")
assert(count_yellow(so:cel(1)) == 0, "SO must stay untouched")
""")
        t.key("z", mods="ctrl")
        t.sleep(120)
        t.lua("""
local s = app.activeSprite
local yellow = app.pixelColor.rgba(255, 255, 0, 255)
for _, lname in ipairs({"N1", "N2"}) do
  for _, l in ipairs(s.layers) do
    if l.name == lname then
      for _, f in ipairs({1, 2}) do
        for it in l:cel(f).image:pixels() do
          assert(it() ~= yellow, "single Ctrl+Z must revert all replayed pencil strokes")
        end
      end
    end
  end
end
""")
        print("PASS 2: F9 MoveMask(wrap=true), Timeline Ctrl+X preemption, Pencil mixed multi-cel drag")

        # =====================================================================
        # 3. F9 Explicit LayerGroup active + Pencil multi-cel drag + Undo/Redo
        #    + GUI-propagated {grp, C1} isolation + disabled-range/locked safety
        # =====================================================================
        t.lua("""
local s = Sprite(16, 16)
s:newEmptyFrame(2)
s:newEmptyFrame(3)

local grp = s:newGroup()
grp.name = "Grp"

local c1 = s:newLayer()
c1.name = "C1"
c1.parent = grp

local c2 = s:newLayer()
c2.name = "C2"
c2.parent = grp

local cLocked = s:newLayer()
cLocked.name = "C_Locked"
cLocked.parent = grp

local cHidden = s:newLayer()
cHidden.name = "C_Hidden"
cHidden.parent = grp

app.command.PlaceSmartObject{filename=%s, ui=false}
local cSo = app.activeLayer
cSo.name = "C_SO"
cSo.parent = grp

local noCelsGrp = s:newGroup()
noCelsGrp.name = "NoCelsGrp"
local cEmpty = s:newLayer()
cEmpty.name = "C_Empty"
cEmpty.parent = noCelsGrp

local emptyGrp = s:newGroup()
emptyGrp.name = "EmptyOrLockedGrp"
local cOnlyLocked = s:newLayer()
cOnlyLocked.name = "C_OnlyLocked"
cOnlyLocked.parent = emptyGrp

for _, l in ipairs({c1, c2, cLocked, cHidden, cOnlyLocked}) do
  for _, f in ipairs({1, 2, 3}) do
    local img = Image(16, 16)
    img:clear(Color{r=10, g=10, b=10, a=255})
    s:newCel(l, f, img)
  end
end
cLocked.isEditable = false
cHidden.isVisible = false
cOnlyLocked.isEditable = false

app.command.Timeline{open=true}
app.activeTool = 'pencil'
app.fgColor = Color{r=0, g=255, b=128, a=255}
app.editor.zoom = 8
app.activeLayer = c1
app.activeFrame = 1
""" % json.dumps(red_src))
        t.sleep(100)
        acs = t.call("active_cel_screen")
        bx, by, bw, bh = acs["bounds"]
        cx, cy = bx + bw // 2, by + bh // 2
        t.lua("""
local s = app.activeSprite
local grp
for _, l in ipairs(s.layers) do
  if l.name == "Grp" then grp = l end
end
app.activeLayer = grp
app.activeFrame = 1
app.range:clear()
app.range.layers = { grp }
app.range.frames = { 1, 2 }
""")
        t.sleep(100)
        t.drag(cx - 24, cy, cx + 24, cy, steps=8)
        t.sleep(120)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local c1 = find_layer(s, "C1")
local c2 = find_layer(s, "C2")
local cLocked = find_layer(s, "C_Locked")
local cHidden = find_layer(s, "C_Hidden")
local cSo = find_layer(s, "C_SO")
local green = app.pixelColor.rgba(0, 255, 128, 255)
local function count_color(cel, col)
  if not cel then return 0 end
  local n = 0
  for it in cel.image:pixels() do
    if it() == col then n = n + 1 end
  end
  return n
end
local n11 = count_color(c1:cel(1), green)
assert(n11 >= 3, "Explicit LayerGroup active must paint C1 f1 (got " .. n11 .. ")")
assert(count_color(c1:cel(2), green) == n11, "C1 f2 must match C1 f1")
assert(count_color(c2:cel(1), green) == n11, "C2 f1 must match C1 f1")
assert(count_color(c2:cel(2), green) == n11, "C2 f2 must match C1 f1")
assert(count_color(c1:cel(3), green) == 0, "C1 unselected f3 must stay untouched")
assert(count_color(c2:cel(3), green) == 0, "C2 unselected f3 must stay untouched")
assert(count_color(cLocked:cel(1), green) == 0, "C_Locked must stay untouched")
assert(count_color(cHidden:cel(1), green) == 0, "C_Hidden must stay untouched")
assert(count_color(cSo:cel(1), green) == 0, "C_SO must stay untouched")
""")
        # Single Ctrl+Z reverts all child cels, single Ctrl+Y reapplies them
        t.key("z", mods="ctrl")
        t.sleep(120)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local green = app.pixelColor.rgba(0, 255, 128, 255)
for _, lname in ipairs({"C1", "C2"}) do
  local l = find_layer(s, lname)
  for _, f in ipairs({1, 2}) do
    for it in l:cel(f).image:pixels() do
      assert(it() ~= green, "Single Ctrl+Z must revert " .. lname .. " f" .. f)
    end
  end
end
""")
        t.key("y", mods="ctrl")
        t.sleep(120)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local green = app.pixelColor.rgba(0, 255, 128, 255)
local function count_color(cel, col)
  local n = 0
  for it in cel.image:pixels() do
    if it() == col then n = n + 1 end
  end
  return n
end
local c1 = find_layer(s, "C1")
local c2 = find_layer(s, "C2")
assert(count_color(c1:cel(1), green) >= 3, "Single Ctrl+Y must restore C1 f1")
assert(count_color(c2:cel(2), green) == count_color(c1:cel(1), green), "Single Ctrl+Y must restore C2 f2")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)

        # GUI-propagated {grp, C1} with activeLayer = grp -> paints ONLY C1, skips C2
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local grp = find_layer(s, "Grp")
local c1 = find_layer(s, "C1")
app.fgColor = Color{r=255, g=0, b=255, a=255}
app.activeLayer = grp
app.activeFrame = 1
app.range:clear()
app.range.layers = { grp, c1 }
app.range.frames = { 1, 2 }
""")
        t.sleep(100)
        t.drag(cx - 24, cy, cx + 24, cy, steps=8)
        t.sleep(120)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local c1 = find_layer(s, "C1")
local c2 = find_layer(s, "C2")
local mag = app.pixelColor.rgba(255, 0, 255, 255)
local function count_color(cel, col)
  local n = 0
  for it in cel.image:pixels() do
    if it() == col then n = n + 1 end
  end
  return n
end
assert(count_color(c1:cel(1), mag) >= 3, "GUI-propagated {grp, C1} must paint C1 f1")
assert(count_color(c1:cel(2), mag) == count_color(c1:cel(1), mag), "GUI-propagated {grp, C1} must paint C1 f2")
assert(count_color(c2:cel(1), mag) == 0 and count_color(c2:cel(2), mag) == 0,
  "GUI-propagated {grp, C1} must NOT paint sibling C2")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)

        # Safety: LayerGroup active with disabled range OR all-locked group must no-op cleanly without sticking
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local grp = find_layer(s, "Grp")
app.fgColor = Color{r=0, g=128, b=255, a=255}
app.activeLayer = grp
app.activeFrame = 1
app.range:clear()
""")
        t.sleep(80)
        t.drag(cx - 16, cy, cx + 16, cy, steps=4)
        t.sleep(80)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local emptyGrp = find_layer(s, "EmptyOrLockedGrp")
app.activeLayer = emptyGrp
app.activeFrame = 1
app.range:clear()
app.range.layers = { emptyGrp }
app.range.frames = { 1, 2 }
""")
        t.sleep(80)
        t.drag(cx - 16, cy, cx + 16, cy, steps=4)
        t.sleep(80)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local noCelsGrp = find_layer(s, "NoCelsGrp")
app.activeLayer = noCelsGrp
app.activeFrame = 1
app.range:clear()
app.range.layers = { noCelsGrp }
app.range.frames = { 1, 2 }
""")
        t.sleep(80)
        t.drag(cx - 16, cy, cx + 16, cy, steps=4)
        t.sleep(80)
        # Verify nothing painted and editor still accepts normal drawing afterward
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local cyan = app.pixelColor.rgba(0, 128, 255, 255)
for _, lname in ipairs({"C1", "C2", "C_OnlyLocked"}) do
  local l = find_layer(s, lname)
  for it in l:cel(1).image:pixels() do
    assert(it() ~= cyan, "Disabled range / all-locked group must paint 0 pixels on " .. lname)
  end
end
local cEmpty = find_layer(s, "C_Empty")
assert(cEmpty:cel(1) == nil and cEmpty:cel(2) == nil, "NoCelsGrp must not create bogus cels")
local c1 = find_layer(s, "C1")
app.activeLayer = c1
app.activeFrame = 1
app.range:clear()
""")
        t.sleep(80)
        t.drag(cx - 16, cy, cx + 16, cy, steps=4)
        t.sleep(80)
        t.lua("""
local function find_layer(spr, name)
  for _, l in ipairs(spr.layers) do
    if l.name == name then return l end
    if l.isGroup then
      for _, c in ipairs(l.layers) do
        if c.name == name then return c end
      end
    end
  end
end
local s = app.activeSprite
local c1 = find_layer(s, "C1")
local cyan = app.pixelColor.rgba(0, 128, 255, 255)
local n = 0
for it in c1:cel(1).image:pixels() do
  if it() == cyan then n = n + 1 end
end
assert(n >= 2, "Editor must remain responsive after locked/empty-group attempt (got " .. n .. ")")
""")
        print("PASS 3: F9 explicit LayerGroup active Pencil multi-cel + GUI {grp, C1} + safety checks")


def main():
    exe = os.environ.get("ASEPRITE_EXE", "build/bin/aseprite" if os.name != "nt" else None)
    run_m3_suite(exe)
    print("ALL M3 MULTICEL UI TESTS PASSED")


if __name__ == "__main__":
    try:
        main()
    except UiTestError as e:
        print("UiTestError:", e)
        sys.exit(2)
