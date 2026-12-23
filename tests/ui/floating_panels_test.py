"""Panels in their own windows (multi-monitor): Color bar, Timeline, Tool bar and Context bar
can leave the main window (SeparatePanel command, or dragging a panel handle out of the
main window in Layout > Customize) and come back (close button / command / Reset layout).
The Preview and dialogs get their own native windows because "multiple windows" is on by
default.

Events are queued inside the app (no OS input, safe to run while the desktop is in use).
Re-docking by dragging a floating window's title bar over the main window uses the native
Windows move loop and is checked by hand.

Run: python tests/ui/floating_panels_test.py"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

results = []

PANELS = ("colorbar", "timeline", "toolbar", "contextbar")
TITLES = {"colorbar": "Palette", "timeline": "Timeline", "toolbar": "Tools",
          "contextbar": "Tool Options"}


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + ((" -- " + str(detail)) if not cond else ""))


def last_line(out):
    return out.strip().splitlines()[-1]


def panels(t):
    return t.call("panels")


def area(r):
    return r[2] * r[3]


def separate(t, panel, **kw):
    args = ", ".join(["panel=%r" % panel] + ["%s=%s" % (k, repr(v) if isinstance(v, str) else v)
                                             for k, v in kw.items()])
    t.lua("app.command.SeparatePanel{ %s }" % args.replace("'", '"'))
    t.sleep(250)


NEW_SPRITE = """
local s = Sprite(64, 64)
s:newEmptyFrame()
s:newEmptyFrame()
app.frame = 1
app.tool = "pencil"
app.command.Timeline{ open = true }
"""


def first_run(t):
    p = panels(t)
    check("multiple windows mode is on by default", p["multipleDisplays"] is True, p)

    # Extension-style Lua dialog: its own native window (can go to another monitor).
    t.lua('dlg = Dialog{ title = "Ext Popup" } dlg:label{ text = "hello" } dlg:show{ wait = false }')
    t.sleep(300)
    wins = [w for w in t.ui()["windows"] if w.get("text") == "Ext Popup"]
    check("a Lua dialog (extension pop-up) gets its own native window",
          len(wins) == 1 and wins[0]["rect"][:2] == [0, 0] and wins[0]["screen"][2] > 0, wins)
    out = last_line(t.lua('local b = dlg.bounds dlg.bounds = Rectangle(b.x + 10, b.y + 5, b.width, b.height) '
                          'local c = dlg.bounds print((c.x - b.x) .. "," .. (c.y - b.y))'))
    check("Lua dialog bounds can still be moved", out == "10,5", out)
    t.lua("dlg:close()")
    t.sleep(200)

    t.lua(NEW_SPRITE)
    t.sleep(400)
    base = panels(t)
    docked = base["panels"]
    check("all panels start docked",
          all(not docked[k]["floating"] and docked[k]["parentWindow"] == "app::MainWindow"
              for k in PANELS), docked)
    ws0 = base["workspace"]
    content = base["mainContent"]

    # --- Each panel in its own window, and it still works from there ----------------------
    # (A window can be moved to fit on the screen: a tall Color bar, a wide Timeline...)
    main = base["mainFrame"]
    frames = {}
    for i, k in enumerate(PANELS):
        before = panels(t)["workspace"]
        x = content[0] + 60 + 40 * i
        y = content[1] + 80 + 30 * i
        separate(t, k, separate="true", x=x, y=y)
        p = panels(t)
        s = p["panels"][k]
        check("%s: in its own native window" % k,
              s["floating"] and s["open"] and s["ownDisplay"] and s["parentWindow"] == "app::PanelWindow",
              s)
        fx, fy, fw, fh = s["frame"]
        x_ok = abs(fx - x) <= 2 or fx + fw >= main[0] + main[2] - 2 or fx <= main[0] + 2
        y_ok = abs(fy - y) <= 2 or fy + fh >= main[1] + main[3] - 60
        check("%s: window placed where asked (or moved to fit the screen)" % k, x_ok and y_ok,
              (s["frame"], x, y, main))
        check("%s: its dock space went to the canvas" % k, area(p["workspace"]) > area(before),
              (before, p["workspace"]))
        frames[k] = s["frame"]

        if k == "colorbar":
            t.lua('app.fgColor = Color{ r = 1, g = 2, b = 3 }')
            pal = t.find(cls="app::PaletteView", win=TITLES["colorbar"])
            check("palette is in the Palette window", len(pal) == 1, pal)
            if pal:
                px, py, pw, ph = pal[0]["rect"]
                t.call("click", x=px + 6, y=py + 6, window="colorbar")
                t.sleep(200)
                fg = last_line(t.lua("local c = app.fgColor print(c.red .. ',' .. c.green .. ',' .. c.blue)"))
                check("a click in the floating palette picks a color", fg != "1,2,3", fg)
        elif k == "toolbar":
            bars = t.find(cls="app::ToolBar", win=TITLES["toolbar"])
            check("tool bar is in the Tools window", len(bars) == 1, bars)
            if bars:
                bx, by, bw, bh = bars[0]["rect"]
                t.call("click", x=bx + bw // 2, y=by + 10, window="toolbar")
                t.sleep(200)
                tool = last_line(t.lua("print(app.tool.id)"))
                check("a click in the floating tool bar picks a tool", tool != "pencil", tool)
    t.key("b")
    t.sleep(200)
    tool = last_line(t.lua("print(app.tool.id)"))
    check("keyboard shortcuts still work with floating panels (B = pencil)", tool == "pencil", tool)

    tl = t.find(cls="app::Timeline", win=TITLES["timeline"])
    check("timeline is in the Timeline window with a size", len(tl) == 1 and area(tl[0]["rect"]) > 0, tl)

    # --- No document: windows hide; a document again: they come back in place ------------
    t.lua("for _, s in ipairs(app.sprites) do s:close() end")
    t.sleep(400)
    p = panels(t)["panels"]
    check("no document: the panel windows close, the panels stay floating",
          all(p[k]["floating"] and not p[k]["open"] for k in ("colorbar", "timeline", "toolbar")), p)
    t.lua(NEW_SPRITE)
    t.sleep(500)
    p = panels(t)["panels"]
    check("a document again: the windows come back at the same place",
          all(p[k]["open"] and p[k]["frame"][:2] == frames[k][:2] for k in PANELS),
          {k: (p[k]["frame"], frames[k]) for k in PANELS})

    # --- Back to the main window ---------------------------------------------------------
    close_btn = t.find(cls="WindowCloseButton", win=TITLES["contextbar"])
    check("the Tool Options window has a close button", len(close_btn) == 1, close_btn)
    if close_btn:
        t.click_widget(cls="WindowCloseButton", win=TITLES["contextbar"])
        t.sleep(400)
    s = panels(t)["panels"]["contextbar"]
    check("close button: the panel is docked again in the main window",
          not s["floating"] and s["parentWindow"] == "app::MainWindow" and area(s["rect"]) > 0, s)

    separate(t, "toolbar", separate="false")
    separate(t, "timeline", separate="false", side="right")
    p = panels(t)
    check("toolbar back home", p["panels"]["toolbar"]["parentWindow"] == "app::MainWindow",
          p["panels"]["toolbar"])
    tlr = p["panels"]["timeline"]["rect"]
    ws = p["workspace"]
    check("timeline docked back at the asked side (right of the canvas)",
          p["panels"]["timeline"]["parentWindow"] == "app::MainWindow" and tlr[0] >= ws[0] + ws[2] - 2,
          (tlr, ws))
    pos = last_line(t.lua("print(app.preferences.general.timeline_position)"))
    check("timeline position preference follows (right)", pos in ("2", "RIGHT", "right"), pos)
    separate(t, "timeline", separate="false")  # no-op (already docked)

    # Back at the bottom (Timeline > position).
    t.lua("app.preferences.general.timeline_position = 0")  # BOTTOM
    t.sleep(200)

    # --- Drag a panel out of the main window (Layout > Customize) -------------------------
    separate(t, "colorbar", separate="false")
    t.call("customize_dock", on=True)
    t.sleep(300)
    cb = panels(t)["panels"]["colorbar"]
    cx = cb["rect"][0] + cb["rect"][2] // 2
    cy = cb["rect"][1] - 3  # the handle is above the panel
    scr = t.ui()["screen"]
    t.drag(cx, cy, -40, scr[3] // 2, steps=12)
    t.sleep(400)
    s = panels(t)["panels"]["colorbar"]
    check("dragging the color bar handle out of the main window gives it its own window",
          s["floating"] and s["open"] and s["ownDisplay"], s)
    t.call("customize_dock", on=False)
    t.sleep(200)

    # Leave the color bar floating for the restart check.
    t.lua("for _, s in ipairs(app.sprites) do s:close() end")
    t.sleep(300)
    return panels(t)["panels"]["colorbar"]["frame"]


def second_run(t, colorbar_frame):
    t.sleep(500)
    p = panels(t)["panels"]
    check("restart: the color bar is still floating", p["colorbar"]["floating"], p["colorbar"])
    check("restart: the docked panels stay docked",
          all(not p[k]["floating"] for k in ("timeline", "toolbar", "contextbar")), p)
    t.lua(NEW_SPRITE)
    t.sleep(500)
    s = panels(t)["panels"]["colorbar"]
    check("restart: its window opens at the same place", s["open"] and s["frame"][:2] == colorbar_frame[:2],
          (s["frame"], colorbar_frame))

    separate(t, "colorbar", separate="false")
    p = panels(t)["panels"]
    check("color bar back in the main window", not p["colorbar"]["floating"]
          and p["colorbar"]["parentWindow"] == "app::MainWindow", p["colorbar"])
    t.lua("for _, s in ipairs(app.sprites) do s:close() end")

def main():
    workdir = None
    frame = None
    try:
        t = UiTest(timeout=120, keep=True)
        workdir = t.workdir
        try:
            frame = first_run(t)
        finally:
            try:
                t.call("quit")
            except UiTestError:
                pass
            try:
                t.proc.wait(timeout=20)
            except Exception:
                t.proc.kill()
        time.sleep(1.0)
        with UiTest(timeout=120, workdir=workdir, fresh_user_folder=False) as t2:
            second_run(t2, frame)
    except UiTestError as e:
        check("ran without harness errors", False, e)

    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
