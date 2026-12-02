"""Opaque-box E2E UI test suite for Smart Object & Move Live Preview (Tiers 1-4).

Run standalone (auto-invokes xvfb-run on Linux if DISPLAY is unset? Use xvfb-run -a):
    xvfb-run -a python3 tests/ui/smart_live_preview_e2e_test.py
Or via unified runner:
    python3 tests/run_smart_multicel_e2e.py --suite live_preview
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


def centroid(img, rect, pred):
    x0, y0, rw, rh = [int(round(v)) for v in rect]
    x1 = min(img.w, x0 + rw)
    y1 = min(img.h, y0 + rh)
    x0 = max(0, x0)
    y0 = max(0, y0)
    sx, sy, n = 0, 0, 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            if pred(*img.rgb(x, y)):
                sx += x
                sy += y
                n += 1
    if n == 0:
        return None
    return (sx / n, sy / n, n)


def crop_hash(img, rect):
    x0, y0, rw, rh = [int(round(v)) for v in rect]
    x1 = min(img.w, x0 + rw)
    y1 = min(img.h, y0 + rh)
    x0 = max(0, x0)
    y0 = max(0, y0)
    buf = bytearray()
    for y in range(y0, y1):
        for x in range(x0, x1):
            buf.extend(img.rgb(x, y))
    return zlib.crc32(buf)


def is_red(r, g, b):
    return r > 180 and g < 80 and b < 80


def is_green(r, g, b):
    return g > 170 and r < 80 and b < 80


def is_blue(r, g, b):
    return b > 180 and r < 80 and g < 90


def is_yellow(r, g, b):
    return r > 190 and g > 180 and b < 80


def is_onionskin_red(r, g, b, bg=(48, 48, 56)):
    return (r - bg[0]) > 20 and (r - g) > 15 and (r - b) > 12


def is_onionskin_blue(r, g, b, bg=(48, 48, 56)):
    return (b - bg[2]) > 20 and (b - r) > 15


def is_not_bg(r, g, b, bg=(48, 48, 56)):
    return abs(r - bg[0]) > 10 or abs(g - bg[1]) > 10 or abs(b - bg[2]) > 10


# ---------------------------------------------------------------------------
# Widget & Harness Helpers (Linux + Windows portable)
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
    if want_open:
        win = t.wait_for(lambda: find_window(t, cls_substr="PreviewEditorWindow", text="Preview"), timeout=5.0)
        return win
    return None


def close_all_sprites(t):
    t.lua("""
while app.activeSprite do
  app.activeSprite:close()
end
""")


def snap(t, path):
    t.screenshot(path)
    return ScreenImage(path)


def make_fixtures(exe, workdir):
    lua_path = os.path.join(workdir, "make_live_fixtures.lua")
    red_src = os.path.join(workdir, "red_8x8.aseprite").replace("\\", "/")
    red16_src = os.path.join(workdir, "red_16x16.aseprite").replace("\\", "/")
    asym_src = os.path.join(workdir, "asym_16x16.aseprite").replace("\\", "/")
    frames2_src = os.path.join(workdir, "frames2_12x12.aseprite").replace("\\", "/")
    tag_src = os.path.join(workdir, "tag_12x12.aseprite").replace("\\", "/")
    t3_host = os.path.join(workdir, "t3_host.aseprite").replace("\\", "/")
    t4_host = os.path.join(workdir, "t4_rig_host.aseprite").replace("\\", "/")

    with open(lua_path, "w", encoding="utf-8") as f:
        f.write(f"""
local function make_solid(path, w, h, col)
  local s = Sprite(w, h, ColorMode.RGB)
  s.layers[1]:cel(1).image:clear(col)
  s:saveAs(path)
  s:close()
end

make_solid({json.dumps(red_src)}, 8, 8, Color{{r=240, g=30, b=30, a=255}})
make_solid({json.dumps(red16_src)}, 16, 16, Color{{r=240, g=30, b=30, a=255}})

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
  local i1 = Image(12, 12, ColorMode.RGB)
  i1:clear(Color{{r=25, g=80, b=245, a=255}})
  local i2 = Image(12, 12, ColorMode.RGB)
  i2:clear(Color{{r=245, g=25, b=25, a=255}})
  if s.layers[1]:cel(1) then s:deleteCel(s.layers[1], 1) end
  s:newCel(s.layers[1], 1, i1)
  if s.layers[1]:cel(2) then s:deleteCel(s.layers[1], 2) end
  s:newCel(s.layers[1], 2, i2)
  s:saveAs({json.dumps(frames2_src)})
  s:close()
end

do
  local s = Sprite(12, 12, ColorMode.RGB)
  s:newEmptyFrame(2)
  local i1 = Image(12, 12, ColorMode.RGB)
  i1:clear(Color{{r=25, g=215, b=50, a=255}})
  local i2 = Image(12, 12, ColorMode.RGB)
  i2:clear(Color{{r=245, g=30, b=30, a=255}})
  for y = 0, 3 do
    for x = 0, 3 do
      i2:drawPixel(x, y, app.pixelColor.rgba(255, 240, 30, 255))
    end
  end
  if s.layers[1]:cel(1) then s:deleteCel(s.layers[1], 1) end
  s:newCel(s.layers[1], 1, i1)
  if s.layers[1]:cel(2) then s:deleteCel(s.layers[1], 2) end
  s:newCel(s.layers[1], 2, i2)
  local idle = s:newTag(1, 1); idle.name = "Idle"
  local atk = s:newTag(2, 2); atk.name = "Attack"
  s:saveAs({json.dumps(tag_src)})
  s:close()
end

do
  local h = Sprite(64, 64, ColorMode.RGB)
  h.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
  h:newFrame(2)
  app.command.PlaceSmartObject{{ filename={json.dumps(tag_src)}, name="RigTag", x=12, y=12, ui=false }}
  h:saveAs({json.dumps(t3_host)})
  h:close()
end

