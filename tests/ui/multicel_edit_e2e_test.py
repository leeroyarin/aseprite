"""Opaque-box E2E UI test suite for Multi-Cel Move & Edit across UI/Timeline/Commands (Tiers 1-4).

Run standalone:
    xvfb-run -a python3 tests/ui/multicel_edit_e2e_test.py
Or via unified runner:
    python3 tests/run_smart_multicel_e2e.py --suite multicel_ui
"""
import argparse
import json
import os
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

try:
    from PIL import Image as PilImage
except ImportError:
    PilImage = None


def resolve_aseprite_exe(explicit=None):
    candidates = []
    if explicit:
        candidates.append(explicit)
    if os.environ.get("ASEPRITE_EXE"):
        candidates.append(os.environ["ASEPRITE_EXE"])
    if platform.system() == "Windows":
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite.exe"))
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite"))
    else:
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite"))
        candidates.append(os.path.join(REPO, "build", "bin", "aseprite.exe"))
    for c in candidates:
        if c and os.path.isfile(c):
            return os.path.abspath(c)
    raise FileNotFoundError("Could not locate aseprite binary in: %r" % (candidates,))


# ---------------------------------------------------------------------------
# 1:1 Screenshot PNG Reader & Pixel Helpers
# ---------------------------------------------------------------------------

def _read_png_stdlib(path):
    data = open(path, "rb").read()
    pos, idat, w, h, ct = 8, b"", 0, 0, 2
    while pos < len(data):
        n, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if typ == b"IHDR":
            w, h, _, ct = struct.unpack(">IIBB", body[:10])
        elif typ == b"IDAT":
            idat += body
        pos += 12 + n
    bpp = 4 if ct == 6 else 3
    raw = zlib.decompress(idat)
    stride = w * bpp
    rows, prev = [], bytearray(stride)
    i = 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(line)
        prev = line
    return w, h, bpp, rows


class ScreenImage:
    def __init__(self, path):
        if PilImage is not None:
            im = PilImage.open(path).convert("RGBA")
            self.w, self.h = im.size
            self._px = im.load()
            self._pil = im
        else:
            self.w, self.h, self._bpp, self._rows = _read_png_stdlib(path)
            self._pil = None

    def rgb(self, x, y):
        if x < 0 or y < 0 or x >= self.w or y >= self.h:
            return (0, 0, 0)
        if self._pil is not None:
            r, g, b, _ = self._px[x, y]
            return (r, g, b)
        row = self._rows[y]
        off = x * self._bpp
        return (row[off], row[off + 1], row[off + 2])


def count_pixels(img, rect, pred):
    x0, y0, rw, rh = [int(round(v)) for v in rect]
    x1 = min(img.w, x0 + rw)
    y1 = min(img.h, y0 + rh)
    x0 = max(0, x0)
    y0 = max(0, y0)
    n = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            if pred(*img.rgb(x, y)):
                n += 1
    return n


def is_red(r, g, b):
    return r > 180 and g < 80 and b < 80


def is_green(r, g, b):
    return g > 170 and r < 80 and b < 80


def is_blue(r, g, b):
    return b > 180 and r < 80 and g < 95


def is_yellow(r, g, b):
    return r > 190 and g > 180 and b < 80


def is_onionskin_red(r, g, b, bg=(48, 48, 56)):
    return (r - bg[0]) > 20 and (r - g) > 15 and (r - b) > 12


def snap(t, path):
    t.screenshot(path)
    return ScreenImage(path)


# ---------------------------------------------------------------------------
# Widget, Timeline, & LayerProperties Helpers
# ---------------------------------------------------------------------------

def walk_widgets(t):
    out = []
    def rec(w):
        out.append(w)
        for c in w.get("children", []):
            rec(c)
    for w in t.ui(all=True)["windows"]:
        rec(w)
    return out


def find_widget_by_id(t, widget_id):
    for w in walk_widgets(t):
        if w.get("id") == widget_id:
            return w
    return None


def find_window(t, cls_substr=None, text=None):
    for w in t.ui(all=True)["windows"]:
        if cls_substr and cls_substr in w.get("cls", ""):
            return w
        if text and w.get("text") == text:
            return w
    return None


def ensure_preview_open(t, want_open):
    win = find_window(t, cls_substr="PreviewEditorWindow", text="Preview")
    is_open = bool(win and win.get("visible", True))
    if is_open != want_open:
        t.lua("app.command.TogglePreview()")
        t.sleep(150)


def ensure_timeline_open(t):
    t.lua("app.command.Timeline{ open=true }")
    t.sleep(100)
    return t.wait_for(lambda: find_widget_by_id(t, "timeline"), timeout=5.0)


