"""Tier 5 White-Box Adversarial Regression UI Test Suite (Xvfb UiTest).

Run standalone:
    xvfb-run -a python3 tests/ui/smart_multicel_tier5_test.py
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


def snap(t, path):
    t.screenshot(path)
    return ScreenImage(path)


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
    if w is not None and w.get("enabled", True):
        click_widget_safe(t, w)
        t.sleep(40)
        t.key("esc")
    else:
        win = find_window(t, cls_substr="LayerPropertiesWindow")
        if win is not None:
            rx, ry, rw, _ = win["rect"]
            t.click(rx + rw - 8, ry + 6)
    t.wait_for(lambda: find_window(t, cls_substr="LayerPropertiesWindow") is None, timeout=5.0)


def close_all_sprites(t):
    t.lua("""
while app.activeSprite do
  app.activeSprite:close()
end
""")


def make_fixtures(exe, workdir):
    lua_path = os.path.join(workdir, "make_t5_fixtures.lua")
    src_missing = os.path.join(workdir, "t5_missing_src.aseprite").replace("\\", "/")
    host_missing = os.path.join(workdir, "t5_missing_host.aseprite").replace("\\", "/")
    src_asym = os.path.join(workdir, "t5_asym_12x12.aseprite").replace("\\", "/")

    with open(lua_path, "w", encoding="utf-8") as f:
        f.write(f"""
do
  local s = Sprite(8, 8, ColorMode.RGB)
  local im = s.layers[1]:cel(1).image
  im:clear(Color{{r=240, g=30, b=30, a=255}})
  for y = 0, 2 do
    for x = 0, 2 do im:drawPixel(x, y, Color{{r=255, g=240, b=30, a=255}}) end
  end
  s:saveAs({json.dumps(src_missing)})
  s:close()
end

do
  local s = Sprite(12, 12, ColorMode.RGB)
  local im = s.layers[1]:cel(1).image
  im:clear(Color{{r=20, g=200, b=60, a=255}})
  for y = 0, 3 do
    for x = 0, 3 do im:drawPixel(x, y, Color{{r=245, g=25, b=25, a=255}}) end
  end
  s:saveAs({json.dumps(src_asym)})
  s:close()
end

do
  local h = Sprite(64, 64, ColorMode.RGB)
  h:newEmptyFrame(2)
  app.command.PlaceSmartObject{{ filename = {json.dumps(src_missing)}, x = 8, y = 8, ui = false }}
  local so = app.activeLayer
  so:setTransform(8, 8, 1.5, 1.5, 45.0, true, false, 0.5, 0.5)
  h:saveAs({json.dumps(host_missing)})
  h:close()
end
""")
    subprocess.run([exe, "-b", "--script", lua_path], check=True)
    # Delete src_missing on disk so reopened host_missing has Missing source!
    os.remove(src_missing)
    return {"host_missing": host_missing, "src_asym": src_asym}


def run_suite(exe, timeout, name_filter):
    workdir = tempfile.mkdtemp(prefix="ase_tier5_ui_")
    passed, failed, skipped = 0, 0, 0
    failures = []

    try:
        fixtures = make_fixtures(exe, workdir)
        tests = []

        def add(name, fn, open_missing=False):
            tests.append((name, fn, open_missing))

        # 1. Missing/deleted source file: Move (MovingSmartObjectState & MovingCelState) + Rotate/Scale guard
        def t5_missing_source_move_and_rotate_guard(t):
            ensure_preview_open(t, False)
            t.lua("""
local s = app.activeSprite
local so = s.layers[2]
assert(so.linkStatus == "Missing", "expected Missing linkStatus, got " .. tostring(so.linkStatus))
app.activeLayer = so
app.activeFrame = 1
app.editor.zoom = 4
app.activeTool = "move"
app.command.Timeline{ open=false }
""")
            t.sleep(80)
            acs = t.call("active_cel_screen")
            bx, by, bw, bh = acs["bounds"]
            sc = acs["scale"]
            init_pos = t.lua("local c=app.activeLayer:cel(1); print(c.position.x..','..c.position.y..','..c.image.width..','..c.image.height)").strip()
            ix, iy, iw, ih = [int(v) for v in init_pos.split(",")]

            # 1a-0. Esc cancel mid-drag on missing-source MovingSmartObjectState Move
            cx, cy = bx + bw // 2, by + bh // 2
            t.move(cx, cy)
            t.call("mouse_down", x=cx, y=cy)
            try:
                t.move(cx + 32, cy + 24)
                t.sleep(60)
                t.key("esc")
            finally:
                t.call("mouse_up", x=cx + 32, y=cy + 24)
            t.sleep(80)
            after_esc = t.lua("local c=app.activeLayer:cel(1); print(c.position.x..','..c.position.y)").strip()
            assert after_esc == f"{ix},{iy}", f"missing-source Move Esc failed: got {after_esc}, expected {ix},{iy}"

            # 1a. MovingSmartObjectState Move (single-frame, range disabled) + Ctrl+Z / Ctrl+Y
            t.move(cx, cy)
            t.call("mouse_down", x=cx, y=cy)
            try:
                t.move(cx + 48, cy + 32)
                t.sleep(150)
                mid_img = snap(t, os.path.join(workdir, "missing_move_mid.png"))
                new_rect = [bx + 48, by + 32, bw, bh]
                old_mid = count_pixels(mid_img, [bx, by, 32, 32], is_red)
                new_mid = count_pixels(mid_img, new_rect, is_red)
            finally:
                t.call("mouse_up", x=cx + 48, y=cy + 32)
            t.sleep(80)
            assert new_mid > 10, f"missing-source Move mid-drag preview absent (new_mid={new_mid}, old_mid={old_mid})"

            after_move = t.lua("""