do
  local h = Sprite(64, 64, ColorMode.RGB)
  h.layers[1].name = "BG"
  h.layers[1]:cel(1).image:clear(Color{{r=48, g=48, b=56, a=255}})
  h:newFrame(2)
  local body = h:newLayer(); body.name = "Body"
  for f = 1, 2 do
    local bi = Image(64, 64, ColorMode.RGB)
    local blue = app.pixelColor.rgba(40, 110, 240, 255)
    for y = 30, 48 do
      for x = 24, 39 do bi:drawPixel(x, y, blue) end
    end
    h:newCel(body, f, bi)
  end
  app.command.PlaceSmartObject{{ filename={json.dumps(tag_src)}, name="Head", x=8, y=8, ui=false }}
  h:saveAs({json.dumps(t4_host)})
  h:close()
end
""")
    subprocess.run([exe, "-b", "--script", lua_path], check=True)
    return {
        "red": red_src,
        "red16": red16_src,
        "asym": asym_src,
        "frames2": frames2_src,
        "tag": tag_src,
        "t3_host": t3_host,
        "t4_host": t4_host,
    }


def setup_host_with_so(t, src_path, x=12, y=12, zoom=4, frames=1, bg_rgb=(48, 48, 56), preview=False):
    close_all_sprites(t)
    r, g, b = bg_rgb
    t.lua(f"""
local h = Sprite(64, 64, ColorMode.RGB)
h.layers[1]:cel(1).image:clear(Color{{r={r}, g={g}, b={b}, a=255}})
for f = 2, {frames} do h:newFrame(f) end
app.command.PlaceSmartObject{{ filename={json.dumps(src_path)}, name="SO", x={x}, y={y}, ui=false }}
app.activeFrame = 1
app.editor.zoom = {zoom}
app.activeTool = "move"
""")
    ensure_preview_open(t, preview)
    t.sleep(100)
    return t.call("active_cel_screen")


# ---------------------------------------------------------------------------
# Test Registry
# ---------------------------------------------------------------------------

def build_tests(fx, tmp_dir):
    tests = []

    def add(tier, name, session, fn):
        tests.append((tier, name, session, fn))

    # --- TIER 1 (>= 6 tests) ---

    def t1_move_mid_drag(t):
        acs = setup_host_with_so(t, fx["red"], x=12, y=12, zoom=4)
        x, y, w, h = acs["bounds"]  # 32x32
        dx, dy = 80, 48  # +20, +12 sprite px at zoom=4
        before = snap(t, os.path.join(tmp_dir, "t1_move_before.png"))
        assert count_pixels(before, (x, y, w, h), is_red) > 700, "pre-drag red missing"
        assert count_pixels(before, (x + dx, y + dy, w, h), is_red) == 0, "target not initially clear"

        cx, cy = x + w // 2, y + h // 2
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "t1_move_mid.png"))
            old_mid = count_pixels(mid, (x, y, w, h), is_red)
            new_mid = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert old_mid < 20 and new_mid > 700, (
            f"Mid-drag live preview missing before mouse_up (old_red={old_mid}, new_red={new_mid})"
        )
        after = snap(t, os.path.join(tmp_dir, "t1_move_after.png"))
        assert count_pixels(after, (x + dx, y + dy, w, h), is_red) > 700, "post-drop pixels missing"
        t.lua("""
local sm = app.activeLayer
local p = sm:cel(1).position
local ft = sm.properties("smart_object_frame_transforms")["0"]
local tx = ft and ft[1] or sm.transform.x
local ty = ft and ft[2] or sm.transform.y
assert(p.x == 32 and p.y == 24 and tx == 32 and ty == 24, 'pos='..p.x..','..p.y..' tr='..tx..','..ty)
""")

    add(1, "T1_move_handle_live_preview_mid_drag", "main", t1_move_mid_drag)

    def t1_rotate_mid_drag(t):
        acs = setup_host_with_so(t, fx["asym"], x=20, y=20, zoom=4)
        x, y, w, h = acs["bounds"]
        sc = acs["scale"]
        px = max(1, w // 16)
        rx, ry = x + w // 2, y - 18 * sc
        tl_rect = (x, y, w // 2, h // 2)
        tr_rect = (x + w // 2, y, w // 2, h // 2)
        bot_r_green = (x + 8 * px, y + 11 * px, 6 * px, 3 * px)
        top_m_green = (x + 6 * px, y + 2 * px, 6 * px, 3 * px)

        before = snap(t, os.path.join(tmp_dir, "t1_rot_before.png"))
        assert count_pixels(before, tl_rect, is_red) > 100, "red marker initially in TL"
        assert count_pixels(before, tr_rect, is_red) == 0, "TR initially has no red marker"
        assert count_pixels(before, bot_r_green, is_green) > 100, "green L bottom bar missing before drag"
        assert count_pixels(before, top_m_green, is_green) == 0, "top-mid unexpectedly green before drag"

        t.move(rx, ry)
        t.call("mouse_down", x=rx, y=ry)
        try:
            t.move(x + w + 28, y + h // 2)  # ~90 deg CW
            t.sleep(140)
            mid = snap(t, os.path.join(tmp_dir, "t1_rot_mid.png"))
            tl_mid = count_pixels(mid, tl_rect, is_red)
            tr_mid = count_pixels(mid, tr_rect, is_red)
            bot_g_mid = count_pixels(mid, bot_r_green, is_green)
            top_g_mid = count_pixels(mid, top_m_green, is_green)
        finally:
            t.call("mouse_up", x=x + w + 28, y=y + h // 2)
        t.sleep(80)

        assert tl_mid < 20 and tr_mid > 80 and bot_g_mid < 15 and top_g_mid > 80, (
            f"Rotate handle mid-drag live preview missing (tl_red={tl_mid}, tr_red={tr_mid}, "
            f"bot_g={bot_g_mid}, top_g={top_g_mid})"
        )
        t.lua("""