def focus_timeline(t):
    tl = ensure_timeline_open(t)
    rx, ry, rw, rh = tl["rect"]
    # Click empty PART_NOTHING space inside Timeline's cels area (away from
    # scrollbars, window edges, and PreviewEditorWindow) to focus Timeline in
    # InputChain without altering Timeline's active range selection.
    scr = t.ui()["screen"]
    cx = min(scr[2] - 20, rx + min(rw - 48, max(120, rw // 2)))
    cy = min(scr[3] - 8, ry + rh - 12)
    t.click(cx, cy)
    t.sleep(80)


def click_widget_safe(t, widget):
    scr_w, scr_h = t.ui()["screen"][2], t.ui()["screen"][3]
    rx, ry, rw, rh = widget["rect"]
    cx = min(scr_w - 4, max(2, rx + min(rw // 2, 10))) if (rx + rw > scr_w) else (rx + rw // 2)
    cy = min(scr_h - 4, max(2, ry + rh // 2))
    t.click(cx, cy)


def enter_widget_text(t, widget_id, text):
    w = find_widget_by_id(t, widget_id)
    assert w is not None, f"Widget {widget_id!r} not found"
    click_widget_safe(t, w)
    t.key("a", mods="ctrl")
    t.type(text)


def open_layer_properties(t):
    try:
        t.lua("app.command.LayerProperties()")
    except UiTestError as err:
        if "no result" not in str(err):
            raise
    t.wait_for(lambda: find_widget_by_id(t, "sm_states_apply") or t.find(text="Apply states"), timeout=8.0)


def close_layer_properties(t):
    w = find_widget_by_id(t, "name") or find_widget_by_id(t, "sm_angle")
    if w is not None:
        click_widget_safe(t, w)
        t.sleep(40)
    t.key("esc")
    t.wait_for(lambda: find_window(t, cls_substr="LayerPropertiesWindow") is None, timeout=5.0)


def close_all_sprites(t):
    t.lua("""
while app.activeSprite do
  app.activeSprite:close()
end
""")


# ---------------------------------------------------------------------------
# Fixture Generation & Reload Verification
# ---------------------------------------------------------------------------

def make_fixtures(exe, workdir):
    lua_path = os.path.join(workdir, "make_mc_fixtures.lua")
    red_src = os.path.join(workdir, "mc_red_8x8.aseprite").replace("\\", "/")
    asym_src = os.path.join(workdir, "mc_asym_16x16.aseprite").replace("\\", "/")
    tag_src = os.path.join(workdir, "mc_tag_12x12.aseprite").replace("\\", "/")
    t1_so_move = os.path.join(workdir, "t1_so_move.aseprite").replace("\\", "/")
    t1_mixed_move = os.path.join(workdir, "t1_mixed_move.aseprite").replace("\\", "/")
    t3_mc_host = os.path.join(workdir, "t3_mc_host.aseprite").replace("\\", "/")
    t4_walk_host = os.path.join(workdir, "t4_walk_host.aseprite").replace("\\", "/")
    t4_polish_host = os.path.join(workdir, "t4_polish_host.aseprite").replace("\\", "/")

    with open(lua_path, "w", encoding="utf-8") as f:
        f.write(f"""
local function make_solid(path, w, h, col)
  local s = Sprite(w, h, ColorMode.RGB)
  s.layers[1]:cel(1).image:clear(col)
  s:saveAs(path)
  s:close()
end

make_solid({json.dumps(red_src)}, 8, 8, Color{{r=240, g=30, b=30, a=255}})

do
  local s = Sprite(16, 16, ColorMode.RGB)
  local im = s.layers[1]:cel(1).image
  local green = app.pixelColor.rgba(20, 220, 40, 255)
  local red = app.pixelColor.rgba(245, 25, 25, 255)
  for y = 2, 13 do
    for x = 2, 4 do im:drawPixel(x, y, green) end
  end
  for x = 2, 13 do
    for y = 11, 13 do im:drawPixel(x, y, green) end
  end
  for y = 1, 5 do
    for x = 1, 5 do im:drawPixel(x, y, red) end
  end
  s:saveAs({json.dumps(asym_src)})
  s:close()
end

do
  local s = Sprite(12, 12, ColorMode.RGB)
  s:newEmptyFrame(2)
  local i1 = Image(12, 12, ColorMode.RGB); i1:clear(Color{{r=30, g=210, b=60, a=255}})
  local i2 = Image(12, 12, ColorMode.RGB); i2:clear(Color{{r=240, g=30, b=30, a=255}})
  for y = 0, 3 do for x = 0, 3 do i2:drawPixel(x, y, app.pixelColor.rgba(255, 240, 30, 255)) end end
  if s.layers[1]:cel(1) then s:deleteCel(s.layers[1], 1) end
  s:newCel(s.layers[1], 1, i1)
  if s.layers[1]:cel(2) then s:deleteCel(s.layers[1], 2) end
  s:newCel(s.layers[1], 2, i2)
  local idle = s:newTag(1, 1); idle.name = "Idle"
  local atk = s:newTag(2, 2); atk.name = "Attack"
  s:saveAs({json.dumps(tag_src)})
  s:close()
end

-- T1_multicel_move_so_frames host
do
  local h = Sprite(64, 64, ColorMode.RGB)
  h.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
  h.layers[1].isEditable = false
  for f = 2, 4 do h:newFrame(f) end
  app.command.PlaceSmartObject{{ filename={json.dumps(red_src)}, name="SO", x=12, y=12, ui=false }}
  h:saveAs({json.dumps(t1_so_move)})
  h:close()
end

-- T1_multicel_move_mixed_normal_and_so host
do
  local h = Sprite(64, 64, ColorMode.RGB)
  h.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
  h.layers[1].isEditable = false
  for f = 2, 3 do h:newFrame(f) end
  local body = h:newLayer(); body.name = "Body"
  for f = 1, 3 do
    local im = Image(8, 8, ColorMode.RGB)
    im:clear(Color{{r=25, g=220, b=50, a=255}})
    h:newCel(body, f, im, Point(8, 28))
  end
  app.command.PlaceSmartObject{{ filename={json.dumps(red_src)}, name="HeadSO", x=8, y=12, ui=false }}
  h:saveAs({json.dumps(t1_mixed_move)})
  h:close()
end

-- T3_layer_props_tag_states_rotate_cmd_save_reload host
do
  local h = Sprite(64, 64, ColorMode.RGB)
  h.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
  for f = 2, 3 do h:newFrame(f) end
  app.command.PlaceSmartObject{{ filename={json.dumps(tag_src)}, name="SO_1", x=8, y=10, ui=false }}
  app.command.PlaceSmartObject{{ filename={json.dumps(tag_src)}, name="SO_2", x=34, y=10, ui=false }}
  h:saveAs({json.dumps(t3_mc_host)})
  h:close()
end

-- T4_walk_cycle_repositioning_and_transform host
do
  local h = Sprite(64, 64, ColorMode.RGB)
  h.layers[1].name = "Background"
  h.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
  h.layers[1].isEditable = false
  for f = 2, 4 do h:newFrame(f) end

  local shadow = h:newLayer(); shadow.name = "Shadow"
  local body = h:newLayer(); body.name = "Body"
  for f = 1, 4 do
    local si = Image(10, 4, ColorMode.RGB); si:clear(Color{{r=250, g=230, b=30, a=255}})
    h:newCel(shadow, f, si, Point(12, 34))
    local bi = Image(8, 12, ColorMode.RGB); bi:clear(Color{{r=30, g=220, b=50, a=255}})
    h:newCel(body, f, bi, Point(13, 20))
  end
  app.command.PlaceSmartObject{{ filename={json.dumps(asym_src)}, name="Weapon", x=24, y=14, ui=false }}
  h:saveAs({json.dumps(t4_walk_host)})
  h:close()
end

-- T4_batch_frame_polish_pipeline host
do
  local h = Sprite(64, 64, ColorMode.RGB)
  h.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
  h.layers[1].isEditable = false
  for f = 2, 3 do h:newFrame(f) end

  app.command.PlaceSmartObject{{ filename={json.dumps(tag_src)}, name="PropSO_1", x=6, y=8, ui=false }}
  app.command.PlaceSmartObject{{ filename={json.dumps(tag_src)}, name="PropSO_2", x=34, y=8, ui=false }}

  local obs = h:newLayer(); obs.name = "ObsoleteProp"
  local shd = h:newLayer(); shd.name = "Shading"
  for f = 1, 3 do
    local oi = Image(6, 6, ColorMode.RGB); oi:clear(Color{{r=250, g=40, b=200, a=255}})
    h:newCel(obs, f, oi, Point(4, 40))
    local si = Image(64, 64, ColorMode.RGB)
    h:newCel(shd, f, si, Point(0, 0))
  end
  h:saveAs({json.dumps(t4_polish_host)})
  h:close()
end
""")
    subprocess.run([exe, "-b", "--script", lua_path], check=True)
    return {
        "red": red_src,
        "asym": asym_src,
        "tag": tag_src,
        "t1_so_move": t1_so_move,
        "t1_mixed_move": t1_mixed_move,
        "t3_mc_host": t3_mc_host,
        "t4_walk_host": t4_walk_host,
        "t4_polish_host": t4_polish_host,
    }


def activate_file(t, substr):
    t.lua(f"""
for _, sp in ipairs(app.sprites) do
  if sp.filename:find({json.dumps(substr)}) then
    app.activeSprite = sp
    break
  end
end
""")


# ---------------------------------------------------------------------------
# Test Cases
# ---------------------------------------------------------------------------

def build_tests(fx, tmp_dir):
    tests = []

    def add(tier, name, session, fn):
        tests.append((tier, name, session, fn))

    # --- TIER 1 (>= 7 tests; 10 tests here) ---

    def t1_move_normal_layers(t):
        close_all_sprites(t)
        t.lua("""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{r=48, g=48, b=56, a=255})
s.layers[1].isEditable = false
local l1 = s:newLayer(); l1.name = "L1"
local l2 = s:newLayer(); l2.name = "L2"
local i1 = Image(8, 8, ColorMode.RGB); i1:clear(Color{r=240, g=30, b=30, a=255})
local i2 = Image(8, 8, ColorMode.RGB); i2:clear(Color{r=30, g=220, b=40, a=255})
s:newCel(l1, 1, i1, Point(8, 8))
s:newCel(l2, 1, i2, Point(8, 28))
app.activeLayer = l1
app.activeFrame = 1
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 1 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]  # L1: (8,8) -> 32x32 at zoom=4
        dx, dy = 64, 32  # +16, +8 sprite px at zoom=4
        l2_y = y + 20 * 4  # L2 is 20 sprite px lower at zoom=4

        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "mc_t1_nl_mid.png"))
            l1_old = count_pixels(mid, (x, y, w, h), is_red)
            l1_new = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
            l2_old = count_pixels(mid, (x, l2_y, w, h), is_green)
            l2_new = count_pixels(mid, (x + dx, l2_y + dy, w, h), is_green)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert l1_old < 20 and l1_new > 700 and l2_old < 20 and l2_new > 700, (
            f"Multi-layer normal mid-drag failed: l1=({l1_old}->{l1_new}), l2=({l2_old}->{l2_new})"
        )
        t.lua("""
local s = app.activeSprite
local p1 = s.layers[2]:cel(1).position
local p2 = s.layers[3]:cel(1).position
assert(p1.x == 24 and p1.y == 16, 'L1 pos='..p1.x..','..p1.y)
assert(p2.x == 24 and p2.y == 36, 'L2 pos='..p2.x..','..p2.y)
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local p1, p2 = s.layers[2]:cel(1).position, s.layers[3]:cel(1).position
assert(p1.x == 8 and p1.y == 8 and p2.x == 8 and p2.y == 28, 'Single Undo failed')
""")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local p1, p2 = s.layers[2]:cel(1).position, s.layers[3]:cel(1).position
assert(p1.x == 24 and p1.y == 16 and p2.x == 24 and p2.y == 36, 'Single Redo failed')
""")

    add(1, "T1_multicel_move_normal_layers", "main", t1_move_normal_layers)

    def t1_move_normal_frames(t):
        close_all_sprites(t)
        t.lua("""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{r=48, g=48, b=56, a=255})
s.layers[1].isEditable = false
for f = 2, 4 do s:newFrame(f) end
local l1 = s:newLayer(); l1.name = "L1"
for f = 1, 4 do
  local im = Image(8, 8, ColorMode.RGB); im:clear(Color{r=240, g=30, b=30, a=255})
  s:newCel(l1, f, im, Point(12, 12))
end
app.activeLayer = l1
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local l1 = app.activeSprite.layers[2]
app.range:clear()
app.range.layers = { l1 }
app.range.frames = { 2, 3 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 64, 32  # +16, +8 sprite px at zoom=4
        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "mc_t1_nf_mid.png"))
            old_r = count_pixels(mid, (x, y, w, h), is_red)
            new_r = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert old_r < 20 and new_r > 700, f"Multi-frame normal mid-drag failed ({old_r}->{new_r})"
        t.lua("""
local l1 = app.activeSprite.layers[2]
assert(l1:cel(1).position.x == 12 and l1:cel(1).position.y == 12, 'f1 moved unexpectedly')
assert(l1:cel(2).position.x == 28 and l1:cel(2).position.y == 20, 'f2 pos')
assert(l1:cel(3).position.x == 28 and l1:cel(3).position.y == 20, 'f3 pos')
assert(l1:cel(4).position.x == 12 and l1:cel(4).position.y == 12, 'f4 moved unexpectedly')
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("""
local l1 = app.activeSprite.layers[2]
assert(l1:cel(2).position.x == 12 and l1:cel(2).position.y == 12
   and l1:cel(3).position.x == 12 and l1:cel(3).position.y == 12, 'Single Undo failed across frames')
""")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("""
local l1 = app.activeSprite.layers[2]
assert(l1:cel(2).position.x == 28 and l1:cel(2).position.y == 20
   and l1:cel(3).position.x == 28 and l1:cel(3).position.y == 20, 'Single Redo failed across frames')
""")

    add(1, "T1_multicel_move_normal_frames", "main", t1_move_normal_frames)

    def t1_move_so_frames(t):
        activate_file(t, "t1_so_move")
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[2]
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local sm = app.activeSprite.layers[2]
app.range:clear()
app.range.layers = { sm }
app.range.frames = { 2, 3 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 64, 32
        cx, cy = x + w // 2, y + h // 2
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "mc_t1_sof_mid.png"))
            old_r = count_pixels(mid, (x, y, w, h), is_red)
            new_r = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert old_r < 20 and new_r > 700, f"Multi-frame SO mid-drag failed ({old_r}->{new_r})"
        t.lua("""
local sm = app.activeSprite.layers[2]
local ft = sm.properties("smart_object_frame_transforms")
assert(sm:cel(1).position.x == 12 and sm:cel(1).position.y == 12, 'SO f1 moved unexpectedly')
assert(ft["0"] == nil or (ft["0"][1] == 12 and ft["0"][2] == 12), 'SO f1 frame transform moved')
assert(sm:cel(2).position.x == 28 and sm:cel(2).position.y == 20, 'SO f2 cel pos')
assert(sm:cel(3).position.x == 28 and sm:cel(3).position.y == 20, 'SO f3 cel pos')
assert(ft["1"] and ft["1"][1] == 28 and ft["1"][2] == 20, 'SO f2 UserData transform not persisted')
assert(ft["2"] and ft["2"][1] == 28 and ft["2"][2] == 20, 'SO f3 UserData transform not persisted')
assert(sm:cel(4).position.x == 12 and sm:cel(4).position.y == 12, 'SO f4 moved unexpectedly')
assert(ft["3"] == nil or (ft["3"][1] == 12 and ft["3"][2] == 12), 'SO f4 frame transform moved')
""")
        t.key("z", mods="ctrl")
        t.sleep(60)
        t.lua("""
local sm = app.activeSprite.layers[2]
local ft = sm.properties("smart_object_frame_transforms")
assert(sm:cel(2).position.x == 12 and sm:cel(2).position.y == 12, 'Undo SO f2 cel pos failed')
assert(sm:cel(3).position.x == 12 and sm:cel(3).position.y == 12, 'Undo SO f3 cel pos failed')
assert((ft["1"] == nil or (ft["1"][1] == 12 and ft["1"][2] == 12))
   and (ft["2"] == nil or (ft["2"][1] == 12 and ft["2"][2] == 12)), 'Undo SO UserData failed')
""")
        t.key("y", mods="ctrl")
        t.sleep(60)
        t.lua("""
local sm = app.activeSprite.layers[2]
local ft = sm.properties("smart_object_frame_transforms")
assert(sm:cel(2).position.x == 28 and sm:cel(2).position.y == 20
   and sm:cel(3).position.x == 28 and sm:cel(3).position.y == 20, 'Redo SO cel pos failed')
assert(ft["1"] and ft["1"][1] == 28 and ft["1"][2] == 20
   and ft["2"] and ft["2"][1] == 28 and ft["2"][2] == 20, 'Redo SO UserData failed')
""")
        t.key("s", mods="ctrl")
        t.sleep(200)

    add(1, "T1_multicel_move_so_frames", "file:t1_so_move", t1_move_so_frames)

    def t1_move_mixed_normal_and_so(t):
        activate_file(t, "t1_mixed_move")
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[3]
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 2, 3 }
""")
        acs = t.call("active_cel_screen")  # HeadSO at (8, 12)
        x, y, w, h = acs["bounds"]
        dx, dy = 64, 24  # +16, +6 sprite px at zoom=4
        body_y = y + 16 * 4  # Body at (8, 28) at zoom=4

        cx, cy = x + w // 2, y + h // 2
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "mc_t1_mix_mid.png"))
            so_old = count_pixels(mid, (x, y, w, h), is_red)
            so_new = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
            bd_old = count_pixels(mid, (x, body_y, w, h), is_green)
            bd_new = count_pixels(mid, (x + dx, body_y + dy, w, h), is_green)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert so_old < 20 and so_new > 700 and bd_old < 20 and bd_new > 700, (
            f"Mixed multi-cel mid-drag failed: so=({so_old}->{so_new}), body=({bd_old}->{bd_new})"
        )
        t.lua("""
local s = app.activeSprite
local body, head = s.layers[2], s.layers[3]
local ft = head.properties("smart_object_frame_transforms")
assert(body:cel(1).position.x == 8 and body:cel(1).position.y == 28, 'body f1 moved')
assert(head:cel(1).position.x == 8 and head:cel(1).position.y == 12, 'head f1 moved')
assert(ft["0"] == nil or (ft["0"][1] == 8 and ft["0"][2] == 12), 'head f1 UserData moved')
assert(body:cel(2).position.x == 24 and body:cel(2).position.y == 34, 'body f2')
assert(body:cel(3).position.x == 24 and body:cel(3).position.y == 34, 'body f3')
assert(head:cel(2).position.x == 24 and head:cel(2).position.y == 18, 'head f2')
assert(head:cel(3).position.x == 24 and head:cel(3).position.y == 18, 'head f3')
assert(ft["1"] and ft["1"][1] == 24 and ft["1"][2] == 18, 'head f2 UserData missing')
assert(ft["2"] and ft["2"][1] == 24 and ft["2"][2] == 18, 'head f3 UserData missing')
""")
        t.key("z", mods="ctrl")
        t.sleep(60)
        t.lua("""
local s = app.activeSprite
local body, head = s.layers[2], s.layers[3]
local ft = head.properties("smart_object_frame_transforms")
assert(body:cel(2).position.x == 8 and body:cel(2).position.y == 28
   and body:cel(3).position.x == 8 and body:cel(3).position.y == 28, 'Mixed Undo body failed')
assert(head:cel(2).position.x == 8 and head:cel(2).position.y == 12
   and head:cel(3).position.x == 8 and head:cel(3).position.y == 12, 'Mixed Undo head failed')
assert((ft["1"] == nil or (ft["1"][1] == 8 and ft["1"][2] == 12))
   and (ft["2"] == nil or (ft["2"][1] == 8 and ft["2"][2] == 12)), 'Mixed Undo head UserData failed')
""")
        t.key("y", mods="ctrl")
        t.sleep(60)
        t.lua("""
local s = app.activeSprite
local body, head = s.layers[2], s.layers[3]
local ft = head.properties("smart_object_frame_transforms")
assert(body:cel(2).position.x == 24 and body:cel(2).position.y == 34
   and body:cel(3).position.x == 24 and body:cel(3).position.y == 34, 'Mixed Redo body failed')
assert(head:cel(2).position.x == 24 and head:cel(2).position.y == 18
   and head:cel(3).position.x == 24 and head:cel(3).position.y == 18, 'Mixed Redo head failed')
assert(ft["1"] and ft["1"][1] == 24 and ft["1"][2] == 18
   and ft["2"] and ft["2"][1] == 24 and ft["2"][2] == 18, 'Mixed Redo head UserData failed')
""")
        t.key("s", mods="ctrl")
        t.sleep(200)

    add(1, "T1_multicel_move_mixed_normal_and_so", "file:t1_mixed_move", t1_move_mixed_normal_and_so)

    def _setup_two_sos(t, src_key="asym"):
        close_all_sprites(t)
        t.lua(f"""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
s.layers[1].isEditable = false
for f = 2, 3 do s:newFrame(f) end
app.command.PlaceSmartObject{{ filename={json.dumps(fx[src_key])}, name="SO_A", x=12, y=16, ui=false }}
app.command.PlaceSmartObject{{ filename={json.dumps(fx[src_key])}, name="SO_B", x=36, y=16, ui=false }}
app.activeLayer = s.layers[2]
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 2, 3 }
""")
        t.sleep(80)
        return t.call("active_cel_screen")

    def t1_so_rotate_handle_multicel(t):
        acs = _setup_two_sos(t, "asym")
        x, y, w, h = acs["bounds"]
        sc = acs["scale"]
        bx = x + 96  # SO_B is +24 sprite px right at zoom=4
        rx, ry = x + w // 2, y - 18 * sc
        tl_a = (x, y, w // 2, h // 2)
        tr_a = (x + w // 2, y, w // 2, h // 2)
        tl_b = (bx, y, w // 2, h // 2)
        tr_b = (bx + w // 2, y, w // 2, h // 2)

        before = snap(t, os.path.join(tmp_dir, "mc_t1_rot_before.png"))
        assert count_pixels(before, tl_a, is_red) > 100 and count_pixels(before, tr_a, is_red) == 0, "SO_A initial TL/TR"
        assert count_pixels(before, tl_b, is_red) > 100 and count_pixels(before, tr_b, is_red) == 0, "SO_B initial TL/TR"

        t.move(rx, ry)
        t.call("mouse_down", x=rx, y=ry)
        try:
            t.move(x + w + 28, y + h // 2)
            t.sleep(140)
            mid = snap(t, os.path.join(tmp_dir, "mc_t1_rot_mid.png"))
            tl_am = count_pixels(mid, tl_a, is_red)
            tr_am = count_pixels(mid, tr_a, is_red)
            tl_bm = count_pixels(mid, tl_b, is_red)
            tr_bm = count_pixels(mid, tr_b, is_red)
        finally:
            t.call("mouse_up", x=x + w + 28, y=y + h // 2)
        t.sleep(100)

        assert tl_am < 20 and tr_am > 80, f"SO_A Rotate mid-drag missing ({tl_am}->{tr_am})"
        assert tl_bm < 20 and tr_bm > 80, f"SO_B Rotate mid-drag missing ({tl_bm}->{tr_bm})"
        t.lua("""
local s = app.activeSprite
local a, b = s.layers[2], s.layers[3]
local function ang(sm, f)
  local t = sm.properties("smart_object_frame_transforms")[tostring(f-1)]
  return t and t[5] or sm.angle
end
assert(math.abs(ang(a, 1)) < 1e-3 and math.abs(ang(b, 1)) < 1e-3, 'f1 rotated!')
assert(math.abs(ang(a, 2) - 90) < 10 and math.abs(ang(a, 3) - 90) < 10, 'SO_A f2/f3 not rotated')
assert(math.abs(ang(b, 2) - 90) < 10 and math.abs(ang(b, 3) - 90) < 10, 'SO_B f2/f3 not rotated')
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local a, b = s.layers[2], s.layers[3]
local function ang(sm, f)
  local t = sm.properties("smart_object_frame_transforms")[tostring(f-1)]
  return t and t[5] or sm.angle
end
assert(math.abs(ang(a, 2)) < 1e-3 and math.abs(ang(a, 3)) < 1e-3
   and math.abs(ang(b, 2)) < 1e-3 and math.abs(ang(b, 3)) < 1e-3, 'Single Undo multi-cel rotate failed')
""")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local a, b = s.layers[2], s.layers[3]
local function ang(sm, f)
  local t = sm.properties("smart_object_frame_transforms")[tostring(f-1)]
  return t and t[5] or sm.angle
end
assert(math.abs(ang(a, 2) - 90) < 10 and math.abs(ang(a, 3) - 90) < 10
   and math.abs(ang(b, 2) - 90) < 10 and math.abs(ang(b, 3) - 90) < 10, 'Single Redo multi-cel rotate failed')
""")

    add(1, "T1_multicel_so_rotate_handle", "main", t1_so_rotate_handle_multicel)

    def t1_so_scale_handle_multicel(t):
        acs = _setup_two_sos(t, "red")
        x, y, w, h = acs["bounds"]
        bx = x + 96
        exp_rect_a = (x + w + 2, y + h + 2, 24, 24)
        exp_rect_b = (bx + w + 2, y + h + 2, 24, 24)

        before = snap(t, os.path.join(tmp_dir, "mc_t1_scale_before.png"))
        assert count_pixels(before, exp_rect_a, is_red) == 0 and count_pixels(before, exp_rect_b, is_red) == 0, (
            "Expanded regions not initially empty"
        )

        t.move(x + w, y + h)
        t.call("mouse_down", x=x + w, y=y + h)
        try:
            t.move(x + w * 2, y + h * 2)
            t.sleep(140)
            mid = snap(t, os.path.join(tmp_dir, "mc_t1_scale_mid.png"))
            exp_a = count_pixels(mid, exp_rect_a, is_red)
            exp_b = count_pixels(mid, exp_rect_b, is_red)
        finally:
            t.call("mouse_up", x=x + w * 2, y=y + h * 2)
        t.sleep(100)

        assert exp_a > 200, f"SO_A Scale mid-drag preview missing (exp_a={exp_a})"
        assert exp_b > 200, f"SO_B Scale mid-drag preview missing (exp_b={exp_b})"
        t.lua("""
local s = app.activeSprite
local a, b = s.layers[2], s.layers[3]
local function scxy(sm, f)
  local t = sm.properties("smart_object_frame_transforms")[tostring(f-1)]
  if t then return t[3], t[4] end
  return sm.scale.x, sm.scale.y
end
local a1x, a1y = scxy(a, 1); local b1x, b1y = scxy(b, 1)
assert(math.abs(a1x - 1.0) < 0.05 and math.abs(a1y - 1.0) < 0.05
   and math.abs(b1x - 1.0) < 0.05 and math.abs(b1y - 1.0) < 0.05, 'f1 scaled!')
for _, pair in ipairs({{a, 2}, {a, 3}, {b, 2}, {b, 3}}) do
  local sx, sy = scxy(pair[1], pair[2])
  assert(sx > 1.3 and sy > 1.3, pair[1].name..' f'..pair[2]..' not scaled sx='..sx..' sy='..sy)
end
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local a, b = s.layers[2], s.layers[3]
local function scxy(sm, f)
  local t = sm.properties("smart_object_frame_transforms")[tostring(f-1)]
  if t then return t[3], t[4] end
  return sm.scale.x, sm.scale.y
end
for _, pair in ipairs({{a, 2}, {a, 3}, {b, 2}, {b, 3}}) do
  local sx, sy = scxy(pair[1], pair[2])
  assert(math.abs(sx - 1.0) < 0.05 and math.abs(sy - 1.0) < 0.05,
    'Single Undo multi-cel scale failed on '..pair[1].name..' f'..pair[2])
end
""")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local a, b = s.layers[2], s.layers[3]
local function scxy(sm, f)
  local t = sm.properties("smart_object_frame_transforms")[tostring(f-1)]
  if t then return t[3], t[4] end
  return sm.scale.x, sm.scale.y
end
for _, pair in ipairs({{a, 2}, {a, 3}, {b, 2}, {b, 3}}) do
  local sx, sy = scxy(pair[1], pair[2])
  assert(sx > 1.3 and sy > 1.3, 'Single Redo multi-cel scale failed on '..pair[1].name..' f'..pair[2])
end
""")

    add(1, "T1_multicel_so_scale_handle", "main", t1_so_scale_handle_multicel)

    def t1_layer_properties_multicel(t):
        close_all_sprites(t)
        t.lua(f"""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
for f = 2, 3 do s:newFrame(f) end
app.command.PlaceSmartObject{{ filename={json.dumps(fx["tag"])}, name="SO_1", x=8, y=10, ui=false }}
app.command.PlaceSmartObject{{ filename={json.dumps(fx["tag"])}, name="SO_2", x=34, y=10, ui=false }}
app.activeLayer = s.layers[2]
app.activeFrame = 2
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 2, 3 }
""")
        open_layer_properties(t)

        # Check sm_angle, sm_scale_x, sm_scale_y, sm_flip_h, sm_flip_v, sm_states, sm_reset
        enter_widget_text(t, "sm_angle", "90")
        t.sleep(450)
        enter_widget_text(t, "sm_scale_x", "2")
        enter_widget_text(t, "sm_scale_y", "1.5")
        t.sleep(450)
        click_widget_safe(t, find_widget_by_id(t, "sm_flip_h"))
        t.sleep(100)
        click_widget_safe(t, find_widget_by_id(t, "sm_flip_v"))
        t.sleep(450)

        t.lua("""
local s = app.activeSprite
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
for _, idx in ipairs({2, 3}) do
  local sm = s.layers[idx]
  local p1 = sm.properties("smart_object_frame_transforms")["0"]
  assert(p1 == nil or (math.abs(p1[5]) < 1e-3 and not bval(p1[6])), 'f1 modified by LayerProperties!')
  for _, fk in ipairs({"1", "2"}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    assert(pf ~= nil, sm.name..' missing frame transform '..fk)
    assert(math.abs(pf[5] - 90) < 1e-3, sm.name..' f'..fk..' angle='..tostring(pf[5]))
    assert(math.abs(pf[3] - 2.0) < 1e-3 and math.abs(pf[4] - 1.5) < 1e-3, sm.name..' scale mismatch')
    assert(bval(pf[6]) and bval(pf[7]), sm.name..' flips not applied')
  end
end
""")

        enter_widget_text(t, "sm_states", "1=Idle;2=Attack")
        click_widget_safe(t, find_widget_by_id(t, "sm_states_apply"))
        t.sleep(350)
        t.lua("""
local s = app.activeSprite
local green = app.pixelColor.rgba(30, 210, 60, 255)
local red = app.pixelColor.rgba(240, 30, 30, 255)
local yellow = app.pixelColor.rgba(255, 240, 30, 255)
local function countCol(im, col)
  local n = 0
  for it in im:pixels() do if it() == col then n = n + 1 end end
  return n
end
for _, idx in ipairs({2, 3}) do
  local sm = s.layers[idx]
  assert(sm.smartObjectAnimationStates == "1=Idle;2=Attack", sm.name..' states missing')
  assert(countCol(sm:cel(1).image, green) > 30 and countCol(sm:cel(1).image, red) == 0,
    sm.name..' f1 did not render Idle green tag')
  assert(countCol(sm:cel(2).image, red) > 30 and countCol(sm:cel(2).image, yellow) > 8
     and countCol(sm:cel(2).image, green) == 0,
    sm.name..' f2 did not render Attack red/yellow tag')
end
""")

        click_widget_safe(t, find_widget_by_id(t, "sm_reset"))
        t.sleep(400)
        t.lua("""
local s = app.activeSprite
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
for _, idx in ipairs({2, 3}) do
  local sm = s.layers[idx]
  for _, fk in ipairs({"1", "2"}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    if pf then
      assert(math.abs(pf[5]) < 1e-3 and math.abs(pf[3] - 1.0) < 1e-3 and math.abs(pf[4] - 1.0) < 1e-3
         and not bval(pf[6]) and not bval(pf[7]),
        'Reset did not reset '..sm.name..' f'..fk)
    else
      assert(math.abs(sm.angle) < 1e-3 and math.abs(sm.scale.x - 1.0) < 1e-3
         and math.abs(sm.scale.y - 1.0) < 1e-3 and not sm.flipH and not sm.flipV,
        'Reset fallback transform dirty on '..sm.name)
    end
  end
end
""")
        close_layer_properties(t)
        t.sleep(100)
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
for _, idx in ipairs({2, 3}) do
  local sm = s.layers[idx]
  for _, fk in ipairs({"1", "2"}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    assert(pf and math.abs(pf[5] - 90) < 1e-3 and math.abs(pf[3] - 2.0) < 1e-3
       and math.abs(pf[4] - 1.5) < 1e-3 and bval(pf[6]) and bval(pf[7]),
      'Single Undo after Reset failed on '..sm.name..' f'..fk)
  end
end
""")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
for _, idx in ipairs({2, 3}) do
  local sm = s.layers[idx]
  for _, fk in ipairs({"1", "2"}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    if pf then
      assert(math.abs(pf[5]) < 1e-3 and math.abs(pf[3] - 1.0) < 1e-3 and math.abs(pf[4] - 1.0) < 1e-3
         and not bval(pf[6]) and not bval(pf[7]),
        'Redo Reset failed on '..sm.name..' f'..fk)
    else
      assert(math.abs(sm.angle) < 1e-3 and math.abs(sm.scale.x - 1.0) < 1e-3
         and math.abs(sm.scale.y - 1.0) < 1e-3 and not sm.flipH and not sm.flipV,
        'Redo Reset fallback transform dirty on '..sm.name)
    end
  end
end
""")

    add(1, "T1_multicel_layer_properties", "main", t1_layer_properties_multicel)

    def t1_timeline_cut_ctrl_x(t):
        close_all_sprites(t)
        t.lua("""
local s = Sprite(32, 32, ColorMode.RGB)
local bg = s.layers[1]
local l1 = s:newLayer(); l1.name = "L1"
local l2 = s:newLayer(); l2.name = "L2"
s:deleteLayer(bg)
s:newEmptyFrame(2)
s:newEmptyFrame(3)
for _, lyr in ipairs({l1, l2}) do
  for f = 1, 3 do
    local im = Image(8, 8, ColorMode.RGB); im:clear(Color{r=220, g=40, b=40, a=255})
    s:newCel(lyr, f, im, Point(4, 4))
  end
end
app.activeLayer = l1
app.activeFrame = 2
-- Active canvas marquee so DocView::onCanCut would be true if Timeline did not preempt it
s.selection:select(Rectangle(4, 4, 4, 4))
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[1], s.layers[2] }
app.range.frames = { 2, 3 }
""")
        focus_timeline(t)
        t.key("x", mods="ctrl")
        t.sleep(150)
        t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
assert(l1:cel(1) ~= nil and l2:cel(1) ~= nil, 'f1 cut unexpectedly')
assert(l1:cel(2) == nil and l1:cel(3) == nil, 'l1 f2/f3 not cut (DocView may have preempted Timeline)')
assert(l2:cel(2) == nil and l2:cel(3) == nil, 'l2 f2/f3 not cut')
""")
        # Undo Cut -> all 4 cels restored with original pixels and positions
        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
local red = app.pixelColor.rgba(220, 40, 40, 255)
local function check_cel(c, label)
  assert(c ~= nil, 'Single Undo did not restore ' .. label)
  assert(c.position.x == 4 and c.position.y == 4, 'Restored position mismatch on ' .. label)
  local n = 0
  for it in c.image:pixels() do if it() == red then n = n + 1 end end
  assert(n == 64, 'Restored pixels mismatch on ' .. label .. ' got=' .. n)
end
check_cel(l1:cel(2), 'l1 f2')
check_cel(l1:cel(3), 'l1 f3')
check_cel(l2:cel(2), 'l2 f2')
check_cel(l2:cel(3), 'l2 f3')
""")
        # Redo Cut -> all 4 cels nil again (f1 still intact)
        t.key("y", mods="ctrl")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
assert(l1:cel(1) ~= nil and l2:cel(1) ~= nil, 'Redo Cut disturbed f1')
assert(l1:cel(2) == nil and l1:cel(3) == nil and l2:cel(2) == nil and l2:cel(3) == nil,
  'Redo Cut did not remove all 4 cels')
""")

    add(1, "T1_timeline_cut_ctrl_x", "main", t1_timeline_cut_ctrl_x)

    def t1_multicel_pencil_stroke(t):
        close_all_sprites(t)
        t.lua("""
local s = Sprite(32, 32, ColorMode.RGB)
local bg = s.layers[1]
local l1 = s:newLayer(); l1.name = "L1"
local l2 = s:newLayer(); l2.name = "L2"
s:deleteLayer(bg)
s:newEmptyFrame(2)
s:newEmptyFrame(3)
for _, lyr in ipairs({l1, l2}) do
  for f = 1, 3 do
    local im = Image(32, 32, ColorMode.RGB)
    s:newCel(lyr, f, im, Point(0, 0))
  end
end
app.activeLayer = l1
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "pencil"
app.fgColor = Color{r=240, g=30, b=30, a=255}
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[1], s.layers[2] }
app.range.frames = { 2, 3 }
""")
        acs = t.call("active_cel_screen")  # 32x32 sprite -> 128x128 screen rect
        x, y, w, h = acs["bounds"]
        t.drag(x + 24, y + h // 2, x + w - 24, y + h // 2, steps=8)
        t.sleep(120)
        t.lua("""
local s = app.activeSprite
local red = app.pixelColor.rgba(240, 30, 30, 255)
local function info(lyr, f)
  local c = lyr:cel(f)
  if not c then return 0, "" end
  local n, sum = 0, 0
  for it in c.image:pixels() do
    local p = it()
    if app.pixelColor.rgbaA(p) > 0 then
      assert(p == red, 'unexpected stroke color')
      n = n + 1
      sum = (sum + it.x * 131 + it.y * 977) % 2147483647
    end
  end
  return n, c.position.x..","..c.position.y..":"..n..":"..sum
end
assert(info(s.layers[1], 1) == 0 and info(s.layers[2], 1) == 0, 'f1 drawn unexpectedly')
local n12, s12 = info(s.layers[1], 2)
local n13, s13 = info(s.layers[1], 3)
local n22, s22 = info(s.layers[2], 2)
local n23, s23 = info(s.layers[2], 3)
assert(n12 > 5 and s12 == s13 and s12 == s22 and s12 == s23,
  'Multi-cel pencil stroke parity mismatch: '..s12..' / '..s13..' / '..s22..' / '..s23)
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local function nz(lyr, f)
  local c = lyr:cel(f)
  if not c then return 0 end
  local n = 0
  for it in c.image:pixels() do
    if app.pixelColor.rgbaA(it()) > 0 then n = n + 1 end
  end
  return n
end
assert(nz(s.layers[1], 2) == 0 and nz(s.layers[1], 3) == 0
   and nz(s.layers[2], 2) == 0 and nz(s.layers[2], 3) == 0, 'Single Undo failed on multi-cel pencil')
""")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local function nz(lyr, f)
  local c = lyr:cel(f)
  if not c then return 0 end
  local n = 0
  for it in c.image:pixels() do
    if app.pixelColor.rgbaA(it()) > 0 then n = n + 1 end
  end
  return n
end
assert(nz(s.layers[1], 2) > 5 and nz(s.layers[1], 3) > 5
   and nz(s.layers[2], 2) > 5 and nz(s.layers[2], 3) > 5, 'Single Redo failed on multi-cel pencil')
""")

    add(1, "T1_multicel_pencil_stroke_drag", "main", t1_multicel_pencil_stroke)

    def t1_multicel_movemask_wrap_single_tx(t):
        close_all_sprites(t)
        t.lua("""
local s = Sprite(32, 32, ColorMode.RGB)
local bg = s.layers[1]
local l1 = s:newLayer(); l1.name = "L1"
local l2 = s:newLayer(); l2.name = "L2"
s:deleteLayer(bg)
s:newEmptyFrame(2)
s:newEmptyFrame(3)
local c1 = app.pixelColor.rgba(255, 0, 0, 255)
local c2 = app.pixelColor.rgba(0, 120, 255, 255)
for f = 1, 3 do
  local i1 = Image(32, 32, ColorMode.RGB)
  for y = 4, 7 do for x = 4, 7 do i1:drawPixel(x, y, c1) end end
  s:newCel(l1, f, i1)
  local i2 = Image(32, 32, ColorMode.RGB)
  for y = 4, 7 do for x = 4, 7 do i2:drawPixel(x, y, c2) end end
  s:newCel(l2, f, i2)
end
app.activeLayer = l1
app.activeFrame = 1
s.selection:selectAll()
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local function sprite_pixel(lyr, f, sx, sy)
  local c = lyr:cel(f)
  if not c then return 0 end
  local lx, ly = sx - c.position.x, sy - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[1], s.layers[2] }
app.range.frames = { 1, 2 }
app.command.MoveMask{ target="content", direction="right", units="pixel", quantity=6, wrap=true }
local c1 = app.pixelColor.rgba(255, 0, 0, 255)
local c2 = app.pixelColor.rgba(0, 120, 255, 255)
for _, pair in ipairs({{s.layers[1], c1}, {s.layers[2], c2}}) do
  local lyr, col = pair[1], pair[2]
  for f = 1, 2 do
    assert(sprite_pixel(lyr, f, 4, 4) == 0, lyr.name..' f'..f..' old origin not cleared')
    assert(sprite_pixel(lyr, f, 10, 4) == col and sprite_pixel(lyr, f, 13, 7) == col, lyr.name..' f'..f..' not shifted +6')
  end
  assert(sprite_pixel(lyr, 3, 4, 4) == col and sprite_pixel(lyr, 3, 10, 4) == 0, lyr.name..' f3 touched!')
end
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("""
local function sprite_pixel(lyr, f, sx, sy)
  local c = lyr:cel(f)
  if not c then return 0 end
  local lx, ly = sx - c.position.x, sy - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local s = app.activeSprite
local c1 = app.pixelColor.rgba(255, 0, 0, 255)
local c2 = app.pixelColor.rgba(0, 120, 255, 255)
for _, pair in ipairs({{s.layers[1], c1}, {s.layers[2], c2}}) do
  local lyr, col = pair[1], pair[2]
  for f = 1, 2 do
    assert(sprite_pixel(lyr, f, 4, 4) == col and sprite_pixel(lyr, f, 10, 4) == 0, 'Undo MoveMask failed on '..lyr.name..' f'..f)
  end
end
""")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("""
local function sprite_pixel(lyr, f, sx, sy)
  local c = lyr:cel(f)
  if not c then return 0 end
  local lx, ly = sx - c.position.x, sy - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local s = app.activeSprite
local c1 = app.pixelColor.rgba(255, 0, 0, 255)
local c2 = app.pixelColor.rgba(0, 120, 255, 255)
for _, pair in ipairs({{s.layers[1], c1}, {s.layers[2], c2}}) do
  local lyr, col = pair[1], pair[2]
  for f = 1, 2 do
    assert(sprite_pixel(lyr, f, 4, 4) == 0 and sprite_pixel(lyr, f, 10, 4) == col, 'Redo MoveMask failed on '..lyr.name..' f'..f)
  end
end
""")

    add(1, "T1_multicel_movemask_wrap_single_tx", "main", t1_multicel_movemask_wrap_single_tx)

    # --- TIER 2 (>= 5 tests) ---

    def t2_mixed_locked_hidden_editable(t):
        close_all_sprites(t)
        t.lua(f"""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
s.layers[1].isEditable = false
s:newFrame(2)
local lEdit = s:newLayer(); lEdit.name = "EditL"
local lLock = s:newLayer(); lLock.name = "LockL"
local lHide = s:newLayer(); lHide.name = "HideL"
for _, lyr in ipairs({{lEdit, lLock, lHide}}) do
  for f = 1, 2 do
    local im = Image(10, 10, ColorMode.RGB); im:clear(Color{{r=30, g=220, b=40, a=255}})
    s:newCel(lyr, f, im, Point(10, 10))
  end
end
app.command.PlaceSmartObject{{ filename={json.dumps(fx["red"])}, name="LockSO", x=30, y=10, ui=false }}
local lLockSO = app.activeLayer
app.command.PlaceSmartObject{{ filename={json.dumps(fx["red"])}, name="HideSO", x=30, y=26, ui=false }}
local lHideSO = app.activeLayer
lLock.isEditable = false
lHide.isVisible = false
lLockSO.isEditable = false
lHideSO.isVisible = false
app.activeLayer = lEdit
app.activeFrame = 1
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3], s.layers[4], s.layers[5], s.layers[6] }
app.range.frames = { 1, 2 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 40, 24
        lock_so_x = x + 20 * 4  # x=30 vs x=10 (+20 sprite px at zoom=4)
        so_w = 8 * 4
        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "mc_t2_prot_mid.png"))
            edit_new = count_pixels(mid, (x + dx, y + dy, w, h), is_green)
            lock_so_stay = count_pixels(mid, (lock_so_x, y, so_w, so_w), is_red)
            lock_so_leak = count_pixels(mid, (lock_so_x + dx, y + dy, so_w, so_w), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)
        assert edit_new > 800 and lock_so_stay > 700 and lock_so_leak == 0, (
            f"Mid-drag protected check failed (edit_new={edit_new}, lock_so_stay={lock_so_stay}, leak={lock_so_leak})"
        )
        t.lua("""
local s = app.activeSprite
local lEdit, lLock, lHide, lLockSO, lHideSO = s.layers[2], s.layers[3], s.layers[4], s.layers[5], s.layers[6]
assert(lEdit:cel(1).position.x == 20 and lEdit:cel(1).position.y == 16
   and lEdit:cel(2).position.x == 20 and lEdit:cel(2).position.y == 16, 'EditL did not move')
assert(lLock:cel(1).position.x == 10 and lLock:cel(1).position.y == 10
   and lLock:cel(2).position.x == 10 and lLock:cel(2).position.y == 10, 'Locked normal moved!')
assert(lHide:cel(1).position.x == 10 and lHide:cel(1).position.y == 10
   and lHide:cel(2).position.x == 10 and lHide:cel(2).position.y == 10, 'Hidden normal moved!')
assert(lLockSO:cel(1).position.x == 30 and lLockSO:cel(1).position.y == 10
   and lLockSO:cel(2).position.x == 30 and lLockSO:cel(2).position.y == 10, 'Locked SO moved!')
assert(lHideSO:cel(1).position.x == 30 and lHideSO:cel(1).position.y == 26
   and lHideSO:cel(2).position.x == 30 and lHideSO:cel(2).position.y == 26, 'Hidden SO moved!')
""")
        focus_timeline(t)
        t.key("x", mods="ctrl")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local lEdit, lLock, lHide, lLockSO, lHideSO = s.layers[2], s.layers[3], s.layers[4], s.layers[5], s.layers[6]
assert(lEdit:cel(1) == nil and lEdit:cel(2) == nil, 'EditL not cut')
for _, lyr in ipairs({lLock, lHide, lLockSO, lHideSO}) do
  assert(lyr:cel(1) ~= nil and lyr:cel(2) ~= nil, 'Protected layer cut: '..lyr.name)
end
""")
        t.key("z", mods="ctrl")
        t.sleep(80)
        t.lua("assert(app.activeSprite.layers[2]:cel(1) ~= nil and app.activeSprite.layers[2]:cel(2) ~= nil, 'Undo Cut failed')")
        t.key("y", mods="ctrl")
        t.sleep(80)
        t.lua("assert(app.activeSprite.layers[2]:cel(1) == nil and app.activeSprite.layers[2]:cel(2) == nil, 'Redo Cut failed')")

    add(2, "T2_mixed_locked_hidden_editable", "main", t2_mixed_locked_hidden_editable)

    def t2_linked_cels_no_double_move(t):
        # Part A: Normal linked cels
        close_all_sprites(t)
        t.lua("""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{r=48, g=48, b=56, a=255})
s.layers[1].isEditable = false
local l1 = s:newLayer(); l1.name = "LinkedL"
local im = Image(8, 8, ColorMode.RGB); im:clear(Color{r=240, g=30, b=30, a=255})
s:newCel(l1, 1, im, Point(12, 12))
app.activeLayer = l1
app.activeFrame = 1
app.command.NewFrame{ content="cellinked" }
app.command.NewFrame{ content="cellinked" }
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local l1 = app.activeSprite.layers[2]
app.range:clear()
app.range.layers = { l1 }
app.range.frames = { 2, 3 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 48, 32  # +12, +8 sprite px at zoom=4
        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid_a = snap(t, os.path.join(tmp_dir, "mc_t2_linkA_mid.png"))
            a_old = count_pixels(mid_a, (x, y, w, h), is_red)
            a_new = count_pixels(mid_a, (x + dx, y + dy, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)
        assert a_old < 20 and a_new > 700, f"Linked normal mid-drag failed ({a_old}->{a_new})"
        t.lua("""
local l1 = app.activeSprite.layers[2]
for f = 1, 3 do
  local p = l1:cel(f).position
  assert(p.x == 24 and p.y == 20, 'Linked f'..f..' pos='..p.x..','..p.y)
end
""")
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("local l1=app.activeSprite.layers[2]; for f=1,3 do local p=l1:cel(f).position; assert(p.x==12 and p.y==12) end")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("local l1=app.activeSprite.layers[2]; for f=1,3 do local p=l1:cel(f).position; assert(p.x==24 and p.y==20) end")

        # Part B: 1-frame SO placed across 3 host frames; select frames {2, 3} with onionskin active and non-zero (dx, dy)
        close_all_sprites(t)
        t.lua(f"""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
s.layers[1].isEditable = false
s:newFrame(2)
s:newFrame(3)
app.command.PlaceSmartObject{{ filename={json.dumps(fx["red"])}, name="SharedSO", x=12, y=12, ui=false }}
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
local p = app.preferences.document(s).onionskin
p.active = true
p.prev_frames = 1
p.next_frames = 0
""")
        ensure_timeline_open(t)
        t.lua("""
local sm = app.activeSprite.layers[2]
app.range:clear()
app.range.layers = { sm }
app.range.frames = { 2, 3 }
""")
        acs2 = t.call("active_cel_screen")
        x2, y2, w2, h2 = acs2["bounds"]
        dx2, dy2 = 64, 24  # +16, +6 sprite px at zoom=4
        cx2, cy2 = x2 + w2 // 2, y2 + h2 // 2
        t.call("mouse_down", x=cx2, y=cy2)
        try:
            t.move(cx2 + dx2, cy2 + dy2)
            t.sleep(140)
            mid = snap(t, os.path.join(tmp_dir, "mc_t2_link_mid.png"))
            old_opaque = count_pixels(mid, (x2, y2, w2, h2), is_red)
            old_onion = count_pixels(mid, (x2, y2, w2, h2), is_onionskin_red)
            new_opaque = count_pixels(mid, (x2 + dx2, y2 + dy2, w2, h2), is_red)
            double_opaque = count_pixels(mid, (x2 + 2 * dx2, y2 + 2 * dy2, w2, h2), is_red)
        finally:
            t.call("mouse_up", x=cx2 + dx2, y=cy2 + dy2)
        t.sleep(80)
        assert old_opaque == 0, f"Old rect still has opaque red mid-drag ({old_opaque})"
        assert old_onion > 300, f"Unselected linked SO f1 onionskin ghost corrupted/missing mid-drag ({old_onion})"
        assert new_opaque > 700, f"SO frame 2 mid-drag missing ({new_opaque})"
        assert double_opaque == 0, f"Linked SO double-shifted mid-drag ({double_opaque})"
        t.lua("""
local sm = app.activeSprite.layers[2]
local ft = sm.properties("smart_object_frame_transforms")
assert(sm:cel(1).position.x == 12 and sm:cel(1).position.y == 12, 'Unselected linked SO f1 corrupted!')
assert(ft["0"] == nil or (ft["0"][1] == 12 and ft["0"][2] == 12), 'Unselected linked SO f1 UserData corrupted!')
assert(sm:cel(2).position.x == 28 and sm:cel(2).position.y == 18, 'Selected SO f2 pos='..sm:cel(2).position.x..','..sm:cel(2).position.y)
assert(sm:cel(3).position.x == 28 and sm:cel(3).position.y == 18, 'Selected SO f3 pos='..sm:cel(3).position.x..','..sm:cel(3).position.y)
assert(ft["1"] and ft["1"][1] == 28 and ft["1"][2] == 18, 'SO f2 UserData missing')
assert(ft["2"] and ft["2"][1] == 28 and ft["2"][2] == 18, 'SO f3 UserData missing')
""")
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("""
local sm = app.activeSprite.layers[2]
assert(sm:cel(1).position.x == 12 and sm:cel(2).position.x == 12 and sm:cel(2).position.y == 12
   and sm:cel(3).position.x == 12 and sm:cel(3).position.y == 12, 'Undo linked SO failed')
""")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("""
local sm = app.activeSprite.layers[2]
assert(sm:cel(1).position.x == 12 and sm:cel(2).position.x == 28 and sm:cel(2).position.y == 18
   and sm:cel(3).position.x == 28 and sm:cel(3).position.y == 18, 'Redo linked SO failed')
""")

        # Part C: Linked normal cels under MoveMask(wrap=true) shift once (+5), not 3x (+15)
        close_all_sprites(t)
        t.lua("""
local s = Sprite(48, 48, ColorMode.RGB)
local bg = s.layers[1]
local l1 = s:newLayer(); l1.name = "LinkedMM"
s:deleteLayer(bg)
local im = Image(48, 48, ColorMode.RGB)
local marker = app.pixelColor.rgba(250, 200, 10, 255)
for y = 4, 7 do for x = 4, 7 do im:drawPixel(x, y, marker) end end
s:newCel(l1, 1, im)
app.activeLayer = l1
app.activeFrame = 1
app.command.NewFrame{ content="cellinked" }
app.command.NewFrame{ content="cellinked" }
s.selection:selectAll()
""")
        ensure_timeline_open(t)
        t.lua("""
local function sprite_pixel(lyr, f, sx, sy)
  local c = lyr:cel(f)
  if not c then return 0 end
  local lx, ly = sx - c.position.x, sy - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local s = app.activeSprite
local l1 = s.layers[1]
app.range:clear()
app.range.layers = { l1 }
app.range.frames = { 1, 2, 3 }
app.command.MoveMask{ target="content", direction="right", units="pixel", quantity=5, wrap=true }
local marker = app.pixelColor.rgba(250, 200, 10, 255)
assert(sprite_pixel(l1, 1, 4, 4) == 0, 'Linked MoveMask old origin not cleared')
assert(sprite_pixel(l1, 1, 9, 4) == marker and sprite_pixel(l1, 2, 9, 4) == marker, 'Linked MoveMask did not shift +5')
assert(sprite_pixel(l1, 1, 19, 4) == 0, 'Linked MoveMask triple-shifted (+15)!')
""")
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("""
local function sp(l,f,x,y) local c=l:cel(f); if not c then return 0 end; local lx,ly=x-c.position.x,y-c.position.y; if lx<0 or ly<0 or lx>=c.image.width or ly>=c.image.height then return 0 end; return c.image:getPixel(lx,ly) end
local m=app.pixelColor.rgba(250,200,10,255); assert(sp(app.activeSprite.layers[1],1,4,4)==m, 'Undo linked MoveMask failed')
""")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("""
local function sp(l,f,x,y) local c=l:cel(f); if not c then return 0 end; local lx,ly=x-c.position.x,y-c.position.y; if lx<0 or ly<0 or lx>=c.image.width or ly>=c.image.height then return 0 end; return c.image:getPixel(lx,ly) end
local m=app.pixelColor.rgba(250,200,10,255); assert(sp(app.activeSprite.layers[1],1,9,4)==m, 'Redo linked MoveMask failed')
""")

    add(2, "T2_linked_cels_no_double_move_no_leak", "main", t2_linked_cels_no_double_move)

    def t2_empty_cels_in_range(t):
        close_all_sprites(t)
        t.lua("""
local s = Sprite(48, 48, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{r=48, g=48, b=56, a=255})
s.layers[1].isEditable = false
local l1 = s:newLayer(); l1.name = "Sparse1"
local l2 = s:newLayer(); l2.name = "Sparse2"
s:newEmptyFrame(2)
s:newEmptyFrame(3)
local i1 = Image(8, 8, ColorMode.RGB); i1:clear(Color{r=240, g=30, b=30, a=255})
local i3 = Image(8, 8, ColorMode.RGB); i3:clear(Color{r=240, g=30, b=30, a=255})
local j1 = Image(8, 8, ColorMode.RGB); j1:clear(Color{r=30, g=220, b=40, a=255})
local j2 = Image(8, 8, ColorMode.RGB); j2:clear(Color{r=30, g=220, b=40, a=255})
s:newCel(l1, 1, i1, Point(8, 8))
s:newCel(l1, 3, i3, Point(8, 8))
s:newCel(l2, 1, j1, Point(8, 22))
s:newCel(l2, 2, j2, Point(8, 22))
app.activeLayer = l1
app.activeFrame = 1
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 1, 2, 3 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 40, 16
        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "mc_t2_empty_mid.png"))
            old_r = count_pixels(mid, (x, y, w, h), is_red)
            new_r = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)
        assert old_r < 20 and new_r > 700, f"Sparse move mid-drag failed ({old_r}->{new_r})"
        t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[2], s.layers[3]
assert(l1:cel(2) == nil and l2:cel(3) == nil, 'Empty cels unexpectedly materialized')
assert(l1:cel(1).position.x == 18 and l1:cel(1).position.y == 12, 'l1 f1 pos')
assert(l1:cel(3).position.x == 18 and l1:cel(3).position.y == 12, 'l1 f3 pos')
assert(l2:cel(1).position.x == 18 and l2:cel(1).position.y == 26, 'l2 f1 pos')
assert(l2:cel(2).position.x == 18 and l2:cel(2).position.y == 26, 'l2 f2 pos')
""")
        focus_timeline(t)
        t.key("x", mods="ctrl")
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(1) == nil and s.layers[2]:cel(2) == nil and s.layers[2]:cel(3) == nil
   and s.layers[3]:cel(1) == nil and s.layers[3]:cel(2) == nil and s.layers[3]:cel(3) == nil,
  'Sparse cut failed')
""")
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(1) ~= nil and s.layers[2]:cel(2) == nil and s.layers[2]:cel(3) ~= nil
   and s.layers[3]:cel(1) ~= nil and s.layers[3]:cel(2) ~= nil and s.layers[3]:cel(3) == nil,
  'Undo sparse cut failed')
