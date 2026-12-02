"""Verify mid-drag live preview, handle tracking, Esc cancel, and 1-step Undo for Smart Objects."""
import json
import os
import struct
import subprocess
import sys
import tempfile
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


def count_red_pixels(png, rect, scale):
    w, h, bpp, rows = png
    if rect[0] * scale >= w:
        scale = 1
    x0, y0, rw, rh = [int(v * scale) for v in rect]
    n = 0
    for y in range(max(0, y0), min(h, y0 + rh)):
        row = rows[y]
        for x in range(max(0, x0), min(w, x0 + rw)):
            r, g, b = row[x * bpp], row[x * bpp + 1], row[x * bpp + 2]
            if r > 180 and r - g > 100 and r - b > 100:
                n += 1
    return n


def count_diff_pixels(png_a, png_b, rect, scale):
    wa, ha, bppa, rows_a = png_a
    wb, hb, bppb, rows_b = png_b
    if rect[0] * scale >= wa:
        scale = 1
    x0, y0, rw, rh = [int(v * scale) for v in rect]
    n = 0
    for y in range(max(0, y0), min(ha, hb, y0 + rh)):
        ra, rb = rows_a[y], rows_b[y]
        for x in range(max(0, x0), min(wa, wb, x0 + rw)):
            ia, ib = x * bppa, x * bppb
            if ra[ia:ia + 3] != rb[ib:ib + 3]:
                n += 1
    return n