local sm = app.activeLayer
local ft = sm.properties("smart_object_frame_transforms")["0"]
local a = ft and ft[5] or sm.angle
assert(math.abs(a - 90) < 10, 'angle='..tostring(a))
""")

    add(1, "T1_rotate_handle_live_preview_mid_drag", "main", t1_rotate_mid_drag)

    def t1_scale_mid_drag(t):
        acs = setup_host_with_so(t, fx["red"], x=12, y=12, zoom=4)
        x, y, w, h = acs["bounds"]  # 32x32
        sx, sy = x + w, y + h
        exp_rect = (x + w + 4, y + h + 4, 24, 24)

        before = snap(t, os.path.join(tmp_dir, "t1_scale_before.png"))
        assert count_pixels(before, exp_rect, is_red) == 0, "expanded region initially empty"

        t.call("mouse_down", x=sx, y=sy)
        try:
            t.move(x + w * 2, y + h * 2)  # drag corner outward
            t.sleep(140)
            mid = snap(t, os.path.join(tmp_dir, "t1_scale_mid.png"))
            exp_mid = count_pixels(mid, exp_rect, is_red)
        finally:
            t.call("mouse_up", x=x + w * 2, y=y + h * 2)
        t.sleep(80)

        assert exp_mid > 200, f"Scale handle mid-drag live preview missing (expanded_red={exp_mid})"
        t.lua("local c = app.activeLayer:cel(1); assert(c.image.width >= 14 and c.image.height >= 14)")

    add(1, "T1_scale_handle_live_preview_mid_drag", "main", t1_scale_mid_drag)

    def t1_handles_follow_preview(t):
        acs = setup_host_with_so(t, fx["red"], x=12, y=16, zoom=4)
        x, y, w, h = acs["bounds"]
        sc = acs["scale"]
        old_rx, old_ry = x + w // 2, y - 18 * sc
        old_sx, old_sy = x + w, y + h
        dx, dy = 80, 48
        new_rx, new_ry = old_rx + dx, old_ry + dy
        new_sx, new_sy = old_sx + dx, old_sy + dy

        before = snap(t, os.path.join(tmp_dir, "t1_hnd_before.png"))
        old_rbox = (old_rx - 7 * sc, old_ry - 7 * sc, 15 * sc, 15 * sc)
        new_rbox = (new_rx - 7 * sc, new_ry - 7 * sc, 15 * sc, 15 * sc)
        old_sbox = (old_sx, old_sy, 7 * sc, 7 * sc)
        new_sbox = (new_sx, new_sy, 7 * sc, 7 * sc)
        assert count_pixels(before, old_rbox, is_not_bg) >= 12, "initial rotate handle missing"
        assert count_pixels(before, new_rbox, is_not_bg) == 0, "target rotate handle box not clear"
        assert count_pixels(before, old_sbox, is_not_bg) >= 5, "initial scale handle missing"
        assert count_pixels(before, new_sbox, is_not_bg) == 0, "target scale handle box not clear"

        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "t1_hnd_mid.png"))
            old_r_mid = count_pixels(mid, old_rbox, is_not_bg)
            new_r_mid = count_pixels(mid, new_rbox, is_not_bg)
            old_s_mid = count_pixels(mid, old_sbox, is_not_bg)
            new_s_mid = count_pixels(mid, new_sbox, is_not_bg)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert old_r_mid <= 2 and new_r_mid >= 12, (
            f"Rotate handle did not follow live preview mid-drag (old={old_r_mid}, new={new_r_mid})"
        )
        assert old_s_mid == 0 and new_s_mid >= 5, (
            f"Scale handle did not follow live preview mid-drag (old={old_s_mid}, new={new_s_mid})"
        )

    add(1, "T1_live_handle_bounds_follow_preview_mid_drag", "main", t1_handles_follow_preview)

    def t1_preview_window_mid_drag(t):
        acs = setup_host_with_so(t, fx["red"], x=4, y=24, zoom=4, preview=True)
        pv = find_window(t, cls_substr="PreviewEditorWindow", text="Preview")
        assert pv is not None, "Preview window failed to open"
        pv_rect = pv["rect"]
        # Inner client area (skip border & titlebar scaled by UI scale)
        pv_sc = acs["scale"]
        pv_client = (pv_rect[0] + 4 * pv_sc, pv_rect[1] + 16 * pv_sc,
                     pv_rect[2] - 8 * pv_sc, pv_rect[3] - 20 * pv_sc)

        x, y, w, h = acs["bounds"]
        dx = 144  # +36 sprite px to the right (x=4 -> x=40) at zoom=4
        before = snap(t, os.path.join(tmp_dir, "t1_pv_before.png"))
        c_before = centroid(before, pv_client, is_red)
        assert c_before is not None and c_before[2] >= 16, f"Preview window missing red sprite before drag: {c_before}"
        h_before = crop_hash(before, pv_client)
        old_pv_box = (int(c_before[0]) - 6, int(c_before[1]) - 6, 12, 12)

        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy)
            t.sleep(150)
            mid = snap(t, os.path.join(tmp_dir, "t1_pv_mid.png"))
            c_mid = centroid(mid, pv_client, is_red)
            h_mid = crop_hash(mid, pv_client)
            old_pv_red = count_pixels(mid, old_pv_box, is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy)
        t.sleep(80)

        assert h_mid != h_before and c_mid is not None and c_mid[0] > c_before[0] + 12, (
            f"PreviewEditorWindow did not update live mid-drag (before={c_before}, mid={c_mid})"
        )
        assert old_pv_red == 0, f"PreviewEditorWindow left stale pixels at old pos (old_pv_red={old_pv_red})"
        assert c_before[2] * 0.75 <= c_mid[2] <= c_before[2] * 1.25, (
            f"PreviewEditorWindow pixel count mismatch mid-drag (before={c_before[2]}, mid={c_mid[2]})"
        )

    add(1, "T1_preview_editor_window_live_mid_drag", "main", t1_preview_window_mid_drag)

    def t1_undo_redo_single_step(t):
        acs = setup_host_with_so(t, fx["asym"], x=16, y=16, zoom=4)
        x, y, w, h = acs["bounds"]
        tr_lua = """
