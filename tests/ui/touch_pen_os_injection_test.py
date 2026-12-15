"""OPT-IN: pen-first touch input with REAL OS touch/pen input (Windows synthetic pointer
injection), end to end through WM_POINTER, laf and the app. touch_pen_mode_test.py covers the
app side without touching the desktop; run this one on a free desktop to cover the native part.

Needs Windows 10 1809+ and a desktop nobody is using: input is injected at screen coordinates
(refused when another window covers the target, e.g. an open Start menu).

Run: python tests/ui/touch_pen_os_injection_test.py"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402
from pointer_inject import (PointerInjector, InjectError, main_window_of,  # noqa: E402
                            pen_devices_present, user32, W)
import ctypes  # noqa: E402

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


def editor_rect(t):
    eds = [w for w in t.find(cls="app::Editor") if w["rect"][2] > 0]
    return max(eds, key=lambda w: w["rect"][2] * w["rect"][3])["rect"]


def main():
    with UiTest(timeout=120) as t:
        machine_pen = pen_devices_present()
        out = last_line(t.lua("print(app.preferences.touch.pen_detected)"))
        check("pen detected at startup when Windows lists a pen (machine pen=%s)" % machine_pen,
              out == ("true" if machine_pen else "false"), out)

        t.lua(SETUP)
        t.sleep(300)

        hwnd = main_window_of(t.proc.pid)
        rc = W.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(rc))
        scale = (rc.right - rc.left) / float(t.ui()["screen"][2])
        x, y, w, h = editor_rect(t)
        cx, cy = x + w // 2, y + h // 2
        # The 64x64 sprite fits the editor: stay well inside it.
        r = min(w, h) // 6

        with PointerInjector(hwnd, scale) as inj:
            # --- Pen mode off: a finger draws (proves touch reaches the canvas) ------------
            t.lua("app.preferences.touch.pen_mode_when_detected = false "
                  "app.preferences.touch.pen_mode_always = false")
            t.sleep(200)
            inj.touch_paths([[(cx - r, cy - r // 2), (cx + r, cy - r // 2)]], duration=0.5)
            t.sleep(400)
            n = pixels(t)
            check("pen mode off: one finger draws", n > 0, n)
            if n > 0:
                t.lua("app.undo()")
                t.sleep(200)

            # --- Pen mode on ----------------------------------------------------------------
            t.lua("app.preferences.touch.pen_mode_always = true")
            t.sleep(200)
            before = pixels(t)
            inj.touch_paths([[(cx - r, cy), (cx + r, cy)]], duration=0.5)
            t.sleep(300)
            inj.tap([(cx, cy + r // 2)])
            t.sleep(400)
            check("pen mode: finger drag and tap don't draw", pixels(t) == before,
                  (before, pixels(t)))

            inj.pen_stroke((cx - r, cy + r // 3), (cx + r, cy + r // 3))
            t.sleep(500)
            stroke = pixels(t)
            check("pen mode: the pen draws", stroke > before, (before, stroke))
            t.sleep(500)  # Past the pen-quiet time

            inj.tap([(cx - r // 2, cy - r), (cx + r // 2, cy - r)])
            t.sleep(600)
            n = pixels(t)
            check("two-finger tap = Undo", n == before, (before, n))

            inj.tap([(cx - r // 2, cy - r), (cx, cy - r), (cx + r // 2, cy - r)])
            t.sleep(600)
            n = pixels(t)
            check("three-finger tap = Redo", n == stroke, (stroke, n))

            no_menu = not t.find(cls="ui::MenuBox") and not t.find(cls="app::PopupWindowPin")
            check("no context menu from the tap fingers", no_menu)

            inj.touch_paths([[(cx - r, cy - r), (cx - r, cy)],
                             [(cx + r // 2, cy - r), (cx + r // 2, cy)]], duration=0.5)
            t.sleep(600)
            n = pixels(t)
            check("two-finger pan doesn't undo or draw", n == stroke, (stroke, n))

            # Fingers still press buttons: tap the first tool of the tool bar.
            bars = [b for b in t.find(cls="app::ToolBar") if b["rect"][2] > 0]
            if bars:
                bx, by, bw, bh = bars[0]["rect"]
                inj.tap([(bx + bw // 2, by + 10)])
                t.sleep(600)
                tool = last_line(t.lua("print(app.tool.id)"))
                check("finger tap still selects a tool", tool != "pencil", tool)
                t.key("esc")
                t.sleep(200)
            else:
                check("tool bar found", False)

            # Tap gestures only work in pen mode.
            t.lua("app.preferences.touch.pen_mode_always = false "
                  "app.tool = 'pencil'")
            t.sleep(200)
            n0 = pixels(t)
            inj.tap([(cx - r // 2, cy - r), (cx + r // 2, cy - r)])
            t.sleep(600)
            # (Outside pen mode the first finger may still paint a dot, as before.)
            check("pen mode off: two-finger tap doesn't undo", pixels(t) >= n0, (n0, pixels(t)))

        check("app alive", t.proc.poll() is None)

    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (UiTestError, InjectError) as e:
        print("ERROR:", e)
        sys.exit(2)
