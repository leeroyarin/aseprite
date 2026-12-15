"""Regression: a script state pushed over a live pencil stroke must not crash the app.

Crash seen with the PixelLab pose editor (2026-12-14): its onclick re-arms app.editor:askPoint()
from a 10 ms Timer. A second click landing in that gap started a pencil DrawingState, then the
timer pushed askPoint's SelectBoxState on top of it. The mouse up went to the select box, so the
stroke never ended. On Ctrl+Z the buried DrawingState cancelled its loop and popped the select box
instead of itself, leaving the dead DrawingState current: null m_toolLoop in onSetCursor.

Run: python tests/ui/drawing_askpoint_test.py"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError, rect_center  # noqa: E402

results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + ((" -- " + str(detail)) if detail and not cond else ""))


SETUP = '''
local s = Sprite(64, 64)
app.activeSprite = s
app.fgColor = Color{ r = 255, g = 0, b = 0 }
app.tool = "pencil"
app.command.FitScreen()
'''

COUNT = '''
local n = 0
local cel = app.activeLayer:cel(app.activeFrame)
if cel then
  for px in cel.image:pixels() do
    if app.pixelColor.rgbaA(px()) > 0 then n = n + 1 end
  end
end
print(n)
'''

ASK_POINT = '''
app.editor:askPoint{ title = "test", onclick = function(ev) end }
'''


def opaque(t):
    return int(t.lua(COUNT).strip().splitlines()[-1])


def alive(t):
    return t.proc.poll() is None


def main():
    with UiTest(timeout=45) as t:
        t.lua(SETUP)
        t.sleep(500)
        r = t.call("active_cel_screen")
        check("canvas found", "bounds" in r, r)
        cx, cy = rect_center(r["bounds"])

        # 1) Press with the pencil, push askPoint while the button is held, release, undo.
        t.call("mouse_down", x=cx, y=cy)
        t.sleep(150)
        t.lua(ASK_POINT)
        t.sleep(150)
        t.call("mouse_up", x=cx + 4, y=cy)
        t.sleep(200)
        t.key("z", mods="ctrl")
        t.sleep(400)
        check("app alive after Ctrl+Z over buried stroke", alive(t))
        t.key("esc")
        t.sleep(300)
        check("app alive after Esc", alive(t))
        check("cancelled stroke left no pixels", opaque(t) == 0, opaque(t))

        # 2) The editor still draws normally afterwards.
        t.drag(cx - 6, cy, cx + 6, cy, steps=6)
        t.sleep(400)
        n = opaque(t)
        check("pencil still draws after recovery", n > 0, n)
        t.key("z", mods="ctrl")
        t.sleep(400)
        check("undo of the new stroke works", alive(t) and opaque(t) == 0, opaque(t))

        # 3) Same race, but cancelled with Esc instead of Ctrl+Z.
        t.call("mouse_down", x=cx, y=cy)
        t.sleep(150)
        t.lua(ASK_POINT)
        t.sleep(150)
        t.call("mouse_up", x=cx, y=cy + 4)
        t.sleep(200)
        t.key("esc")
        t.sleep(300)
        t.move(cx + 10, cy + 10)
        t.sleep(300)
        check("app alive after Esc over buried stroke", alive(t))

    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except UiTestError as e:
        print("UiTestError:", e)
        sys.exit(2)