local function ftr(sm, f)
  local ft = sm.properties("smart_object_frame_transforms")[tostring(f - 1)]
  if ft then return {x=ft[1], y=ft[2], sx=ft[3], sy=ft[4], ang=ft[5]} end
  local tr = sm.transform
  return {x=tr.x, y=tr.y, sx=tr.scaleX, sy=tr.scaleY, ang=tr.angle}
end
"""
        # 1. Move
        t.drag(x + w // 2, y + h // 2, x + w // 2 + 40, y + h // 2 + 24)
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(t.x == 26 and t.y == 22, 'move x='..t.x)")
        t.key("z", mods="ctrl")
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(t.x == 16 and t.y == 16, 'Undo move failed')")
        t.key("y", mods="ctrl")
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(t.x == 26 and t.y == 22, 'Redo move failed')")

        # 2. Rotate
        acs2 = t.call("active_cel_screen")
        sc2 = acs2["scale"]
        rx, ry = acs2["bounds"][0] + acs2["bounds"][2] // 2, acs2["bounds"][1] - 18 * sc2
        t.drag(rx, ry, acs2["bounds"][0] + acs2["bounds"][2] + 24, acs2["bounds"][1] + acs2["bounds"][3] // 2)
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(math.abs(t.ang - 90) < 10, 'rot='..t.ang)")
        t.key("z", mods="ctrl")
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(math.abs(t.ang) < 1e-3, 'Undo rotate failed')")
        t.key("y", mods="ctrl")
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(math.abs(t.ang - 90) < 10, 'Redo rotate failed')")

        # 3. Scale
        acs3 = t.call("active_cel_screen")
        bx, by, bw, bh = acs3["bounds"]
        t.drag(bx + bw, by + bh, bx + bw + 32, by + bh + 32)
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(t.sx > 1.2 and t.sy > 1.2, 'sx='..t.sx)")
        t.key("z", mods="ctrl")
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(math.abs(t.sx - 1.0) < 0.05, 'Undo scale failed')")
        t.key("y", mods="ctrl")
        t.sleep(60)
        t.lua(tr_lua + "local t = ftr(app.activeLayer, 1); assert(t.sx > 1.2, 'Redo scale failed')")

    add(1, "T1_single_step_undo_redo", "main", t1_undo_redo_single_step)

    # --- TIER 2 (>= 6 tests) ---

    def t2_zero_delta_noop(t):
        acs = setup_host_with_so(t, fx["red"], x=16, y=16, zoom=4)
        x, y, w, h = acs["bounds"]
        sc = acs["scale"]
        before = snap(t, os.path.join(tmp_dir, "t2_zero_before.png"))
        # Zero-delta click on Move, Rotate, Scale
        t.drag(x + w // 2, y + h // 2, x + w // 2, y + h // 2, steps=2)
        t.drag(x + w // 2, y - 18 * sc, x + w // 2, y - 18 * sc, steps=2)
        t.drag(x + w, y + h, x + w, y + h, steps=2)
        t.sleep(80)
        after = snap(t, os.path.join(tmp_dir, "t2_zero_after.png"))
        t.lua("""