""")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(1) == nil and s.layers[2]:cel(3) == nil
   and s.layers[3]:cel(1) == nil and s.layers[3]:cel(2) == nil, 'Redo sparse cut failed')
""")

        # Sparse empty cels under MoveMask(wrap=true) remain nil
        close_all_sprites(t)
        t.lua("""
local s = Sprite(32, 32, ColorMode.RGB)
local bg = s.layers[1]
local l1 = s:newLayer(); l1.name = "Sp1"
local l2 = s:newLayer(); l2.name = "Sp2"
s:deleteLayer(bg)
s:newEmptyFrame(2); s:newEmptyFrame(3)
local cA = app.pixelColor.rgba(200, 40, 200, 255)
local im1 = Image(32, 32, ColorMode.RGB)
for y = 2, 5 do for x = 2, 5 do im1:drawPixel(x, y, cA) end end
local im3 = Image(32, 32, ColorMode.RGB)
for y = 2, 5 do for x = 2, 5 do im3:drawPixel(x, y, cA) end end
local im2 = Image(32, 32, ColorMode.RGB)
for y = 10, 13 do for x = 10, 13 do im2:drawPixel(x, y, cA) end end
s:newCel(l1, 1, im1); s:newCel(l1, 3, im3); s:newCel(l2, 2, im2)
app.activeLayer = l1; app.activeFrame = 1
s.selection:selectAll()
""")
        ensure_timeline_open(t)
        t.lua("""
local function sprite_pixel(lyr, f, sx, sy)
  local c = lyr:cel(f)
  if not c then return 0 end
  local lx, ly = sx - c.position.x, sy - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
app.range:clear()
app.range.layers = { l1, l2 }
app.range.frames = { 1, 2, 3 }
app.command.MoveMask{ target="content", direction="down", units="pixel", quantity=3, wrap=true }
local cA = app.pixelColor.rgba(200, 40, 200, 255)
assert(l1:cel(2) == nil and l2:cel(1) == nil and l2:cel(3) == nil, 'Sparse MoveMask materialized empty cel')
assert(sprite_pixel(l1, 1, 2, 2) == 0 and sprite_pixel(l1, 1, 2, 5) == cA, 'Sparse l1 f1 not shifted +3')
assert(sprite_pixel(l1, 3, 2, 5) == cA and sprite_pixel(l2, 2, 10, 13) == cA, 'Sparse l1 f3 / l2 f2 not shifted +3')
""")
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("""
local function sp(l,f,x,y) local c=l:cel(f); if not c then return 0 end; local lx,ly=x-c.position.x,y-c.position.y; if lx<0 or ly<0 or lx>=c.image.width or ly>=c.image.height then return 0 end; return c.image:getPixel(lx,ly) end
local s=app.activeSprite; local cA=app.pixelColor.rgba(200,40,200,255); assert(s.layers[1]:cel(2)==nil and sp(s.layers[1],3,2,2)==cA, 'Undo sparse MoveMask failed')
""")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("""
local function sp(l,f,x,y) local c=l:cel(f); if not c then return 0 end; local lx,ly=x-c.position.x,y-c.position.y; if lx<0 or ly<0 or lx>=c.image.width or ly>=c.image.height then return 0 end; return c.image:getPixel(lx,ly) end
local s=app.activeSprite; local cA=app.pixelColor.rgba(200,40,200,255); assert(s.layers[1]:cel(2)==nil and sp(s.layers[2],2,10,13)==cA, 'Redo sparse MoveMask failed')
""")

    add(2, "T2_empty_cels_in_range", "main", t2_empty_cels_in_range)

    def t2_single_frame_no_range(t):
        close_all_sprites(t)
        t.lua(f"""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
s.layers[1].isEditable = false
for f = 2, 3 do s:newFrame(f) end
app.command.PlaceSmartObject{{ filename={json.dumps(fx["asym"])}, name="SingleSO", x=16, y=16, ui=false }}
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
app.range:clear()
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
app.range:clear()
local sm = app.activeLayer
local function csum(f)
  local s = 0
  for it in sm:cel(f).image:pixels() do s = (s + it() * (it.x + 1) + (it.y + 1)) % 2147483647 end
  return s
end
_G._t2_sig1, _G._t2_sig3 = csum(1), csum(3)
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        sc = acs["scale"]
        rx, ry = x + w // 2, y - 18 * sc
        t.move(rx, ry)
        t.call("mouse_down", x=rx, y=ry)
        try:
            t.move(x + w + 28, y + h // 2)
            t.sleep(140)
            mid = snap(t, os.path.join(tmp_dir, "mc_t2_single_mid.png"))
            tl_m = count_pixels(mid, (x, y, w // 2, h // 2), is_red)
            tr_m = count_pixels(mid, (x + w // 2, y, w // 2, h // 2), is_red)
        finally:
            t.call("mouse_up", x=x + w + 28, y=y + h // 2)
        t.sleep(80)
        assert tl_m < 20 and tr_m > 80, f"Single-frame Rotate mid-drag missing ({tl_m}->{tr_m})"
        t.lua("""
local sm = app.activeLayer
local function csum(f)
  local s = 0
  for it in sm:cel(f).image:pixels() do s = (s + it() * (it.x + 1) + (it.y + 1)) % 2147483647 end
  return s
end
local p1 = sm.properties("smart_object_frame_transforms")["0"]
local p2 = sm.properties("smart_object_frame_transforms")["1"]
local p3 = sm.properties("smart_object_frame_transforms")["2"]
assert(p1 == nil or math.abs(p1[5]) < 1e-3, 'f1 touched without range')
assert(p2 and math.abs(p2[5] - 90) < 10, 'f2 not rotated')
assert(p3 == nil or math.abs(p3[5]) < 1e-3, 'f3 touched without range')
assert(csum(1) == _G._t2_sig1 and csum(3) == _G._t2_sig3 and csum(2) ~= _G._t2_sig1, 'cel pixel checksum mismatch')
""")
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("""
local sm = app.activeLayer
local p2 = sm.properties("smart_object_frame_transforms")["1"]
assert(p2 == nil or math.abs(p2[5]) < 1e-3, 'Undo single-frame rotate failed')
""")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("""
local sm = app.activeLayer
local p2 = sm.properties("smart_object_frame_transforms")["1"]
assert(p2 and math.abs(p2[5] - 90) < 10, 'Redo single-frame rotate failed')
""")

    add(2, "T2_single_frame_no_range_preserves_neighbors", "main", t2_single_frame_no_range)

    def t2_mixed_normal_and_so_commands(t):
        close_all_sprites(t)
        t.lua(f"""
local s = Sprite(48, 48, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
s.layers[1].isEditable = false
s:newFrame(2)
local norm = s:newLayer(); norm.name = "Norm"
for f = 1, 2 do s:newCel(norm, f, Image(48, 48, ColorMode.RGB), Point(0, 0)) end
app.command.PlaceSmartObject{{ filename={json.dumps(fx["tag"])}, name="SO", x=16, y=16, ui=false }}
local sm = app.activeLayer
app.activeLayer = norm
app.activeFrame = 1
app.editor.zoom = 4
app.activeTool = "pencil"
app.fgColor = Color{{r=30, g=220, b=240, a=255}}
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 1, 2 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        t.drag(x + 20, y + 20, x + 60, y + 20, steps=6)
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local norm, sm = s.layers[2], s.layers[3]
local cyan = app.pixelColor.rgba(30, 220, 240, 255)
local function info(f)
  local n, sum = 0, 0
  for it in norm:cel(f).image:pixels() do
    local p = it()
    if app.pixelColor.rgbaA(p) > 0 then
      assert(p == cyan, 'wrong stroke color')
      n = n + 1
      sum = (sum + it.x * 131 + it.y * 977) % 2147483647
    end
  end
  return n, sum
end
local n1, s1 = info(1); local n2, s2 = info(2)
assert(n1 > 5 and n1 == n2 and s1 == s2, 'Normal cels cyan stroke parity mismatch')
assert(sm.isSmartObject, 'SO corrupted')
""")

        open_layer_properties(t)
        enter_widget_text(t, "sm_angle", "90")
        t.sleep(450)
        close_layer_properties(t)
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local sm = s.layers[3]
local p1 = sm.properties("smart_object_frame_transforms")["0"]
local p2 = sm.properties("smart_object_frame_transforms")["1"]
assert(p1 and math.abs(p1[5] - 90) < 1e-3 and p2 and math.abs(p2[5] - 90) < 1e-3,
  'LayerProperties mixed selection did not rotate SO frames')
""")

        focus_timeline(t)
        t.key("x", mods="ctrl")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(1) == nil and s.layers[2]:cel(2) == nil, 'Cut mixed selection did not clear normal cels')
