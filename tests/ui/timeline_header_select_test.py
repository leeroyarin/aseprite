"""Regression: pressing on an already selected frame number and dragging must extend the frame
selection, not move the frame (2026-12-14: "can't select more than 2 frames"; frame 40 was moved
to the end instead). The frame columns are 12 px wide and the old "drag from range edges" band
covered most of a selected column's number.

Run: python tests/ui/timeline_header_select_test.py"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + ((" -- " + str(detail)) if not cond else ""))


# 10 frames, each with a different red value so a moved frame is detectable.
SETUP = """
local s = Sprite(4, 4)
for i = 2, 10 do s:newEmptyFrame(i) end
for i = 1, 10 do
  local img = Image(4, 4)
  img:clear(Color{ r = i * 20, g = 0, b = 0, a = 255 })
  if s.layers[1]:cel(i) then s:deleteCel(s.layers[1], i) end
  s:newCel(s.layers[1], i, img)
end
app.frame = 1
app.command.Timeline{ open = true }
"""

ORDER = """
local t = {}
for i, f in ipairs(app.activeSprite.frames) do
  local c = app.activeSprite.layers[1]:cel(i)
  t[i] = c and tostring(app.pixelColor.rgbaR(c.image:getPixel(0, 0)) // 20) or "-"
end
print(#app.activeSprite.frames .. ":" .. table.concat(t, ","))
"""

RANGE = """
local r = app.range
local t = {}
for _, f in ipairs(r.frames) do t[#t + 1] = f.frameNumber end
print((r.type == RangeType.FRAMES and "frames" or tostring(r.type)) .. ":" .. table.concat(t, ","))
"""


def out(t, code):
    return t.lua(code).strip().splitlines()[-1]


def main():
    with UiTest(timeout=60) as t:
        t.lua(SETUP)
        t.sleep(400)
        tl = t.find(cls="Timeline")[0]["rect"]
        x0, y0, w, h = tl

        # Find the frame-number row: the y where a click gives a frames range.
        header_y = None
        for y in range(y0 + 2, y0 + 60):
            t.click(x0 + w // 2, y)
            if out(t, RANGE).startswith("frames"):
                header_y = y
                break
        check("frame number row found", header_y is not None, tl)
        if header_y is None:
            return 1

        # Frame number under each x along that row.
        cols = {}
        for x in range(x0, x0 + w, 2):
            t.click(x, header_y)
            if out(t, RANGE).startswith("frames"):
                cols[x] = int(out(t, "print(app.frame.frameNumber)"))
        f3 = sorted(x for x, f in cols.items() if f == 3)
        f7 = sorted(x for x, f in cols.items() if f == 7)
        check("frame columns located", f3 and f7, (len(cols), f3, f7))
        before = out(t, ORDER)

        # 1) Click frame 3, then press on its right edge and drag to frame 7.
        t.click((f3[0] + f3[-1]) // 2, header_y)
        t.sleep(150)
        t.drag(f3[-1], header_y, (f7[0] + f7[-1]) // 2, header_y, steps=10)
        t.sleep(300)
        r = out(t, RANGE)
        check("press on a selected frame's edge + drag extends the selection", r == "frames:3,4,5,6,7", r)
        check("... and does not move any frame", out(t, ORDER) == before, out(t, ORDER))

        # 2) Same from the left edge, dragging left (frame 7 -> 3).
        t.click((f7[0] + f7[-1]) // 2, header_y)
        t.sleep(150)
        t.drag(f7[0], header_y, (f3[0] + f3[-1]) // 2, header_y, steps=10)
        t.sleep(300)
        r = out(t, RANGE)
        check("left edge + drag left extends the selection", r == "frames:3,4,5,6,7", r)
        check("... and does not move any frame", out(t, ORDER) == before, out(t, ORDER))

        # 3) Top strip of the number (just under the tags band).
        t.click((f3[0] + f3[-1]) // 2, header_y)
        t.sleep(150)
        t.drag((f3[0] + f3[-1]) // 2, header_y, (f7[0] + f7[-1]) // 2, header_y + 1, steps=10)
        t.sleep(300)
        r = out(t, RANGE)
        check("top of the number + drag extends the selection", r == "frames:3,4,5,6,7", r)
        check("... and does not move any frame", out(t, ORDER) == before, out(t, ORDER))
        check("app alive", t.proc.poll() is None)

    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except UiTestError as e:
        print("UiTestError:", e)
        sys.exit(2)