local tr = app.activeLayer.transform
assert(tr.x == 16 and tr.y == 16, 'pos changed on zero-delta')
assert(math.abs(tr.angle) < 1e-3, 'angle changed on zero-delta')
assert(math.abs(tr.scaleX - 1.0) < 1e-3 and math.abs(tr.scaleY - 1.0) < 1e-3, 'scale changed on zero-delta')
""")
        assert count_pixels(after, (x, y, w, h), is_red) == count_pixels(before, (x, y, w, h), is_red)

    add(2, "T2_zero_delta_drag_noop", "main", t2_zero_delta_noop)

    def t2_esc_cancel_mid_drag(t):
        acs = setup_host_with_so(t, fx["asym"], x=16, y=16, zoom=4)
        x, y, w, h = acs["bounds"]
        sc = acs["scale"]
        dx, dy = 80, 48
        cx, cy = x + w // 2, y + h // 2
        tl_rect = (x, y, w // 2, h // 2)
        tr_rect = (x + w // 2, y, w // 2, h // 2)

        before = snap(t, os.path.join(tmp_dir, "t2_esc_before.png"))
        assert count_pixels(before, tl_rect, is_red) > 100, "initial TL red marker missing"
        assert count_pixels(before, tr_rect, is_red) == 0, "initial TR unexpectedly red"

        # 1. Esc cancel mid-Move
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "t2_esc_mv_mid.png"))
            old_r = count_pixels(mid, (x, y, w, h), is_red)
            new_r = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
            new_g = count_pixels(mid, (x + dx, y + dy, w, h), is_green)
            t.key("esc")
            t.sleep(100)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert old_r == 0 and new_r > 100 and new_g > 300, (
            f"live preview did not shift before Esc (old_r={old_r}, new_r={new_r}, new_g={new_g})"
        )
        restored = snap(t, os.path.join(tmp_dir, "t2_esc_restored.png"))
        assert count_pixels(restored, tl_rect, is_red) > 100, "Esc did not restore original pixels"
        assert count_pixels(restored, (x + dx, y + dy, w, h), is_red) == 0, "Esc left stale shifted pixels"
        t.lua("local tr = app.activeLayer.transform; assert(tr.x == 16 and tr.y == 16, 'Esc mutated transform')")

        # 2. Esc cancel mid-Rotate (capture & assert mid-drag rotation BEFORE pressing Esc)
        rx, ry = x + w // 2, y - 18 * sc
        t.move(rx, ry)
        t.call("mouse_down", x=rx, y=ry)
        try:
            t.move(x + w + 28, y + h // 2)
            t.sleep(140)
            mid_rot = snap(t, os.path.join(tmp_dir, "t2_esc_rot_mid.png"))
            tl_rot = count_pixels(mid_rot, tl_rect, is_red)
            tr_rot = count_pixels(mid_rot, tr_rect, is_red)
            t.key("esc")
            t.sleep(100)
        finally:
            t.call("mouse_up", x=x + w + 28, y=y + h // 2)
        t.sleep(80)

        assert tl_rot < 20 and tr_rot > 80, (
            f"Rotate mid-drag live preview missing before Esc (tl_rot={tl_rot}, tr_rot={tr_rot})"
        )
        rot_restored = snap(t, os.path.join(tmp_dir, "t2_esc_rot_restored.png"))
        assert count_pixels(rot_restored, tl_rect, is_red) > 100 and count_pixels(rot_restored, tr_rect, is_red) == 0, (
            "Esc did not restore pre-rotate pixels"
        )
        t.lua("assert(math.abs(app.activeLayer.angle) < 1e-3, 'Esc rotate mutated angle')")

    add(2, "T2_esc_cancel_mid_drag", "main", t2_esc_cancel_mid_drag)

    def t2_zoom_levels(t):
        # 200% zoom = 2 (use 16x16 cel -> 32x32 UI px so center is clear of 9*guiscale() Scale handle)
        acs2 = setup_host_with_so(t, fx["red16"], x=12, y=12, zoom=2)
        x, y, w, h = acs2["bounds"]  # 32x32
        dx, dy = 40, 28  # +20, +14 sprite px at zoom=2
        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid2 = snap(t, os.path.join(tmp_dir, "t2_z2_mid.png"))
            old2 = count_pixels(mid2, (x, y, w, h), is_red)
            new2 = count_pixels(mid2, (x + dx, y + dy, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        assert old2 < 20 and new2 > 700, f"200% zoom live preview failed (old={old2}, new={new2})"

        # 1600% zoom = 16
        acs16 = setup_host_with_so(t, fx["red"], x=24, y=24, zoom=16)
        x, y, w, h = acs16["bounds"]  # 128x128
        dx16, dy16 = 64, 48  # +4, +3 sprite px at zoom=16
        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx16, cy + dy16)
            t.sleep(130)
            mid16 = snap(t, os.path.join(tmp_dir, "t2_z16_mid.png"))
            old_strip = count_pixels(mid16, (x, y, 48, 36), is_red)
            new_strip = count_pixels(mid16, (x + w, y + h, 48, 36), is_red)
        finally:
            t.call("mouse_up", x=cx + dx16, y=cy + dy16)
        assert old_strip == 0 and new_strip > 800, (
            f"1600% zoom live preview failed (old_strip={old_strip}, new_strip={new_strip})"
        )

    add(2, "T2_zoom_levels_200_and_1600", "main", t2_zoom_levels)

    def t2_locked_hidden_group_refuses(t):
        for mode in ("locked", "hidden", "locked_group"):
            acs = setup_host_with_so(t, fx["red"], x=16, y=16, zoom=4)
            x, y, w, h = acs["bounds"]
            sc = acs["scale"]
            rx, ry = x + w // 2, y - 18 * sc
            sx, sy = x + w, y + h
            rot_box = (rx - 7 * sc, ry - 7 * sc, 15 * sc, 15 * sc)
            scl_outer_box = (sx, sy, 7 * sc, 7 * sc)

            # Unlocked baseline: both Rotate and Scale handles are rendered
            base_snap = snap(t, os.path.join(tmp_dir, f"t2_{mode}_base.png"))
            assert count_pixels(base_snap, rot_box, is_not_bg) >= 12, f"{mode}: baseline rotate handle missing"
            assert count_pixels(base_snap, scl_outer_box, is_not_bg) >= 5, f"{mode}: baseline scale handle missing"

            if mode == "locked":
                t.lua("app.activeLayer.isEditable = false")
            elif mode == "hidden":
                t.lua("app.activeLayer.isVisible = false")
            else:
                t.lua("""
local spr = app.activeSprite
local sm = app.activeLayer
local grp = spr:newGroup()
sm.parent = grp
grp.isEditable = false
app.activeLayer = sm
""")
            t.lua("app.refresh()")
            t.sleep(80)

            # Verify handles are genuinely hidden when protected
            prot_snap = snap(t, os.path.join(tmp_dir, f"t2_{mode}_prot.png"))
            rot_px = count_pixels(prot_snap, rot_box, is_not_bg)
            scl_px = count_pixels(prot_snap, scl_outer_box, is_not_bg)
            assert rot_px == 0 and scl_px == 0, (
                f"{mode}: handles still visible when protected (rot_px={rot_px}, scl_px={scl_px})"
            )

            canvas_check = (x - 8 * sc, y - 28 * sc, w * 3, h * 3)
            prot_hash = crop_hash(prot_snap, canvas_check)

            # 1. Attempt Rotate handle drag -> verify zero mid-drag leak
            t.move(rx, ry)
            t.call("mouse_down", x=rx, y=ry)
            try:
                t.move(x + w + 28, y + h // 2)
                t.sleep(100)
                mid_rot = snap(t, os.path.join(tmp_dir, f"t2_{mode}_mid_rot.png"))
                rot_hash = crop_hash(mid_rot, canvas_check)
            finally:
                t.call("mouse_up", x=x + w + 28, y=y + h // 2)
            assert rot_hash == prot_hash, f"{mode}: Rotate handle drag leaked preview pixels mid-drag"

            # 2. Attempt Scale handle drag -> verify zero mid-drag leak
            t.move(sx, sy)
            t.call("mouse_down", x=sx, y=sy)
            try:
                t.move(x + w * 2, y + h * 2)
                t.sleep(100)
                mid_scl = snap(t, os.path.join(tmp_dir, f"t2_{mode}_mid_scl.png"))
                scl_leak = count_pixels(mid_scl, (x + w + 2, y + h + 2, 24, 24), is_red)
                scl_hash = crop_hash(mid_scl, canvas_check)
            finally:
                t.call("mouse_up", x=x + w * 2, y=y + h * 2)
            assert scl_leak == 0 and scl_hash == prot_hash, (
                f"{mode}: Scale handle drag leaked preview pixels mid-drag (scl_leak={scl_leak})"
            )

            # 3. Attempt Move cel body drag -> verify zero mid-drag leak
            cx, cy = x + w // 2, y + h // 2
            dx, dy = 48, 32
            t.move(cx, cy)
            t.call("mouse_down", x=cx, y=cy)
            try:
                t.move(cx + dx, cy + dy)
                t.sleep(100)
                mid_mv = snap(t, os.path.join(tmp_dir, f"t2_{mode}_mid_mv.png"))
                mv_leak = count_pixels(mid_mv, (x + dx, y + dy, w, h), is_red)
            finally:
                t.call("mouse_up", x=cx + dx, y=cy + dy)
            assert mv_leak == 0, f"{mode}: Move drag leaked preview pixels mid-drag (mv_leak={mv_leak})"

            t.sleep(60)
            t.lua("""