local so = app.activeLayer
local c = so:cel(1)
local tr = so.properties("smart_object_frame_transforms")["0"]
print(c.position.x..','..c.position.y..','..c.image.width..','..c.image.height..','..math.floor(tr[1])..','..math.floor(tr[2]))
""").strip()
            ax, ay, aw, ah, ux, uy = [int(v) for v in after_move.split(",")]
            assert (ax, ay) == (ix + 12, iy + 8), f"missing-source Move snapped back: got ({ax},{ay}) expected ({ix+12},{iy+8})"
            assert (aw, ah) == (iw, ih), "missing-source Move altered image dimensions"
            assert (ux, uy) == (20, 16), f"userData pos mismatch: ({ux},{uy})"

            t.key("z", mods="ctrl")
            t.sleep(80)
            after_undo = t.lua("local c=app.activeLayer:cel(1); print(c.position.x..','..c.position.y)").strip()
            assert after_undo == f"{ix},{iy}", f"missing-source Move Ctrl+Z failed: {after_undo}"
            t.key("y", mods="ctrl")
            t.sleep(80)
            after_redo = t.lua("local c=app.activeLayer:cel(1); print(c.position.x..','..c.position.y)").strip()
            assert after_redo == f"{ax},{ay}", f"missing-source Move Ctrl+Y failed: {after_redo}"

            # 1b. Rotate handle on missing-source SO must NOT double-transform or mutate userData angle
            acs2 = t.call("active_cel_screen")
            bx2, by2, bw2, bh2 = acs2["bounds"]
            rx, ry = bx2 + bw2 // 2, by2 - 18 * sc
            t.drag(rx, ry, bx2 + bw2 + 24, by2 + bh2 // 2, steps=6)
            t.sleep(80)
            rot_res = t.lua("""
local so = app.activeLayer
local c = so:cel(1)
local tr = so.properties("smart_object_frame_transforms")["0"]
print(c.image.width..','..c.image.height..','..string.format("%.2f", tr[5]))
""").strip()
            rw2, rh2, ang_s = rot_res.split(",")
            assert (int(rw2), int(rh2)) == (iw, ih), f"Rotate double-transformed missing-source cel: {rw2}x{rh2}"
            assert abs(float(ang_s) - 45.0) < 1e-3, f"Rotate mutated missing-source userData angle: {ang_s}"

            # 1c. Scale handle on missing-source SO must NOT double-transform or mutate userData scale
            sx, sy = bx2 + bw2, by2 + bh2
            t.drag(sx, sy, sx + 24, sy + 24, steps=6)
            t.sleep(80)
            sc_res = t.lua("""
local so = app.activeLayer
local c = so:cel(1)
local tr = so.properties("smart_object_frame_transforms")["0"]
print(c.image.width..','..c.image.height..','..string.format("%.2f", tr[3])..','..string.format("%.2f", tr[4]))
""").strip()
            sw2, sh2, sx_s, sy_s = sc_res.split(",")
            assert (int(sw2), int(sh2)) == (iw, ih), f"Scale double-transformed missing-source cel: {sw2}x{sh2}"
            assert abs(float(sx_s) - 1.5) < 1e-3 and abs(float(sy_s) - 1.5) < 1e-3, f"Scale mutated userData: {sx_s},{sy_s}"

            # 1d. MovingCelState multi-frame Move on missing-source SO
            ensure_timeline_open(t)
            t.lua("""
local s = app.activeSprite
local so = s.layers[2]
app.range:clear()
app.range.layers = { so }
app.range.frames = { 1, 2 }
""")
            acs3 = t.call("active_cel_screen")
            cx3 = acs3["bounds"][0] + acs3["bounds"][2] // 2
            cy3 = acs3["bounds"][1] + acs3["bounds"][3] // 2
            t.drag(cx3, cy3, cx3 + 16, cy3 + 12, steps=6)
            t.sleep(80)
            mc_res = t.lua("""
local so = app.activeLayer
local c1 = so:cel(1); local c2 = so:cel(2)
print(c1.position.x..','..c1.position.y..','..c2.position.x..','..c2.position.y)
""").strip()
            c1x, c1y, c2x, c2y = [int(v) for v in mc_res.split(",")]
            assert (c1x, c1y) == (ax + 4, ay + 3), f"MovingCelState missing-source f1 snapped back: {(c1x, c1y)}"
            assert (c2x, c2y) == (ix + 4, iy + 3), f"MovingCelState missing-source f2 snapped back: {(c2x, c2y)}"

        add("T5_missing_source_move_and_rotate_scale_guard", t5_missing_source_move_and_rotate_guard, open_missing=True)

        # 2. Fast Esc/Ctrl+Z (<15ms mid-50ms m_renderTimer) + Ctrl+Shift+Wheel frame-switch guard
        def t5_esc_mid_timer_and_wheel_frame_guard(t):
            close_all_sprites(t)
            t.lua(f"""
