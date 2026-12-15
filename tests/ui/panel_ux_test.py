"""Side-panel UX (2026-12-05, Arin's UI report): the Six Surface Fields fit the pane width, a plain wheel
scrolls the pane even over sliders and number fields (it used to change their values), Ctrl+wheel steps
a slider, sliders have a typed value (negative numbers, Enter, Esc, arrows), double-click resets,
sections collapse and stay collapsed across a studio reopen, and Render / Export / Exit stay pinned.
Run: python tests/ui/panel_ux_test.py"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + ((" -- " + str(detail)) if detail and not cond else ""))


SETUP = '''
local s = Sprite(48, 32)
app.activeSprite = s
app.command.EasymetricStudio{ action = "setupSurfaces" }
app.command.EasymetricStudio{ action = "blockLayout", width = 16, height = 16,
  depth = 16, r = 220, g = 30, b = 30 }
app.command.EasymetricStudio()
'''


def viewport(t):
    return t.state()["studio"]["fieldsViewport"]


def row_widgets(t, label, cls):
    """Widgets of class `cls` on the same row as the label `label`."""
    found = t.find(text=label)
    if not found:
        return []
    ly = found[0]["rect"][1] + found[0]["rect"][3] // 2
    return sorted([w for w in t.find(cls=cls) if w["rect"][1] <= ly <= w["rect"][1] + w["rect"][3]],
                  key=lambda w: w["rect"][0])


def yaw_entry(t):
    w = row_widgets(t, "Y-Axis Rot", "ValueEntry")
    return w[0] if w else None


def yaw_slider(t):
    w = row_widgets(t, "Y-Axis Rot", "PanelSlider")
    return w[0] if w else None


def click_header(t, title):
    """Scroll the section header into the Fields viewport, then click it."""
    for _ in range(30):
        vx, vy, vw, vh = viewport(t)
        r = t.find(cls="Section::Header", text=title)[0]["rect"]
        if vy <= r[1] and r[1] + r[3] <= vy + vh:
            t.click(*center(r))
            t.sleep(200)
            return
        t.wheel(vx + vw // 2, vy + vh // 2, dy=1 if r[1] + r[3] > vy + vh else -1)
        t.sleep(80)
    raise UiTestError("section header %s never scrolled into view" % title)


def center(r):
    return r[0] + r[2] // 2, r[1] + r[3] // 2


def main():
    with UiTest(timeout=60) as t:
        t.lua(SETUP)
        t.sleep(1200)
        if t.find(cls="PreviewEditorWindow"):
            t.lua("app.command.TogglePreview()")
            t.sleep(300)

        vx, vy, vw, vh = viewport(t)
        headers = t.find(cls="Section::Header")
        names = [h["text"] for h in headers]
        check("Fields are grouped into sections", {"Object", "Camera", "Pivot", "Render Style", "Model Size",
                                                     "Auto-align", "Depth & Layers", "Preview"} <= set(names),
              names)
        # Nothing in the scrolling content runs past the pane's right edge.
        wide = [h for h in headers if h["rect"][0] + h["rect"][2] > vx + vw]
        check("sections fit the pane width (no horizontal overflow)", not wide, (vx + vw, wide))
        objcombo = row_widgets(t, "Object:", "ComboBox")
        check("Object combo fits the pane", objcombo and objcombo[0]["rect"][0] + objcombo[0]["rect"][2] <= vx + vw,
              objcombo)

        # Footer: pinned below the scrolling area.
        for txt in ("&Render", "Export .&OBJ...", "E&xit Studio"):
            b = t.find(cls="Button", text=txt)
            check("%s pinned under the Fields" % txt, b and b[0]["rect"][1] >= vy + vh, b)

        # A plain wheel over a slider scrolls the pane and leaves the value alone.
        s0 = yaw_slider(t)
        e0 = yaw_entry(t)
        check("Y-Axis Rot has a slider and a typed value", s0 and e0, (s0, e0))
        if not (s0 and e0):
            return finish()
        before_val = e0["text"]
        t.wheel(*center(s0["rect"]), dy=1)
        t.sleep(200)
        s1 = yaw_slider(t)
        check("plain wheel over a slider scrolls the pane", s1 and s1["rect"][1] < s0["rect"][1],
              (s0["rect"], s1 and s1["rect"]))
        check("plain wheel over a slider does not change it", yaw_entry(t)["text"] == before_val,
              (before_val, yaw_entry(t)["text"]))
        # Back to the top.
        for _ in range(10):
            t.wheel(vx + vw // 2, vy + vh // 2, dy=-3)
        t.sleep(200)

        # Ctrl+wheel steps the slider by one.
        s0 = yaw_slider(t)
        t.wheel(*center(s0["rect"]), dy=-1, mods="ctrl")
        t.sleep(200)
        check("Ctrl+wheel steps the slider", yaw_entry(t)["text"] == str(int(before_val) + 1),
              (before_val, yaw_entry(t)["text"]))
        check("Ctrl+wheel does not scroll", yaw_slider(t)["rect"][1] == s0["rect"][1])

        # Typed value, including a negative number; Enter applies.
        t.click(*center(yaw_entry(t)["rect"]))
        t.sleep(150)
        t.type("-30")
        t.key("enter")
        t.sleep(300)
        check("typing -30 + Enter sets the value", yaw_entry(t)["text"] == "-30", yaw_entry(t)["text"])
        # Up arrow steps, Esc reverts unapplied typing.
        t.key("up")
        t.sleep(150)
        check("Up arrow steps the typed value", yaw_entry(t)["text"] == "-29", yaw_entry(t)["text"])
        t.type("12")
        t.key("esc")
        t.sleep(150)
        check("Esc restores the applied value", yaw_entry(t)["text"] == "-29", yaw_entry(t)["text"])

        # Double-click the slider: back to its default (45).
        t.double_click(*center(yaw_slider(t)["rect"]))
        t.sleep(300)
        check("double-click resets the slider to its default", yaw_entry(t)["text"] == "45",
              yaw_entry(t)["text"])

        # Collapse Pivot: its sliders disappear; it stays collapsed after a reopen.
        click_header(t, "Pivot")
        t.sleep(200)
        check("collapsing Pivot hides its sliders", not t.find(text="Pivot X %"))
        t.lua("app.command.EasymetricStudio()")
        t.lua("app.command.EasymetricStudio()")
        t.sleep(800)
        check("Pivot stays collapsed after the studio is reopened", not t.find(text="Pivot X %"))
        click_header(t, "Pivot")
        t.sleep(200)
        check("expanding Pivot shows its sliders again", bool(t.find(text="Pivot X %")))

        # Pop-out (Arin, 2026-12-05): the floating window used to squeeze the
        # Fields scroll area to 8 px under a fixed size hint on its column.
        t.lua('app.command.EasymetricStudio{ action = "previewFloat", mode = "pop" }')
        t.sleep(800)
        st = t.state()["studio"]
        check("pop-out floats the column", st["previewFloating"])
        fv = st["fieldsViewport"]
        check("floating Fields get a usable height", fv[3] >= 100, fv)
        render = t.find(cls="Button", text="&Render")
        check("floating footer sits under the Fields", render and render[0]["rect"][1] >= fv[1] + fv[3],
              (render, fv))
        t.lua('app.command.EasymetricStudio{ action = "previewFloat", mode = "dock" }')
        t.sleep(800)
        check("dock closes the floating window",
              not t.state()["studio"]["previewFloating"] and
              not [w for w in t.find(cls="ui::Window") if "Easymetric Preview" in (w["text"] or "")])

    return finish()


def finish():
    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except UiTestError as e:
        print("UiTestError:", e)
        sys.exit(2)