local sm = app.activeLayer
local tr = sm.transform
assert(tr.x == 16 and tr.y == 16 and math.abs(tr.angle) < 1e-3
  and math.abs(tr.scaleX - 1.0) < 1e-3 and math.abs(tr.scaleY - 1.0) < 1e-3,
  'mutated protected SO: '..tr.x..','..tr.y..','..tr.angle)
assert(sm:cel(1).position.x == 16 and sm:cel(1).position.y == 16, 'cel position mutated')
""")

    add(2, "T2_locked_hidden_group_refuses_handle_drag", "main", t2_locked_hidden_group_refuses)

    def t2_preflipped_prerotated_mid_drag(t):
        acs0 = setup_host_with_so(t, fx["asym"], x=12, y=12, zoom=4)
        t.lua("app.activeLayer:setTransform(12, 12, 1.0, 1.0, 90, true, false, 0.5, 0.5)")
        t.sleep(100)
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 80, 48

        before = snap(t, os.path.join(tmp_dir, "t2_pre_before.png"))
        assert count_pixels(before, (x, y, w, h), is_red) > 80, "pre-transformed red marker missing"
        assert count_pixels(before, (x + dx, y + dy, w, h), is_red) == 0, "target not clear"

        cx, cy = x + w // 2, y + h // 2
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid = snap(t, os.path.join(tmp_dir, "t2_pre_mid.png"))
            old_r = count_pixels(mid, (x, y, w, h), is_red)
            new_r = count_pixels(mid, (x + dx, y + dy, w, h), is_red)
            new_g = count_pixels(mid, (x + dx, y + dy, w, h), is_green)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)

        assert old_r < 15 and new_r > 80 and new_g > 200, (
            f"Pre-flipped/rotated mid-drag failed (old_r={old_r}, new_r={new_r}, new_g={new_g})"
        )
        t.lua("""
local sm = app.activeLayer
local ft = sm.properties("smart_object_frame_transforms")["0"]
local x = ft and ft[1] or sm.transform.x
local y = ft and ft[2] or sm.transform.y
local ang = ft and ft[5] or sm.angle
local fh_raw = ft and ft[6] or sm.flipH
local fh = (fh_raw == true) or (type(fh_raw) == "number" and fh_raw ~= 0)
assert(fh and math.abs(ang - 90) < 1e-3, 'flipH/angle lost')
assert(x == 32 and y == 24, 'pos='..x..','..y)
""")

    add(2, "T2_preflipped_prerotated_so_mid_drag", "main", t2_preflipped_prerotated_mid_drag)

    def t2_onionskin_no_leak(t):
        # 2-frame SO: Frame 1 = blue, Frame 2 = red. Frame 2 dragged right; Frame 1 blue onionskin must remain at old rect with 0 active red
        acs = setup_host_with_so(t, fx["frames2"], x=12, y=20, zoom=4, frames=2)
        t.lua("""
app.activeFrame = 2
app.command.ShowOnionSkin()
local p = app.preferences.document(app.activeSprite).onionskin
p.active = true
p.prev_frames = 1
p.next_frames = 0
""")
        t.sleep(100)
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx = 64  # +16 sprite px at zoom=4

        before = snap(t, os.path.join(tmp_dir, "t2_onion_before.png"))
        assert count_pixels(before, (x, y, w, h), is_red) > 1800, "Frame 2 active red missing before drag"

        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy)
            t.sleep(140)
            mid = snap(t, os.path.join(tmp_dir, "t2_onion_mid.png"))
            old_opaque_red = count_pixels(mid, (x, y, w, h), is_red)
            old_leak_red = count_pixels(mid, (x, y, w, h), is_onionskin_red)
            ghost_blue = count_pixels(mid, (x, y, w, h), is_onionskin_blue)
            active_red = count_pixels(mid, (x + dx, y, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy)
        t.sleep(80)

        assert old_opaque_red == 0, f"Active frame 2 opaque red remained in old rect ({old_opaque_red})"
        assert old_leak_red == 0, f"Red preview leaked onto onionskin old rect ({old_leak_red})"
        assert ghost_blue > 1000, f"Onionskin frame 1 blue ghost missing ({ghost_blue})"
        assert active_red > 1800, f"Active frame 2 live preview missing at new location ({active_red})"

    add(2, "T2_onionskin_enabled_no_leak", "main", t2_onionskin_no_leak)

    # --- TIER 3 (>= 2 tests) ---

    def t3_combo_zoom1600_preview_onionskin(t):
        # 2-frame SO: frame 1 blue, frame 2 red; zoom=16 (1600%), Preview window open, Onionskin active
        acs = setup_host_with_so(t, fx["frames2"], x=16, y=20, zoom=16, frames=2, preview=True)
        pv = find_window(t, cls_substr="PreviewEditorWindow", text="Preview")
        assert pv is not None, "Preview window missing"

        t.lua("""
