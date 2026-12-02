"""M2 UI tests for Feature F5 (multi-cel canvas Move) and Feature F6 (multi-cel SO Rotate/Scale)."""
import json
import os
import struct
import subprocess
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402


def read_png(path):
    """Minimal PNG reader (8-bit RGB/RGBA, non-interlaced): returns (w, h, bpp, rows)."""
    with open(path, "rb") as f:
        data = f.read()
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


def count_color_pixels(png, rect, scale, predicate):
    w, h, bpp, rows = png
    if rect[0] * scale >= w:
        scale = 1
    x0, y0, rw, rh = [int(v * scale) for v in rect]
    n = 0
    for y in range(max(0, y0), min(h, y0 + rh)):
        row = rows[y]
        for x in range(max(0, x0), min(w, x0 + rw)):
            r, g, b = row[x * bpp], row[x * bpp + 1], row[x * bpp + 2]
            if predicate(r, g, b):
                n += 1
    return n


def is_red(r, g, b):
    return r > 170 and r - g > 80 and r - b > 80


def is_blue(r, g, b):
    return b > 170 and b - r > 80 and b - g > 80


def is_green(r, g, b):
    return g > 170 and g - r > 80 and g - b > 80


def make_source_sprite(exe, env, path, w, h, r, g, b):
    script = path + ".setup.lua"
    with open(script, "w") as f:
        f.write("""
local s = Sprite(%d, %d)
local img = Image(%d, %d)
img:clear(Color{r=%d, g=%d, b=%d, a=255})
s:newCel(s.layers[1], 1, img)
s:saveAs(%s)
""" % (w, h, w, h, r, g, b, json.dumps(path)))
    subprocess.run([exe, "-b", "--script", script], env=env, check=True)