assert(s.layers[3]:cel(1) == nil and s.layers[3]:cel(2) == nil, 'Cut mixed selection did not clear SO cels')
""")
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(1) ~= nil and s.layers[2]:cel(2) ~= nil
   and s.layers[3]:cel(1) ~= nil and s.layers[3]:cel(2) ~= nil, 'Undo mixed cut failed')
""")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(1) == nil and s.layers[2]:cel(2) == nil
   and s.layers[3]:cel(1) == nil and s.layers[3]:cel(2) == nil, 'Redo mixed cut failed')
""")

    add(2, "T2_mixed_normal_and_so_commands", "main", t2_mixed_normal_and_so_commands)

    # --- TIER 3 (>= 2 tests) ---

    def t3_mixed_move_then_rotate_undo2_redo2(t):
        close_all_sprites(t)
        t.lua(f"""
local s = Sprite(64, 64, ColorMode.RGB)
s.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
s.layers[1].isEditable = false
for f = 2, 3 do s:newFrame(f) end
local norm = s:newLayer(); norm.name = "Norm"
for f = 1, 3 do
  local im = Image(8, 8, ColorMode.RGB); im:clear(Color{{r=30, g=220, b=50, a=255}})
  s:newCel(norm, f, im, Point(10, 32))
end
app.command.PlaceSmartObject{{ filename={json.dumps(fx["asym"])}, name="SO_1", x=10, y=10, ui=false }}
app.command.PlaceSmartObject{{ filename={json.dumps(fx["asym"])}, name="SO_2", x=34, y=10, ui=false }}
app.activeLayer = s.layers[3]
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3], s.layers[4] }
app.range.frames = { 2, 3 }
""")
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        t.drag(x + w // 2, y + h // 2, x + w // 2 + 32, y + h // 2 + 16)  # +8, +4 sprite px at zoom=4
        t.sleep(80)
        t.lua("""