app.activeFrame = 2
local p = app.preferences.document(app.activeSprite).onionskin
p.active = true
p.prev_frames = 1
p.next_frames = 0
""")
        t.sleep(120)
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        pv_sc = acs["scale"]
        pv_client = (pv["rect"][0] + 4 * pv_sc, pv["rect"][1] + 16 * pv_sc,
                     pv["rect"][2] - 8 * pv_sc, pv["rect"][3] - 20 * pv_sc)
        dx = 160  # +10 sprite px right at zoom=16
        before = snap(t, os.path.join(tmp_dir, "t3_c1_before.png"))
        pv_hash_before = crop_hash(before, pv_client)
        pv_c_before = centroid(before, pv_client, is_red)
        assert pv_c_before is not None and pv_c_before[2] >= 50, f"Preview window missing red before drag: {pv_c_before}"

        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy)
            t.sleep(150)
            mid = snap(t, os.path.join(tmp_dir, "t3_c1_mid.png"))
            pv_hash_mid = crop_hash(mid, pv_client)
            pv_c_mid = centroid(mid, pv_client, is_red)
            pv_old_strip = count_pixels(mid, (int(pv_c_before[0]) - 6, int(pv_c_before[1]) - 6, 6, 12), is_red)
            ghost_blue = count_pixels(mid, (x, y, 80, 64), is_onionskin_blue)
            active_red = count_pixels(mid, (x + dx, y, 80, 64), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy)

        assert active_red > 1000, f"1600% zoom red mid-drag missing ({active_red})"
        assert ghost_blue > 500, f"Blue onionskin ghost leaked/missing ({ghost_blue})"
        assert pv_hash_mid != pv_hash_before and pv_c_mid is not None, "PreviewEditorWindow did not update"
        assert pv_c_mid[0] > pv_c_before[0] + 5 and pv_c_mid[2] >= pv_c_before[2] * 0.7, (
            f"PreviewEditorWindow centroid did not shift cleanly (before={pv_c_before}, mid={pv_c_mid})"
        )
        assert pv_old_strip == 0, f"PreviewEditorWindow left stale red in old left strip ({pv_old_strip})"

    add(3, "T3_live_preview_zoom1600_preview_window_onionskin", "main", t3_combo_zoom1600_preview_onionskin)

    def t3_tag_states_esc_redrag_save_reload(t):
        t.lua(f"""
for _, sp in ipairs(app.sprites) do
  if sp.filename:find("t3_host") then
    app.activeSprite = sp
    break
  end
