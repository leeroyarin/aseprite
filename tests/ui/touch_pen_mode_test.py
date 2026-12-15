"""Pen-first touch input, app side: pen detected up front, fingers don't draw on the canvas
in pen mode (taps still press buttons), the pen draws, two-finger tap = Undo, three-finger
tap = Redo, gestures only in pen mode, Wintab-style pen events detect a pen.

Events are queued inside the app with a pointer type (no OS input, safe to run while
the desktop is in use). Native finger counting: src/ui/touch_tap_detector_tests.cpp, and
tests/ui/touch_pen_os_injection_test.py on a free desktop.

Run: python tests/ui/touch_pen_mode_test.py"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

try:
    from pointer_inject import pen_devices_present  # noqa: E402
except (ImportError, OSError, AttributeError):
    pen_devices_present = None

results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + ((" -- " + str(detail)) if not cond else ""))


def last_line(out):
    return out.strip().splitlines()[-1]


SETUP = """
local s = Sprite(64, 64)
app.command.FitScreen()
app.tool = "pencil"
app.fgColor = Color{ r = 255, g = 0, b = 0, a = 255 }
app.preferences.tool("pencil").brush.size = 3
"""

COUNT = """
local n = 0
local c = app.activeSprite.layers[1]:cel(1)
if c then for it in c.image:pixels() do if it() ~= 0 then n = n + 1 end end end
print(n)
"""


def pixels(t):
    return int(last_line(t.lua(COUNT)))


def prefs(t, **kw):
    t.lua(" ".join("app.preferences.touch.%s = %s" % (k, str(v).lower()) for k, v in kw.items()))
    t.sleep(150)


def main():
    with UiTest(timeout=120) as t:
        startup = last_line(t.lua("print(app.preferences.touch.pen_detected)"))
        if pen_devices_present:
            machine_pen = pen_devices_present()
            check("pen identified at startup from the device list (machine pen=%s)" % machine_pen,
                  startup == ("true" if machine_pen else "false"), startup)

        t.lua(SETUP)
        t.sleep(300)
        eds = [w for w in t.find(cls="app::`anonymous namespace'::AppEditor") if w["rect"][2] > 0]
        x, y, w, h = max(eds, key=lambda e: e["rect"][2] * e["rect"][3])["rect"]
        cx, cy, r = x + w // 2, y + h // 2, min(w, h) // 6

        # --- No pen mode: fingers draw like before -----------------------------------------
        prefs(t, pen_mode_when_detected=False, pen_mode_always=False)
        t.drag(cx - r, cy - r // 2, cx + r, cy - r // 2, pointer="touch")
        n = pixels(t)
        check("pen mode off: a finger draws", n > 0, n)
        t.lua("app.undo()")
        t.sleep(150)
        t.call("touch_tap", fingers=2)
        t.sleep(300)
        check("pen mode off: no tap gestures", pixels(t) == 0)

        # --- Pen mode -----------------------------------------------------------------------
        prefs(t, pen_mode_always=True)
        t.drag(cx - r, cy, cx + r, cy, pointer="touch")
        t.click(cx, cy + r // 2, pointer="touch")
        t.click(cx, cy + r // 2, button="right", pointer="touch")
        n = pixels(t)
        check("pen mode: finger drags, taps and holds don't touch the canvas", n == 0, n)

        t.drag(cx - r, cy + r // 3, cx + r, cy + r // 3, pointer="pen")
        stroke = pixels(t)
        check("pen mode: the pen draws", stroke > 0, stroke)
        t.click(cx - r, cy - r, pointer="eraser")  # Pencil with the eraser tip: still the pen
        t.lua("app.undo()")
        t.sleep(150)
        t.call("mouse_move", x=cx, y=cy - r, pointer="pen")  # Back to the pen tip
        t.sleep(150)
        check("pen mode: eraser tip reaches the canvas too", pixels(t) == stroke, pixels(t))

        t.call("touch_tap", fingers=2)
        t.sleep(400)
        n = pixels(t)
        check("two-finger tap = Undo", n == 0, n)
        t.call("touch_tap", fingers=3)
        t.sleep(400)
        n = pixels(t)
        check("three-finger tap = Redo", n == stroke, (stroke, n))

        # The OS gesture engine also turns the tap's fingers into clicks (a right-click for
        # two fingers); those are dropped even outside the canvas. Measured on the tool bar,
        # where a finger tap selects a tool.
        bars = [b for b in t.find(cls="app::ToolBar") if b["rect"][2] > 0]
        bx, by, bw, bh = bars[0]["rect"]
        tool = "print(app.tool.id)"
        check("tool is the pencil again", last_line(t.lua(tool)) == "pencil",
              last_line(t.lua(tool)))
        t.call("touch_tap", fingers=2)
        t.click(bx + bw // 2, by + 10, pointer="touch")
        t.sleep(300)
        check("the tap's own clicks are dropped", last_line(t.lua(tool)) == "pencil",
              last_line(t.lua(tool)))
        t.sleep(500)
        t.click(bx + bw // 2, by + 10, pointer="touch")
        t.sleep(300)
        check("...later finger taps on buttons work", last_line(t.lua(tool)) != "pencil",
              last_line(t.lua(tool)))
        t.lua("app.tool = 'pencil'")
        t.call("touch_tap", fingers=3)
        t.sleep(400)
        check("redo restores the stroke", pixels(t) == stroke, pixels(t))

        # Gestures off in Preferences
        prefs(t, two_finger_tap_undo=False)
        t.call("touch_tap", fingers=2)
        t.sleep(400)
        check("two-finger tap can be turned off", pixels(t) == stroke, pixels(t))
        prefs(t, two_finger_tap_undo=True)

        # Not over a modal dialog: the tap must not undo behind it.
        try:
            t.lua("app.command.SpriteProperties()")
        except UiTestError as e:
            if "no result" not in str(e):
                raise
        t.sleep(400)
        t.call("touch_tap", fingers=2)
        t.sleep(400)
        check("no Undo while a dialog is open", pixels(t) == stroke, pixels(t))
        t.key("esc")
        t.sleep(300)

        # --- Wintab-style detection: a pen event turns pen mode on --------------------------
        prefs(t, pen_mode_always=False, pen_mode_when_detected=True, pen_detected=False)
        t.drag(cx - r, cy + r, cx + r, cy + r, pointer="touch")
        n_finger = pixels(t)
        check("no pen yet: a finger draws", n_finger > stroke, (stroke, n_finger))
        t.lua("app.undo()")
        t.sleep(150)
        t.click(cx + r, cy - r, pointer="pen")
        t.sleep(400)
        out = last_line(t.lua("print(app.preferences.touch.pen_detected)"))
        check("first pen event marks the pen as detected", out == "true", out)
        before = pixels(t)
        t.drag(cx - r, cy + r, cx + r, cy + r, pointer="touch")
        check("...and fingers stop drawing", pixels(t) == before, (before, pixels(t)))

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