local s = app.activeSprite
local norm, so1, so2 = s.layers[2], s.layers[3], s.layers[4]
assert(norm:cel(1).position.x == 10 and norm:cel(1).position.y == 32, 'f1 moved')
for _, f in ipairs({2, 3}) do
  assert(norm:cel(f).position.x == 18 and norm:cel(f).position.y == 36, 'post-Move norm f'..f)
  assert(so1:cel(f).position.x == 18 and so1:cel(f).position.y == 14, 'post-Move SO_1 f'..f)
  assert(so2:cel(f).position.x == 42 and so2:cel(f).position.y == 14, 'post-Move SO_2 f'..f)
end
""")

        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[3], s.layers[4] }
app.range.frames = { 2, 3 }
""")
        acs2 = t.call("active_cel_screen")
        x2, y2, w2, h2 = acs2["bounds"]
        sc2 = acs2["scale"]
        t.drag(x2 + w2 // 2, y2 - 18 * sc2, x2 + w2 + 28, y2 + h2 // 2)
        t.sleep(80)

        # Ctrl+Z x2
        t.key("z", mods="ctrl"); t.sleep(60)
        t.key("z", mods="ctrl"); t.sleep(60)
        t.lua("""
local s = app.activeSprite
local norm, so1, so2 = s.layers[2], s.layers[3], s.layers[4]
for _, f in ipairs({2, 3}) do
  assert(norm:cel(f).position.x == 10 and norm:cel(f).position.y == 32, 'Undo x2 norm f'..f)
  assert(so1:cel(f).position.x == 10 and so1:cel(f).position.y == 10, 'Undo x2 SO_1 pos f'..f)
  assert(so2:cel(f).position.x == 34 and so2:cel(f).position.y == 10, 'Undo x2 SO_2 pos f'..f)
  local p1 = so1.properties("smart_object_frame_transforms")[tostring(f-1)]
  local p2 = so2.properties("smart_object_frame_transforms")[tostring(f-1)]
  assert((p1 == nil or math.abs(p1[5]) < 1e-3) and (p2 == nil or math.abs(p2[5]) < 1e-3), 'Undo x2 angle f'..f)
end
""")
        # Ctrl+Y x2
        t.key("y", mods="ctrl"); t.sleep(60)
        t.key("y", mods="ctrl"); t.sleep(60)
        t.lua("""
local s = app.activeSprite
local norm, so1, so2 = s.layers[2], s.layers[3], s.layers[4]
for _, f in ipairs({2, 3}) do
  assert(norm:cel(f).position.x == 18 and norm:cel(f).position.y == 36, 'Redo x2 norm f'..f)
  local p1 = so1.properties("smart_object_frame_transforms")[tostring(f-1)]
  local p2 = so2.properties("smart_object_frame_transforms")[tostring(f-1)]
  assert(p1 and p1[1] == 18 and p1[2] == 14 and math.abs(p1[5] - 90) < 10, 'Redo x2 SO_1 f'..f)
  assert(p2 and p2[1] == 42 and p2[2] == 14 and math.abs(p2[5] - 90) < 10, 'Redo x2 SO_2 f'..f)
end
""")

    add(3, "T3_mixed_move_then_so_rotate_undo2_redo2", "main", t3_mixed_move_then_rotate_undo2_redo2)

    def t3_layer_props_tag_rotate_save_reload(t):
        activate_file(t, "t3_mc_host")
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[2]
app.activeFrame = 2
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 2, 3 }
""")
        open_layer_properties(t)
        enter_widget_text(t, "sm_angle", "90")
        t.sleep(350)
        click_widget_safe(t, find_widget_by_id(t, "sm_flip_h"))
        t.sleep(350)
        enter_widget_text(t, "sm_states", "1=Idle;2=Attack")
        click_widget_safe(t, find_widget_by_id(t, "sm_states_apply"))
        t.sleep(350)
        close_layer_properties(t)
        t.sleep(100)
        t.lua("""