def main():
    exe = "build/bin/aseprite" if os.name != "nt" else None
    with UiTest(exe=exe, timeout=90) as t:
        source = os.path.join(t.workdir, "live-source.aseprite").replace("\\", "/")
        setup = os.path.join(t.workdir, "setup.lua")
        with open(setup, "w") as f:
            f.write("""
local s = Sprite(2, 6)
local img = Image(2, 6)
img:clear(Color{r=255, g=0, b=0, a=255})
s:newCel(s.layers[1], 1, img)
s:saveAs(%s)
""" % json.dumps(source))
        env = dict(os.environ, ASEPRITE_USER_FOLDER=t.user_dir)
        subprocess.run([t.exe, "-b", "--script", setup], env=env, check=True)

        t.lua("""
local h = Sprite(32, 32)
h:newEmptyFrame(2)
app.activeFrame = 1
app.command.PlaceSmartObject{filename=%s, ui=false}
app.activeTool = 'move'
app.editor.zoom = 8
""" % json.dumps(source))
        t.sleep(150)

        info = t.call("active_cel_screen")
        x, y, w, h = info["bounds"]
        scale = info["scale"]
        shot_dir = tempfile.gettempdir()

        # Baseline: red pixels are in [x, y, w, h], NOT at target [x + w*3, y + h, w, h]
        p0 = os.path.join(shot_dir, "so_live_0.png")
        res0 = t.screenshot(p0)
        png_scale = (res0 or {}).get("scale", scale) if isinstance(res0, dict) else scale
        png0 = read_png(p0)
        assert count_red_pixels(png0, [x, y, w, h], png_scale) > 20, "baseline cel not red"
        target_rect = [x + w * 3, y + h, w, h]
        assert count_red_pixels(png0, target_rect, png_scale) == 0, "target rect should start empty"
        init_pos = t.lua("local c = app.activeLayer:cel(1); print(c.position.x .. ',' .. c.position.y)").strip()
        init_x, init_y = [int(v) for v in init_pos.split(",")]

        # 1. MOVE: mid-drag live preview + handle tracking + commit + 1-step Undo
        t.call("mouse_down", x=x + w // 2, y=y + h // 2)
        t.move(x + w // 2 + w * 3, y + h // 2 + h)
        t.sleep(80)
        p_move = os.path.join(shot_dir, "so_live_move.png")
        t.screenshot(p_move)
        png_move = read_png(p_move)
        moved_red = count_red_pixels(png_move, target_rect, png_scale)
        assert moved_red > 20, f"expected live moved red pixels mid-drag, got {moved_red}"
        # Verify Rotate handle followed live previewBounds to (x + 3*w + w//2, y + h - 18*scale)
        new_rot_handle_rect = [
            x + w * 3 + w // 2 - 6 * scale,
            y + h - 18 * scale - 6 * scale,
            12 * scale,
            12 * scale,
        ]
        handle_diff = count_diff_pixels(png0, png_move, new_rot_handle_rect, png_scale)
        assert handle_diff > 10, f"expected Rotate handle to track live preview mid-drag, diff={handle_diff}"
        # Underlying cel must still be at original position mid-drag
        assert t.call("active_cel_screen")["bounds"] == [x, y, w, h]
        t.call("mouse_up", x=x + w // 2 + w * 3, y=y + h // 2 + h)
        t.sleep(100)
        t.lua("""
local cel = app.activeLayer:cel(1)
assert(cel.position.x > %d and cel.position.y > %d, "expected committed move")
""" % (init_x, init_y))
        print("PASS Move mid-drag live preview, handle tracking, and commit")

        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local cel = app.activeLayer:cel(1)
assert(cel.position.x == %d and cel.position.y == %d,
  string.format("expected 1-step undo to (%d,%d), got (%%d,%%d)", cel.position.x, cel.position.y))
""" % (init_x, init_y, init_x, init_y))
        print("PASS Move 1-step Undo")

        # 2. ESC CANCELLATION during Move drag: mid-drag preview shows, Esc reverts with 0 undo steps
        t.call("mouse_down", x=x + w // 2, y=y + h // 2)
        t.move(x + w // 2 + w * 3, y + h // 2 + h)
        t.sleep(80)
        p_esc = os.path.join(shot_dir, "so_live_esc.png")
        t.screenshot(p_esc)
        assert count_red_pixels(read_png(p_esc), target_rect, png_scale) > 20
        t.key("esc")
        t.call("mouse_up", x=x + w // 2 + w * 3, y=y + h // 2 + h)
        t.sleep(100)
        t.lua("""
local cel = app.activeLayer:cel(1)
assert(cel.position.x == %d and cel.position.y == %d, "Esc should cancel without moving cel")
assert(not app.activeLayer.properties("smart_object_frame_transforms")["0"],
  "Esc cancel must not write frame transform")
""" % (init_x, init_y))
        # Verify Esc did not push to undo stack (Ctrl+Y Redo of previous undone Move still works!)
        t.key("y", mods="ctrl")
        t.sleep(100)
        t.lua("""
local cel = app.activeLayer:cel(1)
assert(cel.position.x > %d and cel.position.y > %d,
  "Esc must not add an undo entry (Redo stack should still be intact)")
""" % (init_x, init_y))
        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("assert(app.activeLayer:cel(1).position.x == %d)" % init_x)
        print("PASS Esc mid-drag cancellation leaves no undo entry")

        # 3. ROTATE: mid-drag live preview + commit + 1-step Undo
        info = t.call("active_cel_screen")
        x, y, w, h = info["bounds"]
        scale = info["scale"]
        # 2x6 bar rotated ~90 deg extends horizontally into [x + w + 4, y + h//3, w, h//3]
        rot_probe = [x + w + 4, y + h // 3, w, h // 3]
        assert count_red_pixels(png0, rot_probe, png_scale) == 0

        t.call("mouse_down", x=x + w // 2, y=y - 18 * scale)
        t.move(x + w + 24, y + h // 2)
        t.sleep(120)
        p_rot = os.path.join(shot_dir, "so_live_rot.png")
        t.screenshot(p_rot)
        rot_red = count_red_pixels(read_png(p_rot), rot_probe, png_scale)
        assert rot_red > 10, f"expected live rotated red pixels mid-drag, got {rot_red}"
        t.call("mouse_up", x=x + w + 24, y=y + h // 2)
        t.sleep(100)
        t.lua("""
local layer = app.activeLayer
local tr = layer.properties("smart_object_frame_transforms")["0"]
assert(tr and math.abs(tr[5] - 90) < 10, "expected ~90 deg committed rotation")
assert(layer:cel(1).image.width > 2)
assert(layer:cel(2).image.width == 2 and layer:cel(2).image.height == 6,
  "Rotate on frame 1 must not alter frame 2")
""")
        print("PASS Rotate mid-drag live preview and commit")

        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local layer = app.activeLayer
assert(layer:cel(1).image.width == 2 and layer:cel(1).image.height == 6,
  "expected 1-step undo of Rotate")
""")
        print("PASS Rotate 1-step Undo")

        # 4. SCALE: mid-drag live preview + commit + 1-step Undo
        info = t.call("active_cel_screen")
        x, y, w, h = info["bounds"]
        scale_probe = [x + w + 4, y + h + 4, w, h]
        t.call("mouse_down", x=x + w, y=y + h)
        t.move(x + w * 2, y + h * 2)
        t.sleep(120)
        p_scale = os.path.join(shot_dir, "so_live_scale.png")
        t.screenshot(p_scale)
        scale_red = count_red_pixels(read_png(p_scale), scale_probe, png_scale)
        assert scale_red > 20, f"expected live scaled red pixels mid-drag, got {scale_red}"
        t.call("mouse_up", x=x + w * 2, y=y + h * 2)
        t.sleep(100)
        t.lua("""
local layer = app.activeLayer
assert(layer:cel(1).image.width > 2 and layer:cel(1).image.height > 6,
  "expected committed scale")
assert(layer:cel(2).image.width == 2 and layer:cel(2).image.height == 6,
  "Scale on frame 1 must not alter frame 2")
""")
        print("PASS Scale mid-drag live preview and commit")

        t.key("z", mods="ctrl")
        t.sleep(100)
        t.lua("""
local layer = app.activeLayer
assert(layer:cel(1).image.width == 2 and layer:cel(1).image.height == 6,
  "expected 1-step undo of Scale")
""")
        print("PASS Scale 1-step Undo")
        print("ALL SMART OBJECT LIVE PREVIEW TESTS PASSED")


if __name__ == "__main__":
    try:
        main()
    except UiTestError as e:
        print("UiTestError:", e)
        sys.exit(2)