def run_interactive_suite(exe):
    with UiTest(exe=exe, timeout=120) as t:
        env = dict(os.environ, ASEPRITE_USER_FOLDER=t.user_dir)
        red_src = os.path.join(t.workdir, "src_red.aseprite").replace("\\", "/")
        blue_src = os.path.join(t.workdir, "src_blue.aseprite").replace("\\", "/")
        make_source_sprite(exe, env, red_src, 2, 6, 255, 0, 0)
        make_source_sprite(exe, env, blue_src, 2, 6, 0, 0, 255)

        # =====================================================================
        # 1. F5 Multi-frame SO Move (linked initial state -> subset [2, 3])
        #    with Onionskin isolation & Refresh persistence & 1-step Undo/Redo
        # =====================================================================
        t.lua("""
local h = Sprite(32, 32)
h:newEmptyFrame(2)
h:newEmptyFrame(3)
h:newEmptyFrame(4)
app.activeFrame = 1
app.command.PlaceSmartObject{filename=%s, ui=false}
app.activeTool = 'move'
app.editor.zoom = 8
local pref = app.preferences.document(h)
pref.onionskin.active = true
pref.onionskin.prev_frames = 1
pref.onionskin.next_frames = 0
pref.onionskin.opacity_base = 220
app.command.Timeline{open=true}
app.activeFrame = 2
app.range:clear()
app.range.layers = { app.activeLayer }
app.range.frames = { 2, 3 }
""" % json.dumps(red_src))
        t.sleep(200)

        info = t.call("active_cel_screen")
        x, y, w, h = info["bounds"]
        scale = info["scale"]
        dx_px, dy_px = w * 3, h
        orig_rect = [x, y, w, h]
        target_rect = [x + dx_px, y + dy_px, w, h]

        t.call("mouse_down", x=x + w // 2, y=y + h // 2)
        t.move(x + w // 2 + dx_px, y + h // 2 + dy_px)
        t.sleep(80)

        p_onion = os.path.join(t.workdir, "m2_f5_onion.png")
        res = t.screenshot(p_onion)
        png_scale = (res or {}).get("scale", scale) if isinstance(res, dict) else scale
        png_onion = read_png(p_onion)
        assert count_color_pixels(png_onion, target_rect, png_scale, is_red) > 20, \
            "expected moved SO live preview mid-drag"
        assert count_color_pixels(png_onion, orig_rect, png_scale, is_red) > 10, \
            "expected unselected linked frame 1 onionskin ghost to remain at original position"
        assert t.call("active_cel_screen")["bounds"] == [x, y, w, h], \
            "underlying Doc cel must not mutate mid-drag"

        t.call("mouse_up", x=x + w // 2 + dx_px, y=y + h // 2 + dy_px)
        t.sleep(100)

        t.lua("""
local so = app.activeLayer
local p1 = so:cel(1).position
local p2 = so:cel(2).position
local p3 = so:cel(3).position
local p4 = so:cel(4).position
assert(p1.x == 15 and p1.y == 13, "frame 1 should remain at (15,13)")
assert(p2.x > 15 and p2.y > 13, "frame 2 should move")
assert(p3.x == p2.x and p3.y == p2.y, "frame 3 should move identically")
assert(p4.x == 15 and p4.y == 13, "frame 4 should remain at (15,13)")
app.command.RefreshSmartObject()
assert(so:cel(2).position.x == p2.x and so:cel(3).position.x == p3.x,
  "RefreshSmartObject must not snap moved SO frames back")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local so = app.activeLayer
assert(so:cel(2).position.x == 15 and so:cel(2).position.y == 13)
assert(so:cel(3).position.x == 15 and so:cel(3).position.y == 13)
""")
        t.key("y", mods="ctrl")
        t.sleep(100)
        t.lua("""
local so = app.activeLayer
assert(so:cel(2).position.x > 15 and so:cel(3).position.x > 15)
""")
        print("PASS 1: F5 multi-frame SO move with onionskin isolation & Undo/Redo")

        # =====================================================================
        # 2. F5 Zero-delta click & Esc cancel (0 undo entries)
        # =====================================================================
        t.lua("""
local pref = app.preferences.document(app.activeSprite)
pref.onionskin.active = false
app.activeFrame = 2
app.range:clear()
app.range.layers = { app.activeLayer }
app.range.frames = { 2, 3 }
""")
        t.sleep(100)
        info = t.call("active_cel_screen")
        x, y, w, h = info["bounds"]
        pos_before = t.lua("local p = app.activeLayer:cel(2).position; print(p.x..','..p.y)").strip()

        # Zero-delta click
        t.call("mouse_down", x=x + w // 2, y=y + h // 2)
        t.call("mouse_up", x=x + w // 2, y=y + h // 2)
        t.sleep(80)
        t.lua("assert(app.activeLayer:cel(2).position.x > 15)")

        # Undo the earlier move; if zero-delta added an entry, this wouldn't return to (15,13)!
        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("assert(app.activeLayer:cel(2).position.x == 15 and app.activeLayer:cel(3).position.x == 15, 'zero-delta must not add undo entry')")

        # Esc mid-drag cancel must leave Redo stack intact
        info = t.call("active_cel_screen")
        x, y, w, h = info["bounds"]
        t.call("mouse_down", x=x + w // 2, y=y + h // 2)
        t.move(x + w // 2 + w * 2, y + h // 2 + h)
        t.sleep(80)
        p_esc = os.path.join(t.workdir, "m2_f5_esc.png")
        t.screenshot(p_esc)
        assert count_color_pixels(read_png(p_esc), [x + w * 2, y + h, w, h], png_scale, is_red) > 15
        t.key("esc")
        t.call("mouse_up", x=x + w // 2 + w * 2, y=y + h // 2 + h)
        t.sleep(100)
        t.lua("assert(app.activeLayer:cel(2).position.x == 15 and app.activeLayer:cel(3).position.x == 15)")
        t.key("y", mods="ctrl")
        t.sleep(100)
        t.lua("assert(app.activeLayer:cel(2).position.x > 15, 'Esc cancel must preserve Redo stack')")
        print("PASS 2: F5 zero-delta & Esc cancel")

        # =====================================================================
        # 3. F5 Mixed Normal (linked) + SO + Locked Group / Hidden / Bg active
        # =====================================================================
        t.lua("""
local s = Sprite(32, 32)
s:newEmptyFrame(2)
s:newEmptyFrame(3)
local bg = s.layers[1]
bg.name = "Bg"
app.command.BackgroundFromLayer()

local norm = s:newLayer()
norm.name = "NormLinked"
local gimg = Image(2, 2)
gimg:clear(Color{r=0, g=255, b=0, a=255})
local c1 = s:newCel(norm, 1, gimg, Point(2, 2))
s:newCel(norm, 2, c1.image, Point(2, 2))
app.activeLayer = norm
app.activeFrame = 1
app.command.Timeline{open=true}
app.range:clear()
app.range.layers = { norm }
app.range.frames = { 1, 2 }
app.command.LinkCels()

app.activeFrame = 1
app.command.PlaceSmartObject{filename=%s, ui=false}
local so = app.activeLayer
so.name = "SO"

local hid = s:newLayer()
hid.name = "Hidden"
local himg = Image(2, 2)
himg:clear(Color{r=255, g=255, b=0, a=255})
s:newCel(hid, 1, himg, Point(1, 1))
hid.isVisible = false

local grp = s:newGroup()
grp.name = "LockedGrp"
local child = s:newLayer()
child.name = "Child"
child.parent = grp
s:newCel(child, 1, himg, Point(1, 1))
child.isVisible = true
child.isEditable = true
grp.isEditable = false

app.activeTool = 'move'
app.editor.zoom = 8
app.activeFrame = 1
app.activeLayer = norm
""" % json.dumps(red_src))
        t.sleep(150)

        # Read NormLinked bounds first, then set activeLayer=LockedGrp/Child and set range
        info = t.call("active_cel_screen")
        nx, ny, nw, nh = info["bounds"]
        t.lua("""
local s = app.activeSprite
local bg = s.layers[1]
local norm = s.layers[2]
local so = s.layers[3]
local hid = s.layers[4]
local child = s.layers[5].layers[1]
app.activeLayer = child
app.range:clear()
app.range.layers = { bg, norm, so, hid, child }
app.range.frames = { 1, 2 }
""")
        t.sleep(80)
        t.drag(nx + nw // 2, ny + nh // 2, nx + nw // 2 + nw * 2, ny + nh // 2 + nh * 2)
        t.sleep(100)

        t.lua("""
local s = app.activeSprite
local norm = s.layers[2]
local so = s.layers[3]
local hid = s.layers[4]
local child = s.layers[5].layers[1]
assert(norm:cel(1).position.x == 6 and norm:cel(1).position.y == 6,
  string.format("NormLinked should shift once by (4,4) to (6,6), got (%d,%d)", norm:cel(1).position.x, norm:cel(1).position.y))
assert(norm:cel(2).position.x == 6 and norm:cel(2).position.y == 6)
assert(so:cel(1).position.x == 19 and so:cel(1).position.y == 17)
assert(so:cel(2).position.x == 19 and so:cel(2).position.y == 17)
assert(so:cel(3).position.x == 15 and so:cel(3).position.y == 13)
assert(hid:cel(1).position.x == 1 and hid:cel(1).position.y == 1)
assert(child:cel(1).position.x == 1 and child:cel(1).position.y == 1)
""")
        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(1).position.x == 2)
assert(s.layers[3]:cel(1).position.x == 15)
assert(s.layers[3]:cel(2).position.x == 15)
""")
        print("PASS 3: F5 mixed normal+linked+SO with locked-group active layer & 1-step Undo")

        # =====================================================================
        # 4. F6 Multi-Cel SO Rotate & Scale Handles (kCels, kLayers, kFrames,
        #    delta angle preservation, hidden Timeline guard, !range regression)
        # =====================================================================
        t.lua("""
local s = Sprite(32, 32)
s:newEmptyFrame(2)
s:newEmptyFrame(3)
app.activeFrame = 1
app.command.PlaceSmartObject{filename=%s, ui=false}
local so1 = app.activeLayer
so1.name = "SO1"
-- Pre-rotate frame 1 by 15 degrees at its placed position (15, 13)
so1.properties("smart_object_frame_transforms", { ["0"] = { 15.0, 13.0, 1.0, 1.0, 15.0, 0.0, 0.0 } })
so1:renderAllCels()

app.activeFrame = 1
app.command.PlaceSmartObject{filename=%s, ui=false}
local so2 = app.activeLayer
so2.name = "SO2"

app.activeTool = 'move'
app.editor.zoom = 8
app.command.Timeline{open=true}
app.activeFrame = 1
app.activeLayer = so2
app.range:clear()
app.range.layers = { so2 }
""" % (json.dumps(red_src), json.dumps(blue_src)))
        t.sleep(200)

        # Move SO2 left by 11 sprite pixels (88 screen px at zoom=8) across all frames so SO1 & SO2 are separated
        so2_init = t.call("active_cel_screen")
        ix, iy, iw, ih = so2_init["bounds"]
        t.drag(ix + iw // 2, iy + ih // 2, ix + iw // 2 - 88, iy + ih // 2)
        t.sleep(100)

        # Probe SO2 screen bounds on frame 1 before setting activeLayer=SO1 and range
        so2_info = t.call("active_cel_screen")
        b_x, b_y, b_w, b_h = so2_info["bounds"]
        t.lua("""
local s = app.activeSprite
local so1 = s.layers[2]
local so2 = s.layers[3]
app.activeLayer = so1
app.range:clear()
app.range.layers = { so1, so2 }
app.range.frames = { 1, 2 }
""")
        t.sleep(80)
        so1_info = t.call("active_cel_screen")
        r_x, r_y, r_w, r_h = so1_info["bounds"]
        scale = so1_info["scale"]

        # Drag SO1 Rotate handle ~90 deg clockwise
        t.call("mouse_down", x=r_x + r_w // 2, y=r_y - 18 * scale)
        t.move(r_x + r_w + 24, r_y + r_h // 2)
        t.sleep(120)
        p_rot = os.path.join(t.workdir, "m2_f6_rot.png")
        res_rot = t.screenshot(p_rot)
        png_scale = (res_rot or {}).get("scale", scale) if isinstance(res_rot, dict) else scale
        png_rot = read_png(p_rot)
        assert count_color_pixels(png_rot, [r_x + r_w + 1, r_y + r_h // 4, r_w, r_h // 2], png_scale, is_red) > 8, \
            "expected live rotated red SO1 mid-drag"
        assert count_color_pixels(png_rot, [b_x + b_w + 4, b_y + b_h // 3, b_w, b_h // 3], png_scale, is_blue) > 8, \
            "expected live rotated blue SO2 mid-drag simultaneously"

        t.call("mouse_up", x=r_x + r_w + 24, y=r_y + r_h // 2)
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
local so1 = s.layers[2]
local so2 = s.layers[3]
local t1_0 = so1.properties("smart_object_frame_transforms")["0"]
local t1_1 = so1.properties("smart_object_frame_transforms")["1"]
local t2_0 = so2.properties("smart_object_frame_transforms")["0"]
local t2_1 = so2.properties("smart_object_frame_transforms")["1"]
assert(t1_0 and t1_1 and t2_0 and t2_1, "all selected SO layers x frames should be transformed")
assert(math.abs((t1_0[5] - t1_1[5]) - 15) < 2, "must preserve 15-deg delta between frame 1 and 2")
assert(math.abs(t2_0[5] - t1_1[5]) < 2 and t2_0[5] > 45, "SO2 should receive same delta angle")
assert(not so1.properties("smart_object_frame_transforms")["2"], "frame 3 must remain untouched")
assert(not so2.properties("smart_object_frame_transforms")["2"], "frame 3 must remain untouched")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
assert(math.abs(s.layers[2].properties("smart_object_frame_transforms")["0"][5] - 15) < 0.5)
assert(not s.layers[2].properties("smart_object_frame_transforms")["1"])
assert(not s.layers[3].properties("smart_object_frame_transforms")["0"])
""")
        t.key("y", mods="ctrl")
        t.sleep(100)
        t.lua("assert(app.activeSprite.layers[3].properties('smart_object_frame_transforms')['1'] ~= nil)")
        t.key("z", mods="ctrl")
        t.sleep(100)

        # Multi-cel Scale handle on {SO1, SO2} x {2, 3}
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[2]
app.activeFrame = 2
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
app.range.frames = { 2, 3 }
""")
        t.sleep(100)
        so1_info = t.call("active_cel_screen")
        sx, sy, sw, sh = so1_info["bounds"]
        t.call("mouse_down", x=sx + sw, y=sy + sh)
        t.move(sx + sw * 2, sy + sh * 2)
        t.sleep(120)
        p_scale = os.path.join(t.workdir, "m2_f6_scale.png")
        t.screenshot(p_scale)
        png_scale_shot = read_png(p_scale)
        assert count_color_pixels(png_scale_shot, [sx + sw + 2, sy + sh + 2, sw, sh], png_scale, is_red) > 15
        assert count_color_pixels(png_scale_shot, [b_x + b_w + 1, b_y + b_h + 1, b_w, b_h], png_scale, is_blue) > 15
        t.call("mouse_up", x=sx + sw * 2, y=sy + sh * 2)
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2]:cel(2).image.width > 2 and s.layers[2]:cel(3).image.width > 2)
assert(s.layers[3]:cel(2).image.width > 2 and s.layers[3]:cel(3).image.width > 2)
assert(s.layers[2]:cel(1).image.width > 0)
assert(not s.layers[3].properties("smart_object_frame_transforms")["0"], "frame 1 SO2 must stay untouched")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)

        # Range::kLayers (empty frames) & Range::kFrames (empty layers)
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[2]
app.activeFrame = 2
app.range:clear()
app.range.layers = { s.layers[2], s.layers[3] }
""")
        t.sleep(80)
        so1_info = t.call("active_cel_screen")
        rx, ry, rw, rh = so1_info["bounds"]
        t.drag(rx + rw // 2, ry - 18 * scale, rx + rw + 24, ry + rh // 2)
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
assert(s.layers[2].properties("smart_object_frame_transforms")["2"] ~= nil, "kLayers must include frame 3")
assert(s.layers[3].properties("smart_object_frame_transforms")["2"] ~= nil, "kLayers must include SO2 frame 3")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)

        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[2]
app.activeFrame = 2
app.range:clear()
app.range.frames = { 2, 3 }
""")
        t.sleep(80)
        so1_info = t.call("active_cel_screen")
        rx, ry, rw, rh = so1_info["bounds"]
        t.drag(rx + rw // 2, ry - 18 * scale, rx + rw + 24, ry + rh // 2)
        t.sleep(100)
        t.lua("""
local s = app.activeSprite
assert(s.layers[3].properties("smart_object_frame_transforms")["1"] ~= nil, "kFrames must include SO2 frame 2")
assert(s.layers[3].properties("smart_object_frame_transforms")["2"] ~= nil, "kFrames must include SO2 frame 3")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)

        # Hidden Timeline guard: range set while Timeline closed -> single-frame only
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[3]
app.activeFrame = 2
app.command.Timeline{close=true}
app.range:clear()
app.range.frames = { 1, 2 }
""")
        t.sleep(80)
        so2_info = t.call("active_cel_screen")
        rx, ry, rw, rh = so2_info["bounds"]
        t.drag(rx + rw // 2, ry - 18 * scale, rx + rw + 24, ry + rh // 2)
        t.sleep(100)
        t.lua("""
local so2 = app.activeSprite.layers[3]
assert(so2.properties("smart_object_frame_transforms")["1"] ~= nil)
assert(not so2.properties("smart_object_frame_transforms")["0"],
  "hidden Timeline must ignore range and edit active frame only")
""")
        t.key("z", mods="ctrl")
        t.sleep(100)

        # Regression (!range.enabled()): single-frame Rotate only
        t.lua("app.range:clear(); app.activeFrame = 2")
        t.sleep(80)
        so2_info = t.call("active_cel_screen")
        rx, ry, rw, rh = so2_info["bounds"]
        t.drag(rx + rw // 2, ry - 18 * scale, rx + rw + 24, ry + rh // 2)
        t.sleep(100)
        t.lua("""
local so2 = app.activeSprite.layers[3]
assert(so2.properties("smart_object_frame_transforms")["1"] ~= nil)
assert(not so2.properties("smart_object_frame_transforms")["0"])
assert(not so2.properties("smart_object_frame_transforms")["2"])
""")
        print("PASS 4: F6 multi-cel Rotate/Scale, delta preservation, kLayers/kFrames, hidden Timeline, !range regression")

        # =====================================================================
        # 5. Zoom=4 + TiledMode::BOTH & Zoom=0.5 (no crash)
        # =====================================================================
        t.lua("""
local s = app.activeSprite
app.activeLayer = s.layers[3]
app.activeFrame = 1
app.editor.zoom = 4
app.command.TiledMode{axis="both"}
app.command.Timeline{open=true}
app.range:clear()
app.range.layers = { s.layers[3] }
app.range.frames = { 1, 2 }
""")
        t.sleep(120)
        info = t.call("active_cel_screen")
        tx, ty, tw, th = info["bounds"]
        t.drag(tx + tw // 2, ty + th // 2, tx + tw // 2 + tw * 2, ty + th // 2 + th)
        t.sleep(100)
        t.lua("""
local so2 = app.activeSprite.layers[3]
assert(so2:cel(1).position.x > 4 and so2:cel(2).position.x > 4,
  "F5 Move under TiledMode::BOTH + zoom=4 must move both frames")
app.command.TiledMode{axis="none"}
app.editor.zoom = 0.5
""")
        t.sleep(100)
        info = t.call("active_cel_screen")
        zx, zy, zw, zh = info["bounds"]
        t.drag(zx + zw // 2, zy - 18 * info["scale"], zx + zw + 20, zy + zh // 2)
        t.sleep(80)
        print("PASS 5: TiledMode::BOTH (zoom=4) and zoom=0.5")


def run_save_reload_suite(exe):
    import tempfile
    with tempfile.TemporaryDirectory() as tmpdir:
        src = os.path.join(tmpdir, "src.aseprite").replace("\\", "/")
        host = os.path.join(tmpdir, "host.aseprite").replace("\\", "/")
        setup = os.path.join(tmpdir, "setup_host.lua")
        env = dict(os.environ, ASEPRITE_USER_FOLDER=tmpdir)
        make_source_sprite(exe, env, src, 2, 6, 255, 0, 0)
        with open(setup, "w") as f:
            f.write("""
local h = Sprite(32, 32)
h:newEmptyFrame(2)
h:newEmptyFrame(3)
app.activeFrame = 1
app.command.PlaceSmartObject{filename=%s, ui=false}
h:saveAs(%s)
""" % (json.dumps(src), json.dumps(host)))
        subprocess.run([exe, "-b", "--script", setup], env=env, check=True)

        with UiTest(exe=exe, files=[host], timeout=90) as t:
            t.lua("""
app.activeLayer = app.activeSprite.layers[2]
app.activeTool = 'move'
app.editor.zoom = 8
app.command.Timeline{open=true}
app.activeFrame = 2
app.range:clear()
app.range.layers = { app.activeLayer }
app.range.frames = { 2, 3 }
""")
            t.sleep(150)
            info = t.call("active_cel_screen")
            x, y, w, h = info["bounds"]
            scale = info["scale"]
            # Move frames 2 and 3
            t.drag(x + w // 2, y + h // 2, x + w // 2 + w * 2, y + h // 2 + h)
            t.sleep(100)
            # Rotate frames 2 and 3
            info = t.call("active_cel_screen")
            x, y, w, h = info["bounds"]
            t.drag(x + w // 2, y - 18 * scale, x + w + 24, y + h // 2)
            t.sleep(100)
            t.key("s", mods="ctrl")
            t.sleep(200)

        verify = os.path.join(tmpdir, "verify_host.lua")
        with open(verify, "w") as f:
            f.write("""
local h = app.open(%s)
local so = h.layers[2]
assert(so:cel(1).position.x == 15 and so:cel(1).position.y == 13)
assert(so:cel(2).position.x > 15 and so:cel(3).position.x > 15)
assert(so:cel(2).image.width > 2 and so:cel(3).image.width > 2)
local ft = so.properties("smart_object_frame_transforms")
assert(not ft["0"] and ft["1"] ~= nil and ft["2"] ~= nil)
""" % json.dumps(host))
        subprocess.run([exe, "-b", "--script", verify], env=env, check=True)
        print("PASS 6: Ctrl+S save & reload persistence")


def main():
    exe = os.environ.get("ASEPRITE_EXE", "build/bin/aseprite" if os.name != "nt" else None)
    run_interactive_suite(exe)
    run_save_reload_suite(exe)
    print("ALL M2 MULTICEL UI TESTS PASSED")


if __name__ == "__main__":
    try:
        main()
    except UiTestError as e:
        print("UiTestError:", e)
        sys.exit(2)