app.command.Rotate{ target='mask', angle=90, ui=false }
local s = app.activeSprite
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
local green = app.pixelColor.rgba(30, 210, 60, 255)
local red = app.pixelColor.rgba(240, 30, 30, 255)
local function countCol(im, col)
  local n = 0
  for it in im:pixels() do if it() == col then n = n + 1 end end
  return n
end
for _, idx in ipairs({2, 3}) do
  local sm = s.layers[idx]
  assert(sm.smartObjectAnimationStates == "1=Idle;2=Attack", 'T3 states missing on '..sm.name)
  local p1 = sm.properties("smart_object_frame_transforms")["0"]
  assert(p1 == nil or math.abs(p1[5]) < 1e-3, 'T3 f1 modified on '..sm.name)
  assert(countCol(sm:cel(1).image, green) > 30 and countCol(sm:cel(2).image, red) > 30,
    'T3 tag state pixels missing on '..sm.name)
  for _, fk in ipairs({"1", "2"}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    -- LayerProperties sets angle=90, flipH=true; Rotate(+90) adds +90 => 180
    assert(pf and bval(pf[6]) and math.abs(pf[5] - 180) < 1e-3,
      'T3 exact transform (angle=180, flipH=true) missing '..sm.name..' f'..fk..' got='..tostring(pf and pf[5]))
  end
end
""")
        t.sleep(100)
        t.key("s", mods="ctrl")
        t.sleep(250)

    add(3, "T3_layer_props_tag_states_rotate_cmd_save_reload", "file:t3_mc_host", t3_layer_props_tag_rotate_save_reload)

    # --- TIER 4 (>= 2 tests) ---

    def t4_walk_cycle_repositioning(t):
        activate_file(t, "t4_walk_host")
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[3]
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[1], s.layers[2], s.layers[3], s.layers[4] }
app.range.frames = { 2, 3, 4 }
""")
        acs = t.call("active_cel_screen")  # Body at (13, 20), 8x12
        x, y, w, h = acs["bounds"]
        dx, dy = 40, 16  # +10, +4 sprite px at zoom=4
        shd_x, shd_y, shd_w, shd_h = x - 1 * 4, y + 14 * 4, 10 * 4, 4 * 4
        wpn_x, wpn_y, wpn_w, wpn_h = x + 11 * 4, y - 6 * 4, 16 * 4, 16 * 4
        cx, cy = x + w // 2, y + h // 2
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "mc_t4_walk_mid.png"))
            bd_old = count_pixels(mid, (x, y, w, h), is_green)
            bd_new = count_pixels(mid, (x + dx, y + dy, w, h), is_green)
            sh_old = count_pixels(mid, (shd_x, shd_y, shd_w, shd_h), is_yellow)
            sh_new = count_pixels(mid, (shd_x + dx, shd_y + dy, shd_w, shd_h), is_yellow)
            wp_old = count_pixels(mid, (wpn_x, wpn_y, wpn_w // 2, wpn_h // 2), is_red)
            wp_new = count_pixels(mid, (wpn_x + dx, wpn_y + dy, wpn_w // 2, wpn_h // 2), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)
        assert bd_old < 20 and bd_new > 300, f"Walk Body mid-drag failed ({bd_old}->{bd_new})"
        assert sh_old < 10 and sh_new > 100, f"Walk Shadow mid-drag failed ({sh_old}->{sh_new})"
        assert wp_old < 10 and wp_new > 80, f"Walk Weapon SO mid-drag failed ({wp_old}->{wp_new})"

        t.lua("""
local s = app.activeSprite
local bg, shd, body, wpn = s.layers[1], s.layers[2], s.layers[3], s.layers[4]
assert(bg:cel(1).position.x == 0 and bg:cel(1).position.y == 0, 'Locked BG moved!')
assert(body:cel(1).position.x == 13 and body:cel(1).position.y == 20, 'Body f1 moved')
assert(shd:cel(1).position.x == 12 and shd:cel(1).position.y == 34, 'Shadow f1 moved')
assert(wpn:cel(1).position.x == 24 and wpn:cel(1).position.y == 14, 'Weapon f1 moved')
local ft = wpn.properties("smart_object_frame_transforms")
for f = 2, 4 do
  assert(body:cel(f).position.x == 23 and body:cel(f).position.y == 24, 'Walk Body f'..f)
  assert(shd:cel(f).position.x == 22 and shd:cel(f).position.y == 38, 'Walk Shadow f'..f)
  assert(wpn:cel(f).position.x == 34 and wpn:cel(f).position.y == 18, 'Walk Weapon f'..f)
  local wf = ft[tostring(f - 1)]
  assert(wf and wf[1] == 34 and wf[2] == 18, 'Walk Weapon UserData pos f'..f)
end
""")

        # Now select Weapon SO across frames 2..4 and Rotate + Scale
        t.lua("""
local s = app.activeSprite
local wpn = s.layers[4]
app.activeLayer = wpn
app.activeFrame = 2
app.range:clear()
app.range.layers = { wpn }
app.range.frames = { 2, 3, 4 }
""")
        acs_w = t.call("active_cel_screen")
        wx, wy, ww, wh = acs_w["bounds"]
        wsc = acs_w["scale"]
        t.drag(wx + ww // 2, wy - 18 * wsc, wx + ww + 28, wy + wh // 2)
        t.sleep(80)

        acs_w2 = t.call("active_cel_screen")
        wx2, wy2, ww2, wh2 = acs_w2["bounds"]
        t.drag(wx2 + ww2, wy2 + wh2, wx2 + ww2 + 24, wy2 + wh2 + 24)
        t.sleep(80)
        t.lua("""
local wpn = app.activeSprite.layers[4]
for _, fk in ipairs({"1", "2", "3"}) do
  local wf = wpn.properties("smart_object_frame_transforms")[fk]
  assert(wf and wf[1] == 34 and wf[2] == 18
     and math.abs(wf[5] - 90) < 15 and wf[3] > 1.2 and wf[4] > 1.2,
    'Weapon f'..fk..' multi-frame transform missing')
end
""")
        # Undo Scale -> verify scale reverts while keeping Rotate and Move; Redo Scale before Ctrl+S
        t.key("z", mods="ctrl"); t.sleep(80)
        t.lua("""
local wpn = app.activeSprite.layers[4]
for _, fk in ipairs({"1", "2", "3"}) do
  local wf = wpn.properties("smart_object_frame_transforms")[fk]
  assert(wf and wf[1] == 34 and wf[2] == 18
     and math.abs(wf[5] - 90) < 15 and math.abs(wf[3] - 1.0) < 0.05 and math.abs(wf[4] - 1.0) < 0.05,
    'Undo Weapon scale failed on f'..fk)
end
""")
        t.key("y", mods="ctrl"); t.sleep(80)
        t.lua("""
local wpn = app.activeSprite.layers[4]
for _, fk in ipairs({"1", "2", "3"}) do
  local wf = wpn.properties("smart_object_frame_transforms")[fk]
  assert(wf and wf[1] == 34 and wf[2] == 18
     and math.abs(wf[5] - 90) < 15 and wf[3] > 1.2 and wf[4] > 1.2,
    'Redo Weapon scale failed on f'..fk)
end
""")
        t.key("s", mods="ctrl")
        t.sleep(250)

    add(4, "T4_walk_cycle_repositioning_and_transform", "file:t4_walk_host", t4_walk_cycle_repositioning)

    def t4_batch_frame_polish(t):
        activate_file(t, "t4_polish_host")
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[2]
app.activeFrame = 2
app.editor.zoom = 4
""")
        ensure_preview_open(t, False)
        ensure_timeline_open(t)
        # Step 1: LayerProperties on PropSO_1 & PropSO_2 across frames 2..3
        t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 2, 3 }
""")
        open_layer_properties(t)
        enter_widget_text(t, "sm_angle", "45")
        t.sleep(350)
        click_widget_safe(t, find_widget_by_id(t, "sm_flip_h"))
        t.sleep(350)
        enter_widget_text(t, "sm_states", "1=Idle;2=Attack")
        click_widget_safe(t, find_widget_by_id(t, "sm_states_apply"))
        t.sleep(350)
        close_layer_properties(t)
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
for _, idx in ipairs({2, 3}) do
  local sm = s.layers[idx]
  assert(sm.smartObjectAnimationStates == "1=Idle;2=Attack", sm.name..' animation states failed')
  local p1 = sm.properties("smart_object_frame_transforms")["0"]
  assert(p1 == nil or (math.abs(p1[5]) < 1e-3 and not bval(p1[6])), sm.name..' f1 modified')
  for _, fk in ipairs({"1", "2"}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    assert(pf and math.abs(pf[5] - 45) < 1e-3 and bval(pf[6]),
      sm.name..' f'..fk..' expected angle=45, flipH=true')
  end
end
""")

        # Step 2: Timeline Ctrl+X on ObsoleteProp across frames 2..3
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[4]
app.activeFrame = 2
app.range:clear()
app.range.layers = { s.layers[4] }
app.range.frames = { 2, 3 }
""")
        focus_timeline(t)
        t.key("x", mods="ctrl")
        t.sleep(120)
        t.lua("""
local obs = app.activeSprite.layers[4]
assert(obs:cel(1) ~= nil and obs:cel(2) == nil and obs:cel(3) == nil, 'Timeline Cut failed on ObsoleteProp')
""")

        # Step 3: Shading pass (Pencil + Fill + MoveMask wrap=true) across frames 2..3
        t.lua("""
local s = app.activeSprite
local shd = s.layers[5]
app.activeLayer = shd
app.activeFrame = 2
app.activeTool = "pencil"
app.fgColor = Color{r=255, g=240, b=30, a=255}
app.range:clear()
app.range.layers = { shd }
app.range.frames = { 2, 3 }
""")
        acs_s = t.call("active_cel_screen")
        sx, sy, sw, sh = acs_s["bounds"]
        t.drag(sx + 24, sy + 24, sx + 72, sy + 24, steps=6)
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
app.fgColor = Color{r=40, g=140, b=255, a=255}
s.selection:select(Rectangle(10, 10, 6, 6))
app.command.Fill()
s.selection:selectAll()
app.command.MoveMask{ target="content", direction="right", units="pixel", quantity=4, wrap=true }
s.selection:deselect()
local shd = s.layers[5]
local blue = app.pixelColor.rgba(40, 140, 255, 255)
local yellow = app.pixelColor.rgba(255, 240, 30, 255)
assert(shd:cel(1).image:isEmpty(), 'Shading f1 modified unexpectedly')
for _, f in ipairs({2, 3}) do
  local nBlue, nYellow = 0, 0
  for it in shd:cel(f).image:pixels() do
    local p = it()
    if p == blue then nBlue = nBlue + 1 end
    if p == yellow then nYellow = nYellow + 1 end
  end
  assert(nBlue == 36, 'Batch polish Shading f'..f..' missing fill: '..nBlue)
  assert(nYellow >= 8, 'Batch polish Shading f'..f..' missing yellow pencil stroke: '..nYellow)
end
""")
        t.sleep(100)
        t.key("s", mods="ctrl")
        t.sleep(250)

    add(4, "T4_batch_frame_polish_pipeline", "file:t4_polish_host", t4_batch_frame_polish)

    return tests


def verify_saved_files(exe, fx, ran_names, workdir):
    checks = []
    if "T1_multicel_move_so_frames" in ran_names:
        checks.append(f"""
local s = Sprite{{ fromFile = {json.dumps(fx["t1_so_move"])} }}
local sm = s.layers[2]
local ft = sm.properties("smart_object_frame_transforms")
assert(sm:cel(1).position.x == 12 and sm:cel(1).position.y == 12, 'T1_so_move f1 changed on disk')
assert(ft["0"] == nil or (ft["0"][1] == 12 and ft["0"][2] == 12), 'T1_so_move f1 UserData changed')
assert(sm:cel(2).position.x == 28 and sm:cel(2).position.y == 20, 'T1_so_move f2 not persisted')
assert(sm:cel(3).position.x == 28 and sm:cel(3).position.y == 20, 'T1_so_move f3 not persisted')
assert(ft["1"] and ft["1"][1] == 28 and ft["1"][2] == 20, 'T1_so_move f2 UserData not persisted')
assert(ft["2"] and ft["2"][1] == 28 and ft["2"][2] == 20, 'T1_so_move f3 UserData not persisted')
assert(sm:cel(4).position.x == 12 and sm:cel(4).position.y == 12, 'T1_so_move f4 changed on disk')
s:close()
""")
    if "T1_multicel_move_mixed_normal_and_so" in ran_names:
        checks.append(f"""
local s = Sprite{{ fromFile = {json.dumps(fx["t1_mixed_move"])} }}
local body, head = s.layers[2], s.layers[3]
local ft = head.properties("smart_object_frame_transforms")
assert(body:cel(1).position.x == 8 and body:cel(1).position.y == 28
   and head:cel(1).position.x == 8 and head:cel(1).position.y == 12, 'T1_mixed f1 changed')
assert(body:cel(2).position.x == 24 and body:cel(2).position.y == 34
   and head:cel(2).position.x == 24 and head:cel(2).position.y == 18, 'T1_mixed f2 not persisted')
assert(body:cel(3).position.x == 24 and body:cel(3).position.y == 34
   and head:cel(3).position.x == 24 and head:cel(3).position.y == 18, 'T1_mixed f3 not persisted')
assert(ft["1"] and ft["1"][1] == 24 and ft["1"][2] == 18, 'T1_mixed head f2 UserData lost')
assert(ft["2"] and ft["2"][1] == 24 and ft["2"][2] == 18, 'T1_mixed head f3 UserData lost')
s:close()
""")
    if "T3_layer_props_tag_states_rotate_cmd_save_reload" in ran_names:
        checks.append(f"""
local s = Sprite{{ fromFile = {json.dumps(fx["t3_mc_host"])} }}
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
for _, idx in ipairs({{2, 3}}) do
  local sm = s.layers[idx]
  assert(sm.smartObjectAnimationStates == "1=Idle;2=Attack", 'T3 states not persisted on '..sm.name)
  local p1 = sm.properties("smart_object_frame_transforms")["0"]
  assert(p1 == nil or math.abs(p1[5]) < 1e-3, 'T3 f1 modified on '..sm.name)
  for _, fk in ipairs({{"1", "2"}}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    assert(pf and bval(pf[6]) and math.abs(pf[5] - 180) < 1e-3,
      'T3 exact transform (angle=180, flipH=true) not persisted '..sm.name..' f'..fk)
  end
end
s:close()
""")
    if "T4_walk_cycle_repositioning_and_transform" in ran_names:
        checks.append(f"""
local s = Sprite{{ fromFile = {json.dumps(fx["t4_walk_host"])} }}
local bg, shd, body, wpn = s.layers[1], s.layers[2], s.layers[3], s.layers[4]
assert(bg:cel(1).position.x == 0 and bg:cel(1).position.y == 0, 'T4 BG moved')
assert(body:cel(1).position.x == 13 and body:cel(1).position.y == 20, 'T4 Body f1 moved')
assert(shd:cel(1).position.x == 12 and shd:cel(1).position.y == 34, 'T4 Shadow f1 moved')
assert(wpn:cel(1).position.x == 24 and wpn:cel(1).position.y == 14, 'T4 Weapon f1 moved')
for f = 2, 4 do
  assert(body:cel(f).position.x == 23 and body:cel(f).position.y == 24, 'T4 Body f'..f..' not persisted')
  assert(shd:cel(f).position.x == 22 and shd:cel(f).position.y == 38, 'T4 Shadow f'..f..' not persisted')
end
local w1 = wpn.properties("smart_object_frame_transforms")["0"]
assert(w1 == nil or (w1[1] == 24 and w1[2] == 14 and math.abs(w1[5]) < 1e-3), 'T4 Weapon f1 rotated')
for _, fk in ipairs({{"1", "2", "3"}}) do
  local wf = wpn.properties("smart_object_frame_transforms")[fk]
  assert(wf and wf[1] == 34 and wf[2] == 18
     and math.abs(wf[5] - 90) < 15 and wf[3] > 1.2 and wf[4] > 1.2,
    'T4 Weapon f'..fk..' transform/pos lost')
end
s:close()
""")
    if "T4_batch_frame_polish_pipeline" in ran_names:
        checks.append(f"""
local s = Sprite{{ fromFile = {json.dumps(fx["t4_polish_host"])} }}
local function bval(v) return (v == true) or (type(v) == "number" and v ~= 0) end
local so1, so2, obs, shd = s.layers[2], s.layers[3], s.layers[4], s.layers[5]
assert(so1.smartObjectAnimationStates == "1=Idle;2=Attack" and so2.smartObjectAnimationStates == "1=Idle;2=Attack", 'T4_polish states lost')
for _, sm in ipairs({{so1, so2}}) do
  local p1 = sm.properties("smart_object_frame_transforms")["0"]
  assert(p1 == nil or (math.abs(p1[5]) < 1e-3 and not bval(p1[6])), 'T4_polish '..sm.name..' f1 modified')
  for _, fk in ipairs({{"1", "2"}}) do
    local pf = sm.properties("smart_object_frame_transforms")[fk]
    assert(pf and math.abs(pf[5] - 45) < 1e-3 and bval(pf[6]),
      'T4_polish '..sm.name..' f'..fk..' angle=45/flipH lost')
  end
end
assert(obs:cel(1) ~= nil and obs:cel(2) == nil and obs:cel(3) == nil, 'T4_polish cut not persisted')
for _, f in ipairs({{2, 3}}) do
  local img = shd:cel(f).image
  local blue = app.pixelColor.rgba(40, 140, 255, 255)
  local yellow = app.pixelColor.rgba(255, 240, 30, 255)
  local nBlue, nYellow = 0, 0
  for it in img:pixels() do
    local p = it()
    if p == blue then nBlue = nBlue + 1 end
    if p == yellow then nYellow = nYellow + 1 end
  end
  assert(nBlue == 36, 'T4_polish shading f'..f..' fill lost: '..nBlue)
  assert(nYellow >= 8, 'T4_polish shading f'..f..' yellow pencil lost: '..nYellow)
  -- Shifted right +4 from x=10..15 to x=14..19 (bounds-safe lookup for trimmed cels)
  local function sp(sx, sy)
    local c = shd:cel(f)
    if not c then return 0 end
    local lx, ly = sx - c.position.x, sy - c.position.y
    if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
    return c.image:getPixel(lx, ly)
  end
  assert(sp(10, 10) == 0, 'T4_polish shading f'..f..' old origin not cleared')
  assert(sp(14, 10) == blue and sp(19, 15) == blue, 'T4_polish shading f'..f..' shift lost')
end
assert(shd:cel(1).image:isEmpty(), 'T4_polish shading f1 modified')
s:close()
""")
    if not checks:
        return
    p = os.path.join(workdir, "verify_mc_saved.lua")
    with open(p, "w", encoding="utf-8") as f:
        f.write("\n".join(checks))
    subprocess.run([exe, "-b", "--script", p], check=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", default=None)
    parser.add_argument("--tier", default=os.environ.get("ASEPRITE_E2E_TIER", "all"))
    parser.add_argument("--filter", default=os.environ.get("ASEPRITE_E2E_FILTER", ""))
    parser.add_argument("--timeout", type=int, default=90)
    args = parser.parse_args()

    exe = resolve_aseprite_exe(args.exe)
    tmp_dir = tempfile.mkdtemp(prefix="ase_mc_e2e_")
    ui_workdir = os.path.join(tmp_dir, "ui_work")
    os.makedirs(ui_workdir, exist_ok=True)
    passed, failed, skipped = 0, 0, 0
    ran_files_tests = set()

    try:
        fx = make_fixtures(exe, tmp_dir)
        all_tests = build_tests(fx, tmp_dir)
        selected = []
        for tier, name, sess, fn in all_tests:
            if args.tier not in ("", "all") and str(tier) != str(args.tier):
                skipped += 1
                continue
            if args.filter and args.filter not in name:
                skipped += 1
                continue
            selected.append((tier, name, sess, fn))

        main_tests = [x for x in selected if x[2] == "main"]
        file_tests = [x for x in selected if x[2].startswith("file:")]

        def run_batch(batch, files_arg=()):
            nonlocal passed, failed
            if not batch:
                return
            with UiTest(files=files_arg, exe=exe, workdir=ui_workdir, keep=True, timeout=args.timeout) as t:
                for tier, name, sess, fn in batch:
                    try:
                        fn(t)
                        passed += 1
                        if sess.startswith("file:"):
                            ran_files_tests.add(name)
                        print(f"[PASS] [Tier {tier}] {name}", flush=True)
                    except Exception as exc:
                        failed += 1
                        print(f"[FAIL] [Tier {tier}] {name}: {exc}", flush=True)

        run_batch(main_tests)
        for item in file_tests:
            file_key = item[2].split(":", 1)[1]
            run_batch([item], files_arg=[fx[file_key]])
        if ran_files_tests:
            try:
                verify_saved_files(exe, fx, ran_files_tests, tmp_dir)
            except Exception as exc:
                failed += 1
                print(f"[FAIL] [Verify] batch_reload_check: {exc}", flush=True)
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)

    if passed + failed == 0:
        failed += 1
        print(f"[FAIL] [Harness] no_tests_matched: 0 tests matched (tier={args.tier}, filter={args.filter or '*'})", flush=True)

    print(f"\nTOTAL: {passed} Passed, {failed} Failed (Skipped {skipped})")
    return 1 if failed > 0 else 0


if __name__ == "__main__":
    sys.exit(main())