end
app.activeLayer = app.activeSprite.layers[2]
app.activeLayer.smartObjectAnimationStates = "1=Idle;2=Attack"
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        t.sleep(100)
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 48, 32  # +12, +8 sprite px at zoom=4
        cx, cy = x + w // 2, y + h // 2

        # Drag -> verify mid-drag -> Esc cancel
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid1 = snap(t, os.path.join(tmp_dir, "t3_c2_mid1.png"))
            assert count_pixels(mid1, (x + dx, y + dy, w, h), is_red) > 500, "First drag live preview missing"
            t.key("esc")
            t.sleep(80)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(80)
        t.lua("""
local tr = app.activeLayer.properties("smart_object_frame_transforms")["1"]
assert(tr == nil or (tr[1] == 12 and tr[2] == 12), 'Esc left dirty frame 2 transform')
""")

        # Re-drag and commit + Ctrl+S
        t.move(cx, cy)
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid2 = snap(t, os.path.join(tmp_dir, "t3_c2_mid2.png"))
            assert count_pixels(mid2, (x + dx, y + dy, w, h), is_red) > 500, "Re-drag live preview missing"
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        t.sleep(100)
        t.key("s", mods="ctrl")
        t.sleep(250)

    add(3, "T3_live_preview_tag_states_esc_redrag_save_reload", "file:t3_host", t3_tag_states_esc_redrag_save_reload)

    # --- TIER 4 (>= 1 test) ---

    def t4_rig_positioning_workflow(t):
        t.lua(f"""
for _, sp in ipairs(app.sprites) do
  if sp.filename:find("t4_rig_host") then
    app.activeSprite = sp
    break
  end
end
app.activeLayer = app.activeSprite.layers[3]
assert(app.activeLayer.isSmartObject, "Head SO not active")
app.activeLayer.smartObjectAnimationStates = "1=Idle;2=Attack"
app.activeFrame = 2
app.editor.zoom = 4
app.activeTool = "move"
""")
        ensure_preview_open(t, False)
        t.sleep(100)

        # Step 1: Move Head SO on frame 2 from (8,8) toward (24,14) verifying mid-drag alignment
        acs = t.call("active_cel_screen")
        x, y, w, h = acs["bounds"]
        dx, dy = 64, 24  # +16, +6 sprite px -> (24, 14) at zoom=4
        cx, cy = x + w // 2, y + h // 2
        t.call("mouse_down", x=cx, y=cy)
        try:
            t.move(cx + dx, cy + dy)
            t.sleep(130)
            mid_mv = snap(t, os.path.join(tmp_dir, "t4_mv_mid.png"))
            mv_old = count_pixels(mid_mv, (x, y, w, h), is_red)
            mv_new = count_pixels(mid_mv, (x + dx, y + dy, w, h), is_red)
        finally:
            t.call("mouse_up", x=cx + dx, y=cy + dy)
        assert mv_old < 20 and mv_new > 500, f"Rig Move mid-drag preview missing (old={mv_old}, new={mv_new})"
        t.sleep(80)

        # Step 2: Scale Head SO outward verifying mid-drag expansion
        acs2 = t.call("active_cel_screen")
        x2, y2, w2, h2 = acs2["bounds"]
        t.call("mouse_down", x=x2 + w2, y=y2 + h2)
        try:
            t.move(x2 + w2 + 24, y2 + h2 + 24)
            t.sleep(130)
            mid_sc = snap(t, os.path.join(tmp_dir, "t4_sc_mid.png"))
            sc_exp = count_pixels(mid_sc, (x2 + w2 + 2, y2 + h2 + 2, 20, 20), is_red)
        finally:
            t.call("mouse_up", x=x2 + w2 + 24, y=y2 + h2 + 24)
        assert sc_exp > 80, f"Rig Scale mid-drag preview missing (sc_exp={sc_exp})"
        t.sleep(80)

        # Step 3: Accidental over-rotation -> verify mid-drag yellow TL->TR -> Esc cancel
        acs3 = t.call("active_cel_screen")
        x3, y3, w3, h3 = acs3["bounds"]
        sc3 = acs3["scale"]
        rx3, ry3 = x3 + w3 // 2, y3 - 18 * sc3
        tl3 = (x3, y3, w3 // 2, h3 // 2)
        tr3 = (x3 + w3 // 2, y3 - 16, w3 // 2 + 16, h3 // 2 + 24)
        end3_x, end3_y = x3 + w3 + 24, y3 + h3 + 48
        before_s3 = snap(t, os.path.join(tmp_dir, "t4_s3_before.png"))
        assert count_pixels(before_s3, tl3, is_yellow) > 400, "Rig Step 3 yellow marker missing in TL"
        assert count_pixels(before_s3, tr3, is_yellow) == 0, "Rig Step 3 TR unexpectedly yellow"

        t.call("mouse_down", x=rx3, y=ry3)
        try:
            t.move(end3_x, end3_y)
            t.sleep(140)
            mid_s3 = snap(t, os.path.join(tmp_dir, "t4_s3_mid.png"))
            s3_tl = count_pixels(mid_s3, tl3, is_yellow)
            s3_tr = count_pixels(mid_s3, tr3, is_yellow)
            t.key("esc")
            t.sleep(80)
        finally:
            t.call("mouse_up", x=end3_x, y=end3_y)
        assert s3_tl < 80 and s3_tr > 200, (
            f"Rig Step 3 Rotate mid-drag missing before Esc (tl_yellow={s3_tl}, tr_yellow={s3_tr})"
        )
        t.sleep(80)
        after_s3 = snap(t, os.path.join(tmp_dir, "t4_s3_after.png"))
        assert count_pixels(after_s3, tl3, is_yellow) > 400 and count_pixels(after_s3, tr3, is_yellow) == 0, (
            "Rig Step 3 Esc did not restore yellow marker to TL"
        )
        t.lua("""
local tr = app.activeLayer.properties("smart_object_frame_transforms")["1"]
assert(tr and math.abs(tr[5]) < 1e-3, 'Esc did not restore frame 2 angle before final rotate')
""")

        # Step 4: Clean Rotate drag (~90 deg CW) -> verify yellow marker TL->TR mid-drag -> commit -> Ctrl+S
        acs4 = t.call("active_cel_screen")
        x4, y4, w4, h4 = acs4["bounds"]
        sc4 = acs4["scale"]
        rx4, ry4 = x4 + w4 // 2, y4 - 18 * sc4
        tl4 = (x4, y4, w4 // 2, h4 // 2)
        tr4 = (x4 + w4 // 2, y4 - 16, w4 // 2 + 16, h4 // 2 + 24)
        end4_x, end4_y = x4 + w4 + 24, y4 + h4 + 48
        t.call("mouse_down", x=rx4, y=ry4)
        try:
            t.move(end4_x, end4_y)
            t.sleep(140)
            mid_rt = snap(t, os.path.join(tmp_dir, "t4_rt_mid.png"))
            rt_tl = count_pixels(mid_rt, tl4, is_yellow)
            rt_tr = count_pixels(mid_rt, tr4, is_yellow)
        finally:
            t.call("mouse_up", x=end4_x, y=end4_y)
        assert rt_tl < 80 and rt_tr > 200, (
            f"Rig Rotate mid-drag missing (tl_yellow={rt_tl}, tr_yellow={rt_tr})"
        )
        t.sleep(100)
        t.key("s", mods="ctrl")
        t.sleep(250)

    add(4, "T4_game_sprite_rig_positioning", "file:t4_host", t4_rig_positioning_workflow)

    return tests


def verify_saved_files(exe, fx, ran_names, workdir):
    checks = []
    if "T3_live_preview_tag_states_esc_redrag_save_reload" in ran_names:
        checks.append(f"""
local s3 = Sprite{{ fromFile = {json.dumps(fx["t3_host"])} }}
local sm3 = s3.layers[2]
assert(sm3.smartObjectAnimationStates == "1=Idle;2=Attack", "T3 states lost on reload")
local tr1 = sm3.properties("smart_object_frame_transforms")["0"]
local tr2 = sm3.properties("smart_object_frame_transforms")["1"]
assert(tr2 and tr2[1] == 24 and tr2[2] == 20, "T3 frame 2 moved pos not persisted")
assert(tr1 == nil or (tr1[1] == 12 and tr1[2] == 12), "T3 frame 1 pos corrupted")
s3:close()
""")
    if "T4_game_sprite_rig_positioning" in ran_names:
        checks.append(f"""
local s4 = Sprite{{ fromFile = {json.dumps(fx["t4_host"])} }}
local body = s4.layers[2]
local head = s4.layers[3]
assert(body.name == "Body" and head.name == "Head", "T4 layers missing")
assert(head.smartObjectAnimationStates == "1=Idle;2=Attack", "T4 states lost")
local tr1 = head.properties("smart_object_frame_transforms")["0"]
local tr2 = head.properties("smart_object_frame_transforms")["1"]
assert(tr1 == nil or (tr1[1] == 8 and tr1[2] == 8 and math.abs(tr1[5]) < 1e-3), "T4 frame 1 modified")
assert(tr2 and tr2[1] ~= 8 and tr2[3] > 1.1 and math.abs(tr2[5]) > 20, "T4 frame 2 rig transform lost")
s4:close()
""")
    if not checks:
        return
    p = os.path.join(workdir, "verify_saved.lua")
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
    tmp_dir = tempfile.mkdtemp(prefix="ase_live_e2e_")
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