local h = Sprite(48, 48, ColorMode.RGB)
h:newEmptyFrame(2)
app.command.PlaceSmartObject{{ filename = {json.dumps(fixtures['src_asym'])}, x = 16, y = 16, ui = false }}
app.activeFrame = 1
app.editor.zoom = 4
app.activeTool = "move"
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)
            t.lua("app.command.Timeline{ open=false }")
            t.sleep(60)

            acs = t.call("active_cel_screen")
            bx, by, bw, bh = acs["bounds"]
            sc = acs["scale"]

            # 2a. Rotate handle: Ctrl+Shift+Wheel mid-drag MUST NOT change frame, then Esc cancels within 10ms
            rx, ry = bx + bw // 2, by - 18 * sc
            t.call("mouse_down", x=rx, y=ry)
            t.call("mouse_move", x=bx + bw + 24, y=by + bh // 2)
            t.wheel(bx + bw + 24, by + bh // 2, dy=1, mods="ctrl+shift")
            fr_mid = int(t.lua("print(app.activeFrame.frameNumber)").strip())
            assert fr_mid == 1, f"MovingSmartObjectState allowed frame switch mid-drag: frame={fr_mid}"
            t.sleep(10)
            t.key("esc")
            t.sleep(80)
            ang_after = float(t.lua("print(app.activeLayer.angle)").strip())
            assert abs(ang_after) < 1e-6, f"Esc mid-timer failed to cancel Rotate: angle={ang_after}"

            # 2b. Scale handle: Ctrl+Z within 10ms mid-50ms m_renderTimer cancels cleanly
            sx, sy = bx + bw, by + bh
            t.call("mouse_down", x=sx, y=sy)
            t.call("mouse_move", x=sx + 24, y=sy + 24)
            t.sleep(10)
            t.key("z", mods="ctrl")
            t.sleep(80)
            sc_after = t.lua("print(app.activeLayer.scale.x..','..app.activeLayer.scale.y)").strip()
            assert sc_after == "1.0,1.0", f"Ctrl+Z mid-timer failed to cancel Scale: {sc_after}"

            # 2c. MovingCelState multi-frame Move: Ctrl+Shift+Wheel mid-drag MUST NOT change frame
            ensure_timeline_open(t)
            t.lua("""
local s = app.activeSprite
local so = s.layers[2]
app.range:clear()
app.range.layers = { so }
app.range.frames = { 1, 2 }
app.activeFrame = 1
""")
            acs2 = t.call("active_cel_screen")
            cx, cy = acs2["bounds"][0] + acs2["bounds"][2] // 2, acs2["bounds"][1] + acs2["bounds"][3] // 2
            t.call("mouse_down", x=cx, y=cy)
            t.call("mouse_move", x=cx + 16, y=cy + 16)
            t.wheel(cx + 16, cy + 16, dy=1, mods="ctrl+shift")
            fr_mid2 = int(t.lua("print(app.activeFrame.frameNumber)").strip())
            assert fr_mid2 == 1, f"MovingCelState allowed frame switch mid-drag: frame={fr_mid2}"
            t.call("mouse_up", x=cx + 16, y=cy + 16)
            t.sleep(80)
            pos_res = t.lua("local so=app.activeLayer; print(so:cel(1).position.x..','..so:cel(2).position.x)").strip()
            assert pos_res == "20,20", f"MovingCelState post-wheel commit mismatch: {pos_res}"

        add("T5_esc_mid_timer_and_wheel_frame_guard", t5_esc_mid_timer_and_wheel_frame_guard)

        # 3. Multi-SO handles (negative scale, zero scale, non-centered pivot) & mixed linked+tilemap+SO partial range
        def t5_multi_so_extreme_scales_pivots_and_mixed_tilemap_move(t):
            close_all_sprites(t)
            t.lua(f"""
local s = Sprite(64, 64, ColorMode.RGB)
local norm = s.layers[1]
norm.name = "NormLinked"
local nImg = Image(6, 6, ColorMode.RGB); nImg:clear(Color{{r=30, g=100, b=240, a=255}})
s:newCel(norm, 1, nImg, Point(10, 10))
app.activeLayer = norm
app.activeFrame = 1
app.command.NewFrame{{ content="cellinked" }}
app.command.NewFrame{{ content="cellinked" }}

app.command.NewLayer{{ tilemap = true }}
local tm = app.activeLayer
tm.name = "TM"

app.command.PlaceSmartObject{{ filename = {json.dumps(fixtures['src_asym'])}, x = 20, y = 20, ui = false }}
local so1 = app.activeLayer; so1.name = "SO1"
so1:setTransform(20, 20, -1.5, 1.0, 30.0, true, false, 0.2, 0.8)

app.command.PlaceSmartObject{{ filename = {json.dumps(fixtures['src_asym'])}, x = 36, y = 20, ui = false }}
local so2 = app.activeLayer; so2.name = "SO2"
so2:setTransform(36, 20, 0.0, 2.0, 0.0, false, true, 0.75, 0.25)

app.activeLayer = so1
app.activeFrame = 1
app.editor.zoom = 4
app.activeTool = "move"
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)
            t.lua("""
local s = app.activeSprite
local so1 = s.layers[3]; local so2 = s.layers[4]
app.range:clear()
app.range.layers = { so1, so2 }
app.range.frames = { 1, 2 }
""")
            acs = t.call("active_cel_screen")
            bx, by, bw, bh = acs["bounds"]
            t.drag(bx + bw, by + bh, bx + bw + 20, by + bh + 20, steps=6)
            t.sleep(80)
            res = t.lua("""
local s = app.activeSprite
local so1 = s.layers[3]; local so2 = s.layers[4]
local t1 = so1.properties("smart_object_frame_transforms")["0"]
local t2 = so2.properties("smart_object_frame_transforms")["0"]
local t1_f3 = so1.properties("smart_object_frame_transforms")["2"]
print(string.format("%.3f,%.3f,%.3f,%.3f,%s", t1[3], t1[4], t2[3], t2[4], tostring(t1_f3 == nil)))
""").strip()
            sx1, sy1, sx2, sy2, f3_nil = res.split(",")
            assert float(sx1) < -1.5 and float(sy1) > 1.0, f"negative scale sign lost: {sx1},{sy1}"
            assert float(sx2) > 0.0 and float(sy2) > 2.0, f"zero scale failed: {sx2},{sy2}"
            assert f3_nil == "true", "unselected frame 3 mutated by multi-SO Scale"

            # Mixed linked-normal + tilemap + SO partial-frame {1, 2} Move
            t.lua("""
local s = app.activeSprite
local norm = s.layers[1]; local tm = s.layers[2]; local so1 = s.layers[3]
app.activeLayer = norm
app.activeFrame = 1
app.range:clear()
app.range.layers = { norm, tm, so1 }
app.range.frames = { 1, 2 }
""")
            acs2 = t.call("active_cel_screen")
            cx, cy = acs2["bounds"][0] + acs2["bounds"][2] // 2, acs2["bounds"][1] + acs2["bounds"][3] // 2
            t.drag(cx, cy, cx + 16, cy + 16, steps=6)
            t.sleep(80)
            mres = t.lua("""
local s = app.activeSprite
local norm = s.layers[1]; local so1 = s.layers[3]
local t1 = so1.properties("smart_object_frame_transforms")["0"]
local t2 = so1.properties("smart_object_frame_transforms")["1"]
local t3 = so1.properties("smart_object_frame_transforms")["2"]
print(norm:cel(1).position.x..','..norm:cel(3).position.x..','..math.floor(t1[1])..','..math.floor(t2[1])..','..tostring(t3 == nil))
""").strip()
            nx1, nx3, sx1p, sx2p, f3nil = mres.split(",")
            assert (nx1, nx3) == ("14", "14"), f"linked normal cels diverged: {(nx1, nx3)}"
            assert (sx1p, sx2p, f3nil) == ("24", "24", "true"), f"SO partial frame move mismatch: {mres}"

        add("T5_multi_so_extreme_scales_pivots_and_mixed_tilemap_move", t5_multi_so_extreme_scales_pivots_and_mixed_tilemap_move)

        # 4. LayerPropertiesWindow live m_range sync after Timeline Esc, range expansion, mixed+cut+Esc, deleteLayer safety
        def t5_layer_properties_live_range_and_remove_layer(t):
            close_all_sprites(t)
            t.lua(f"""
local s = Sprite(32, 32, ColorMode.RGB)
s:newEmptyFrame(2)
local norm = s.layers[1]; norm.name = "Norm"
norm.opacity = 128
app.command.PlaceSmartObject{{ filename = {json.dumps(fixtures['src_asym'])}, x = 4, y = 4, ui = false }}
local so1 = app.activeLayer; so1.name = "SO_1"; so1.opacity = 200
app.command.PlaceSmartObject{{ filename = {json.dumps(fixtures['src_asym'])}, x = 12, y = 12, ui = false }}
local so2 = app.activeLayer; so2.name = "SO_2"; so2.opacity = 255
app.activeLayer = so2
app.activeFrame = 2
app.command.ClearCel()
app.activeLayer = so1
app.activeFrame = 1
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)
            t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 1, 2 }
""")
            open_layer_properties(t)

            # 4a. Timeline Esc clears range while LayerProperties is open -> editing angle affects ONLY active (SO_1, f1)
            focus_timeline(t)
            t.key("esc")
            t.sleep(80)
            assert t.lua("print(tostring(app.range.isEmpty))").strip() == "true", "Timeline Esc did not clear app.range"

            enter_widget_text(t, "sm_angle", "90")
            t.sleep(400)
            esc_res = t.lua("""
local s = app.activeSprite
local so1, so2 = s.layers[2], s.layers[3]
local function ang(sm, f)
  local p = sm.properties("smart_object_frame_transforms")[tostring(f - 1)]
  return p and p[5] or sm.angle
end
print(string.format("%.1f,%.1f,%.1f,%s", ang(so1, 1), ang(so1, 2), ang(so2, 1), tostring(so2:cel(2) == nil)))
""").strip()
            assert esc_res == "90.0,0.0,0.0,true", f"Stale m_range persisted after Timeline Esc: {esc_res}"

            # 4b1. Expand app.range without changing activeLayer/activeFrame -> editing angle updates entire new range
            t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 1, 2 }
""")
            t.sleep(80)
            enter_widget_text(t, "sm_angle", "135")
            t.key("esc")
            t.wait_for(lambda: find_window(t, cls_substr="LayerPropertiesWindow") is None, timeout=5.0)
            exp1_res = t.lua("""
local s = app.activeSprite
local so1, so2 = s.layers[2], s.layers[3]
local function ang(sm, f)
  local p = sm.properties("smart_object_frame_transforms")[tostring(f - 1)]
  return p and p[5] or sm.angle
end
print(string.format("%.1f,%.1f,%.1f,%s", ang(so1, 1), ang(so1, 2), ang(so2, 1), tostring(so2:cel(2) == nil)))
""").strip()
            assert exp1_res == "135.0,135.0,135.0,true", f"Expanded range update failed: {exp1_res}"

            # 4b2. Mixed {Norm(active), SO_1, SO_2(f2 cut)} + immediate Esc commit
            t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[1]
app.activeFrame = 1
app.range:clear()
app.range.layers = { s.layers[1], s.layers[2], s.layers[3] }
app.range.frames = { 1, 2 }
""")
            open_layer_properties(t)
            enter_widget_text(t, "sm_angle", "180")
            t.key("esc")
            t.wait_for(lambda: find_window(t, cls_substr="LayerPropertiesWindow") is None, timeout=5.0)
            exp_res = t.lua("""
local s = app.activeSprite
local norm, so1, so2 = s.layers[1], s.layers[2], s.layers[3]
local function ang(sm, f)
  local p = sm.properties("smart_object_frame_transforms")[tostring(f - 1)]
  return p and p[5] or sm.angle
end
print(string.format("%.1f,%.1f,%.1f,%s,%d,%d,%d,%s,%s,%s",
  ang(so1, 1), ang(so1, 2), ang(so2, 1), tostring(so2:cel(2) == nil),
  norm.opacity, so1.opacity, so2.opacity, norm.name, so1.name, so2.name))
""").strip()
            assert exp_res == "180.0,180.0,180.0,true,128,200,255,Norm,SO_1,SO_2", f"Expanded range / mixed commit failed: {exp_res}"

            # 4c. Deleting active/selected layer while LayerPropertiesWindow is open must NOT crash
            t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 1 }
app.activeLayer = s.layers[2]
""")
            open_layer_properties(t)
            t.lua("""
local s = app.activeSprite
s:deleteLayer(s.layers[2])
""")
            t.sleep(150)
            assert find_window(t, cls_substr="LayerPropertiesWindow") is not None, "LayerPropertiesWindow crashed on deleteLayer"
            close_layer_properties(t)

        add("T5_layer_properties_live_range_and_remove_layer", t5_layer_properties_live_range_and_remove_layer)

        # 5. GUI Rotate{target="mask", angle=90} & Flip{target="mask"} with visible Mask and activeLayer = LayerGroup
        def t5_gui_mask_rotate_flip_with_layergroup(t):
            close_all_sprites(t)
            t.lua("""
local s = Sprite(16, 16, ColorMode.RGB)
local bg = s.layers[1]
local grp = s:newGroup(); grp.name = "Grp"
local l1 = s:newLayer(); l1.name = "L1"; l1.parent = grp
local l2 = s:newLayer(); l2.name = "L2"; l2.parent = grp
s:deleteLayer(bg)

local i1 = Image(16, 16, ColorMode.RGB); i1:clear(0); i1:drawPixel(4, 4, Color{r=255,g=0,b=0,a=255})
s:newCel(l1, 1, i1)
local i2 = Image(16, 16, ColorMode.RGB); i2:clear(0); i2:drawPixel(4, 4, Color{r=0,g=255,b=0,a=255})
s:newCel(l2, 1, i2)

s.selection:select(Rectangle(4, 4, 8, 8))
app.activeLayer = grp
app.range:clear()
app.range.layers = { grp }
app.range.frames = { 1 }
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)
            t.lua("app.command.Rotate{ target='mask', angle=90 }")
            t.sleep(120)
            t.key("enter")
            t.sleep(120)
            res = t.lua("""
local s = app.activeSprite
local grp = s.layers[1]
local l1, l2 = grp.layers[1], grp.layers[2]
local function spx(lyr, x, y)
  local c = lyr:cel(1)
  if not c then return 0 end
  local lx, ly = x - c.position.x, y - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local p1 = spx(l1, 11, 4)
local p2 = spx(l2, 11, 4)
local o1 = spx(l1, 4, 4)
print(string.format("%d,%d,%d", app.pixelColor.rgbaR(p1), app.pixelColor.rgbaG(p2), app.pixelColor.rgbaA(o1)))
""").strip()
            assert res == "255,255,0", f"GUI Rotate(mask, 90) with active LayerGroup failed: {res}"

            t.lua("app.command.Flip{ target='mask', orientation='horizontal' }")
            t.sleep(120)
            t.key("enter")
            t.sleep(120)
            res_f = t.lua("""
local s = app.activeSprite
local grp = s.layers[1]
local l1, l2 = grp.layers[1], grp.layers[2]
local function spx(lyr, x, y)
  local c = lyr:cel(1)
  if not c then return 0 end
  local lx, ly = x - c.position.x, y - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local p1 = spx(l1, 4, 4)
local p2 = spx(l2, 4, 4)
print(string.format("%d,%d", app.pixelColor.rgbaR(p1), app.pixelColor.rgbaG(p2)))
""").strip()
            assert res_f == "255,255", f"GUI Flip(mask) with active LayerGroup failed: {res_f}"

        add("T5_gui_mask_rotate_flip_with_layergroup", t5_gui_mask_rotate_flip_with_layergroup)

        # 6. Multi-cel ToolLoopImpl matrix (Masked Pencil, right-click bgColor, PaintBucket, Blur, Line+Sym+Tiled, Shift+Pencil+PixelPerfect, Esc on empty cel)
        def t5_multicel_tool_loop_matrix(t):
            close_all_sprites(t)
            t.lua("""
local s = Sprite(16, 16, ColorMode.RGB)
local l1 = s.layers[1]; l1.name = "L1"
local l2 = s:newLayer(); l2.name = "L2"
s:newEmptyFrame(2)
for _, l in ipairs({l1, l2}) do
  for f = 1, 2 do
    if l:cel(f) then s:deleteCel(l, f) end
    local im = Image(16, 16, ColorMode.RGB); im:clear(0)
    s:newCel(l, f, im)
  end
end
s.selection:select(Rectangle(4, 4, 8, 8))
app.activeLayer = l1
app.activeFrame = 1
app.editor.zoom = 8
app.fgColor = Color{r=255, g=0, b=0, a=255}
app.bgColor = Color{r=0, g=0, b=255, a=255}
app.activeTool = "pencil"
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)
            t.lua("local s=app.activeSprite; app.range:clear(); app.range.layers={s.layers[1],s.layers[2]}; app.range.frames={1,2}")
            bx, by, bw, bh = t.call("active_cel_screen")["bounds"]

            # 6a. Masked Pencil left-click + right-click bgColor across bounds
            t.drag(bx + 8, by + bh // 2, bx + bw - 8, by + bh // 2, steps=8)
            t.drag(bx + 8, by + bh // 2 + 16, bx + bw - 8, by + bh // 2 + 16, steps=8, button="right")
            t.sleep(80)
            t.lua("""
local s = app.activeSprite
local red = app.pixelColor.rgba(255, 0, 0, 255)
local blue = app.pixelColor.rgba(0, 0, 255, 255)
local function spx(lyr, f, x, y)
  local c = lyr:cel(f)
  if not c then return 0 end
  local lx, ly = x - c.position.x, y - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
for _, l in ipairs({s.layers[1], s.layers[2]}) do
  for f = 1, 2 do
    assert(spx(l, f, 1, 8) == 0, "mask boundary violated left")
    assert(spx(l, f, 14, 8) == 0, "mask boundary violated right")
    assert(spx(l, f, 8, 8) == red, string.format("fgColor pencil missing L=%s F=%d got=%08x", l.name, f, spx(l, f, 8, 8)))
    assert(spx(l, f, 8, 10) == blue, string.format("bgColor right-click pencil missing L=%s F=%d got=%08x", l.name, f, spx(l, f, 8, 10)))
  end
end
""")

            # 6b. PaintBucket distinct per-cel walls
            t.lua("""
local s = app.activeSprite
s.selection:deselect()
local l1, l2 = s.layers[1], s.layers[2]
for _, l in ipairs({l1, l2}) do
  for f = 1, 2 do
    local im = Image(16, 16, ColorMode.RGB); im:clear(0)
    s:newCel(l, f, im, Point(0, 0))
  end
end
local w = Color{r=255, g=255, b=255, a=255}
for y = 2, 5 do for x = 2, 5 do
  if x == 2 or x == 5 or y == 2 or y == 5 then l1:cel(1).image:drawPixel(x, y, w) end
end end
for y = 1, 8 do for x = 1, 8 do
  if x == 1 or x == 8 or y == 1 or y == 8 then l2:cel(1).image:drawPixel(x, y, w) end
end end
app.activeLayer = l1; app.activeFrame = 1
app.range:clear(); app.range.layers = { l1, l2 }; app.range.frames = { 1 }
app.activeTool = "paint_bucket"
app.fgColor = Color{r=0, g=255, b=0, a=255}
""")
            bx, by, _, _ = t.call("active_cel_screen")["bounds"]
            t.click(bx + 3 * 8 + 4, by + 3 * 8 + 4)
            t.sleep(80)
            pb = t.lua("""
local s = app.activeSprite
local g = app.pixelColor.rgba(0, 255, 0, 255)
local function cnt(im)
  local n = 0
  for it in im:pixels() do if it() == g then n = n + 1 end end
  return n
end
print(cnt(s.layers[1]:cel(1).image)..','..cnt(s.layers[2]:cel(1).image))
""").strip()
            assert pb == "4,36", f"PaintBucket distinct per-cel wall mismatch: {pb}"

            # 6c. Blur per-cel isolation (L1 has red, L2 is transparent -> L2 stays transparent)
            t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
l1:cel(1).image:clear(0); l2:cel(1).image:clear(0)
l1:cel(1).image:drawPixel(8, 8, Color{r=255, g=0, b=0, a=255})
app.range:clear(); app.range.layers = { l1, l2 }; app.range.frames = { 1 }
app.activeTool = "blur"
""")
            t.drag(bx + 6 * 8, by + 8 * 8, bx + 10 * 8, by + 8 * 8, steps=4)
            t.sleep(80)
            bl = t.lua("""
local s = app.activeSprite
local n2 = 0
for it in s.layers[2]:cel(1).image:pixels() do if app.pixelColor.rgbaA(it()) > 0 then n2 = n2 + 1 end end
print(n2)
""").strip()
            assert int(bl) == 0, f"Blur bled pixels from L1 into L2: {bl}"

            # 6d. Line + Symmetry + TiledMode::BOTH + Shift+Pencil + PixelPerfect + Esc cancel on empty cel
            t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
l1:cel(1).image:clear(0); l2:cel(1).image:clear(0)
app.preferences.document(s).symmetry.mode = 1 -- horizontal symmetry
app.preferences.document(s).symmetry.x_axis = 8
app.preferences.document(s).tiled.mode = 3 -- BOTH
app.activeTool = "line"
app.fgColor = Color{r=255, g=200, b=0, a=255}
app.range:clear(); app.range.layers = { l1, l2 }; app.range.frames = { 1 }
""")
            t.drag(bx + 2 * 8, by + 2 * 8, bx + 18 * 8, by + 6 * 8, steps=6)
            t.sleep(80)
            t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
local function sum_img(im)
  local n, h = 0, 0
  for it in im:pixels() do
    local p = it()
    if app.pixelColor.rgbaA(p) > 0 then
      n = n + 1; h = (h + p * (it.x + 1) + (it.y + 1) * 131) % 2147483647
    end
  end
  return n..':'..h
end
assert(sum_img(l1:cel(1).image) == sum_img(l2:cel(1).image), "Line+Symmetry+Tiled parity mismatch")
app.preferences.document(s).symmetry.mode = 0
app.preferences.document(s).tiled.mode = 0
-- Shift+Pencil + PixelPerfect
l1:cel(1).image:clear(0); l2:cel(1).image:clear(0)
app.activeTool = "pencil"
app.preferences.tool("pencil").freehand_algorithm = 1 -- PIXEL_PERFECT
""")
            t.click(bx + 2 * 8 + 4, by + 4 * 8 + 4)
            t.click(bx + 12 * 8 + 4, by + 10 * 8 + 4, mods="shift")
            t.sleep(80)
            t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
local function sum_img(im)
  local n, h = 0, 0
  for it in im:pixels() do
    local p = it()
    if app.pixelColor.rgbaA(p) > 0 then
      n = n + 1; h = (h + p * (it.x + 1) + (it.y + 1) * 131) % 2147483647
    end
  end
  return n..':'..h
end
assert(sum_img(l1:cel(1).image) == sum_img(l2:cel(1).image), "Shift+Pencil+PixelPerfect parity mismatch")
app.preferences.tool("pencil").freehand_algorithm = 0
-- Esc cancel on empty cel creates 0 cels
s:deleteCel(l1, 1); s:deleteCel(l2, 1)
app.range:clear(); app.range.layers = { l1, l2 }; app.range.frames = { 1 }
""")
            t.call("mouse_down", x=bx + 4 * 8, y=by + 4 * 8)
            t.call("mouse_move", x=bx + 8 * 8, y=by + 4 * 8)
            t.key("esc")
            t.call("mouse_up", x=bx + 8 * 8, y=by + 4 * 8)
            t.sleep(80)
            ec = t.lua("local s=app.activeSprite; print(tostring(s.layers[1]:cel(1)==nil)..','..tostring(s.layers[2]:cel(1)==nil))").strip()
            assert ec == "true,true", f"Esc cancel on empty cel created cel: {ec}"

        add("T5_multicel_tool_loop_matrix", t5_multicel_tool_loop_matrix)

        # 7. MoveMask(wrap=true) on differently sized/offset/trimmed cels (6x6 at (2,2) + 8x8 at (16,16))
        def t5_movemask_wrap_trimmed_offset_cels(t):
            close_all_sprites(t)
            t.lua("""
local s = Sprite(32, 32, ColorMode.RGB)
local l1 = s.layers[1]; l1.name = "L1"
local l2 = s:newLayer(); l2.name = "L2"
s:deleteCel(l1, 1)

local i1 = Image(6, 6, ColorMode.RGB); i1:clear(Color{r=255, g=0, b=0, a=255})
s:newCel(l1, 1, i1, Point(2, 2))
local i2 = Image(8, 8, ColorMode.RGB); i2:clear(Color{r=0, g=255, b=0, a=255})
s:newCel(l2, 1, i2, Point(16, 16))

s.selection:select(Rectangle(4, 4, 16, 16))
app.activeLayer = l1
app.activeFrame = 1
app.range:clear()
app.range.layers = { l1, l2 }
app.range.frames = { 1 }
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)
            t.lua("app.command.MoveMask{ target='content', direction='right', units='pixel', quantity=4, wrap=true }")
            t.sleep(80)
            res = t.lua("""
local s = app.activeSprite
local l1, l2 = s.layers[1], s.layers[2]
local function px(lyr, x, y)
  local c = lyr:cel(1)
  if not c then return 0 end
  local lx, ly = x - c.position.x, y - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local r = app.pixelColor.rgba(255, 0, 0, 255)
local g = app.pixelColor.rgba(0, 255, 0, 255)
-- L1 (2..7, 2..7) overlapped mask x=4..7 -> shifted +4 to x=8..11 (y=4..7), unmasked y=2..3 stays at x=4..7
assert(px(l1, 9, 5) == r and px(l1, 5, 5) == 0 and px(l1, 5, 2) == r, "L1 trimmed shift wrong")
-- L2 (16..23, 16..23) overlapped mask x=16..19, y=16..19 -> wrapped inside mask [4..19] to x=4..7, y=16..19
assert(px(l2, 5, 17) == g and px(l2, 17, 17) == 0 and px(l2, 17, 21) == g, "L2 trimmed wrap wrong")
print("ok")
""").strip()
            assert res == "ok"

        add("T5_movemask_wrap_trimmed_offset_cels", t5_movemask_wrap_trimmed_offset_cels)

        # 8. Timeline::onCut focus isolation & linked Background
        def t5_timeline_cut_focus_and_linked_bg(t):
            close_all_sprites(t)
            t.lua("""
local s = Sprite(16, 16, ColorMode.RGB)
app.activeLayer = s.layers[1]
app.command.BackgroundFromLayer()
local bg = s.layers[1]
bg:cel(1).image:clear(Color{r=10, g=20, b=30, a=255})
app.activeFrame = 1
app.command.NewFrame{ content="cellinked" }
local l1 = s:newLayer(); l1.name = "L1"
local im1 = Image(16, 16, ColorMode.RGB); im1:clear(Color{r=255, g=0, b=0, a=255})
s:newCel(l1, 1, im1); s:newCel(l1, 2, im1)
s.selection:select(Rectangle(4, 4, 4, 4))
app.activeLayer = l1
app.activeFrame = 1
app.editor.zoom = 4
app.bgColor = Color{r=0, g=0, b=0, a=255}
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)
            t.lua("""
local s = app.activeSprite
app.range:clear()
app.range.layers = { s.layers[1], s.layers[2] }
app.range.frames = { 1, 2 }
""")
            # 8a. Non-focused Timeline (click canvas) -> Ctrl+X runs DocView::onCut (marquee only, L1 f2 cel NOT deleted)
            bx, by, bw, bh = t.call("active_cel_screen")["bounds"]
            t.click(bx + bw // 2, by + bh // 2)
            t.sleep(60)
            t.key("x", mods="ctrl")
            t.sleep(80)
            assert t.lua("print(tostring(app.activeSprite.layers[2]:cel(2) ~= nil))").strip() == "true", \
                "Non-focused Timeline wrongly preempted DocView::onCut"
            t.key("z", mods="ctrl")
            t.sleep(80)

            # 8b. Focused Timeline -> Ctrl+X cuts L1 cels and clears Background once to bgColor
            focus_timeline(t)
            t.key("x", mods="ctrl")
            t.sleep(100)
            res = t.lua("""
local s = app.activeSprite
local bg, l1 = s.layers[1], s.layers[2]
assert(l1:cel(1) == nil and l1:cel(2) == nil, "L1 cels not cut")
local bgPx = bg:cel(1).image:getPixel(0, 0)
assert(bgPx == app.pixelColor.rgba(0, 0, 0, 255), "Background not cleared to bgColor")
print("ok")
""").strip()
            assert res == "ok"
            t.key("z", mods="ctrl")
            t.sleep(80)
            assert t.lua("print(tostring(app.activeSprite.layers[2]:cel(1) ~= nil and app.activeSprite.layers[2]:cel(2) ~= nil))").strip() == "true", \
                "Single Undo did not restore Timeline Cut"

        add("T5_timeline_cut_focus_and_linked_bg", t5_timeline_cut_focus_and_linked_bg)

        # 9. GUI Rotate{target="mask"}, Flip{target="mask"}, MoveMask{wrap=false} with Locked/Hidden/Reference activeLayer in mixed range
        def t5_gui_mask_rotate_flip_movemask_mixed_locked_hidden_ref(t):
            close_all_sprites(t)
            t.lua("""
local s = Sprite(16, 16, ColorMode.RGB)
local lk = s.layers[1]; lk.name = "Locked"
local hd = s:newLayer(); hd.name = "Hidden"
local ed = s:newLayer(); ed.name = "Editable"
local tmp = s:newLayer(); tmp.name = "Tmp"

local function fill_dot(lyr, x, y, col)
  if lyr:cel(1) then s:deleteCel(lyr, 1) end
  local im = Image(16, 16, ColorMode.RGB); im:clear(0); im:drawPixel(x, y, col)
  s:newCel(lyr, 1, im)
end
fill_dot(lk, 4, 4, Color{r=200, g=0, b=0, a=255})
fill_dot(hd, 4, 4, Color{r=0, g=0, b=200, a=255})
fill_dot(tmp, 4, 4, Color{r=200, g=200, b=0, a=255})
fill_dot(ed, 4, 4, Color{r=0, g=255, b=0, a=255})

s.selection:select(Rectangle(4, 4, 8, 8))
app.activeLayer = tmp
app.activeFrame = 1
app.command.NewLayer{ reference=true, viaCopy=true }
local rf = app.activeLayer; rf.name = "Ref"
s:deleteLayer(tmp)

lk.isEditable = false
hd.isVisible = false
""")
            ensure_preview_open(t, False)
            ensure_timeline_open(t)

            cases = [
                ("Locked", "200,0,0"),
                ("Hidden", "0,0,200"),
                ("Ref", "200,200,0"),
            ]
            for label, guard_rgb in cases:
                t.lua(f"""
local s = app.activeSprite
local function by_name(n)
  for _, l in ipairs(s.layers) do if l.name == n then return l end end
end
local act = by_name({json.dumps(label)})
local ed = by_name("Editable")
app.activeLayer = act
app.activeFrame = 1
app.range:clear()
app.range.layers = {{ act, ed }}
app.range.frames = {{ 1 }}
""")
                # Rotate{target="mask", angle=90} + Enter
                t.lua("app.command.Rotate{ target='mask', angle=90 }")
                t.sleep(100)
                t.key("enter")
                t.sleep(100)
                r_res = t.lua(f"""
local s = app.activeSprite
local function by_name(n)
  for _, l in ipairs(s.layers) do if l.name == n then return l end end
end
local act, ed = by_name({json.dumps(label)}), by_name("Editable")
local function spx(lyr, x, y)
  local c = lyr:cel(1); if not c then return 0 end
  local lx, ly = x - c.position.x, y - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local p_ed_new = app.pixelColor.rgbaG(spx(ed, 11, 4))
local p_ed_old = app.pixelColor.rgbaA(spx(ed, 4, 4))
local p_act = spx(act, 4, 4)
print(string.format("%d,%d,%d,%d,%d",
  p_ed_new, p_ed_old,
  app.pixelColor.rgbaR(p_act), app.pixelColor.rgbaG(p_act), app.pixelColor.rgbaB(p_act)))
""").strip()
                assert r_res == f"255,0,{guard_rgb}", f"{label} mixed Rotate(mask, 90) failed: {r_res}"
                t.key("z", mods="ctrl")
                t.sleep(80)

                # Flip{target="mask", orientation="horizontal"} + Enter
                t.lua("app.command.Flip{ target='mask', orientation='horizontal' }")
                t.sleep(100)
                t.key("enter")
                t.sleep(100)
                f_res = t.lua(f"""
local s = app.activeSprite
local function by_name(n)
  for _, l in ipairs(s.layers) do if l.name == n then return l end end
end
local act, ed = by_name({json.dumps(label)}), by_name("Editable")
local function spx(lyr, x, y)
  local c = lyr:cel(1); if not c then return 0 end
  local lx, ly = x - c.position.x, y - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local p_ed_new = app.pixelColor.rgbaG(spx(ed, 11, 4))
local p_ed_old = app.pixelColor.rgbaA(spx(ed, 4, 4))
local p_act = spx(act, 4, 4)
print(string.format("%d,%d,%d,%d,%d",
  p_ed_new, p_ed_old,
  app.pixelColor.rgbaR(p_act), app.pixelColor.rgbaG(p_act), app.pixelColor.rgbaB(p_act)))
""").strip()
                assert f_res == f"255,0,{guard_rgb}", f"{label} mixed Flip(mask) failed: {f_res}"
                t.key("z", mods="ctrl")
                t.sleep(80)

                # MoveMask{target="content", direction="right", units="pixel", quantity=2, wrap=false} + Enter
                t.lua("app.command.MoveMask{ target='content', direction='right', units='pixel', quantity=2, wrap=false }")
                t.sleep(100)
                t.key("enter")
                t.sleep(100)
                m_res = t.lua(f"""
local s = app.activeSprite
local function by_name(n)
  for _, l in ipairs(s.layers) do if l.name == n then return l end end
end
local act, ed = by_name({json.dumps(label)}), by_name("Editable")
local function spx(lyr, x, y)
  local c = lyr:cel(1); if not c then return 0 end
  local lx, ly = x - c.position.x, y - c.position.y
  if lx < 0 or ly < 0 or lx >= c.image.width or ly >= c.image.height then return 0 end
  return c.image:getPixel(lx, ly)
end
local p_ed_new = app.pixelColor.rgbaG(spx(ed, 6, 4))
local p_ed_old = app.pixelColor.rgbaA(spx(ed, 4, 4))
local p_act = spx(act, 4, 4)
print(string.format("%d,%d,%d,%d,%d",
  p_ed_new, p_ed_old,
  app.pixelColor.rgbaR(p_act), app.pixelColor.rgbaG(p_act), app.pixelColor.rgbaB(p_act)))
""").strip()
                assert m_res == f"255,0,{guard_rgb}", f"{label} mixed MoveMask(wrap=false) failed: {m_res}"
                t.key("z", mods="ctrl")
                t.sleep(80)

            # Negative guard: only Locked selected (no editable layer in range) must NOT mutate Locked
            t.lua("""
local s = app.activeSprite
local lk
for _, l in ipairs(s.layers) do if l.name == "Locked" then lk = l end end
app.activeLayer = lk
app.activeFrame = 1
app.range:clear()
app.range.layers = { lk }
app.range.frames = { 1 }
app.command.Rotate{ target='mask', angle=90 }
""")
            t.sleep(100)
            t.key("enter")
            t.sleep(80)
            neg = t.lua("""
local lk
for _, l in ipairs(app.activeSprite.layers) do if l.name == "Locked" then lk = l end end
print(app.pixelColor.rgbaR(lk:cel(1).image:getPixel(4,4)))
""").strip()
            assert neg == "200", f"Locked-only Rotate(mask) wrongly mutated Locked layer: {neg}"

        add("T5_gui_mask_rotate_flip_movemask_mixed_locked_hidden_ref", t5_gui_mask_rotate_flip_movemask_mixed_locked_hidden_ref)

        # Execute tests in two clean UiTest sessions:
        # Session A: host_missing (for missing-source test)
        # Session B: general tests
        missing_tests = [(n, fn) for n, fn, om in tests if om and (not name_filter or name_filter in n)]
        main_tests = [(n, fn) for n, fn, om in tests if not om and (not name_filter or name_filter in n)]

        if missing_tests:
            with UiTest(exe=exe, files=[fixtures["host_missing"]], timeout=timeout) as t:
                for n, fn in missing_tests:
                    try:
                        fn(t)
                        passed += 1
                        print(f"[PASS] [Tier 5] {n}", flush=True)
                    except Exception as exc:
                        failed += 1
                        failures.append(f"{n}: {exc}")
                        print(f"[FAIL] [Tier 5] {n}: {exc}", flush=True)
                        try:
                            t.key("esc")
                            t.call("mouse_up", x=10, y=10)
                        except Exception:
                            pass

        if main_tests:
            with UiTest(exe=exe, timeout=timeout) as t:
                for n, fn in main_tests:
                    try:
                        fn(t)
                        passed += 1
                        print(f"[PASS] [Tier 5] {n}", flush=True)
                    except Exception as exc:
                        failed += 1
                        failures.append(f"{n}: {exc}")
                        print(f"[FAIL] [Tier 5] {n}: {exc}", flush=True)
                        try:
                            t.key("esc")
                            t.call("mouse_up", x=10, y=10)
                        except Exception:
                            pass

        if name_filter and passed + failed == 0:
            print(f"[FAIL] [Harness] no_tests_matched: filter={name_filter!r}", flush=True)
            return 1

    finally:
        shutil.rmtree(workdir, ignore_errors=True)

    print("---------------------------------------------------------------------------")
    print(f"TOTAL: {passed} Passed, {failed} Failed, {skipped} Skipped")
    return 0 if failed == 0 and passed > 0 else 1


def main():
    parser = argparse.ArgumentParser(description="Tier 5 Adversarial UI Regression Tests")
    parser.add_argument("--exe", default=None, help="Path to aseprite executable")
    parser.add_argument("--timeout", type=int, default=90, help="Per-operation timeout")
    parser.add_argument("--filter", default=os.environ.get("ASEPRITE_E2E_FILTER", ""), help="Substring filter")
    args = parser.parse_args()
    exe = resolve_aseprite_exe(args.exe)
    sys.exit(run_suite(exe, args.timeout, args.filter))


if __name__ == "__main__":
    main()
