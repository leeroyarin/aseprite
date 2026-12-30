"""File > Export > Export Special Effect (Effect + Center fields, no Pivot; remembered per
sprite) and File > Export > Merge Effects (effect files listed, another effect refused,
Remove, the result preview, the merged effect JSON).

Run: python tests/ui/export_effect_test.py"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + ((" -- " + str(detail)) if not cond else ""))


def modal(t, code):
    try:
        t.lua(code)
    except UiTestError as e:  # Modal dialogs and file loading: the Lua call never reports back
        if "no result" not in str(e):
            raise


def window_open(t, title):
    return bool([w for w in t.ui()["windows"] if w.get("text", "").startswith(title)])


def shown(t, wid):
    return bool(t.find(wid=wid))


def menu(t, *items):
    t.click_widget(wid="file_menu")
    t.sleep(250)
    for item in items:
        t.click_widget(cls="app::AppMenuItem", text=item)
        t.sleep(250)


def load_json(path):
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


def main():
    try:
        with UiTest(timeout=120) as t:
            wd = t.workdir.replace("\\", "/")
            script = os.path.join(t.workdir, "mk.lua")
            with open(script, "w", encoding="utf-8") as f:
                f.write('''
local function mk(fn, frames, tags)
  local s = Sprite(32, 32)
  for i = 2, frames do s:newEmptyFrame() end
  for _, t in ipairs(tags) do s:newTag(t[1], t[2]).name = t[3] end
  s:saveAs(fn)
  return s
end
mk("%(wd)s/Cadence-Slash.aseprite", 4,
   { {1, 2, "Harmony"}, {3, 4, "Beat"} })
local function fx(name)
  local s = mk("%(wd)s/" .. name .. ".aseprite", 4, { {1, 2, "Harmony"}, {3, 4, "Beat"} })
  app.command.ExportSpriteSheet{ ui=false, type=SpriteSheetType.ROWS,
    dataFormat=SpriteSheetDataFormat.EFFECT_JSON, centerX=32, centerY=40, pivotX=50, pivotY=60,
    dataFilename="%(wd)s/" .. name .. ".json", textureFilename="%(wd)s/" .. name .. ".png" }
  s:close()
end
fx("Minnie-Slash")
fx("Hiroto-Spark")
''' % {"wd": wd})
            env = dict(os.environ, ASEPRITE_USER_FOLDER=t.user_dir)
            subprocess.run([t.exe, "-b", "--script", script], env=env, check=True)

            modal(t, 'app.command.OpenFile{ filename = "%s/Cadence-Slash.aseprite" }' % wd)
            t.sleep(400)
            t.lua('app.preferences.sprite_sheet.sections = "output"')

            # --- Export Special Effect ---
            menu(t, "Export", "Export Special Effect")
            t.wait_for(lambda: window_open(t, "Export Special Effect"), timeout=10)
            check("menu opens Export Special Effect", True)
            de = t.find(wid="data_enabled")
            check("JSON data enabled", bool(de) and de[0].get("selected"), de)
            check("Effect name and Center shown",
                  shown(t, "effect_name") and shown(t, "center_x") and shown(t, "center_y"))
            check("Pivot shown for effects (the character's point)",
                  shown(t, "pivot_x") and shown(t, "pivot_y"))
            check("Item Filename hidden", not shown(t, "data_filename_format"))
            t.click_widget(wid="pivot_x")
            t.key("a", mods="ctrl")
            t.type("96")
            t.click_widget(wid="pivot_y")
            t.key("a", mods="ctrl")
            t.type("128")
            t.click_widget(wid="center_x")
            t.key("a", mods="ctrl")
            t.type("32")
            t.click_widget(wid="center_y")
            t.key("a", mods="ctrl")
            t.type("40")
            t.click_widget(text="Export")
            t.wait_for(lambda: not window_open(t, "Export Special"), timeout=15)
            t.sleep(500)

            effect_json = os.path.join(t.workdir, "Cadence-Slash.json")
            check("effect JSON written next to the sprite", os.path.exists(effect_json))
            if os.path.exists(effect_json):
                fx = load_json(effect_json).get("effect", {})
                chars = fx.get("character")
                check("effect name and character from the file name",
                      fx.get("name") == "Slash" and isinstance(chars, list) and len(chars) == 1
                      and chars[0].get("name") == "Cadence", fx)
                check("effect center", fx.get("animation_center") == {"x": 32, "y": 40},
                      fx.get("animation_center"))
                check("character entry: pivot and offset = pivot - center",
                      bool(chars) and chars[0].get("animation_pivot") == {"x": 96, "y": 128}
                      and chars[0].get("offset") == {"x": 64, "y": 88}, chars)

            modal(t, "app.command.ExportSpecialEffect()")
            t.wait_for(lambda: window_open(t, "Export Special Effect"), timeout=10)
            cx = t.find(wid="center_x")
            check("center remembered", bool(cx) and cx[0].get("text") == "32",
                  cx and cx[0].get("text"))
            t.key("esc")
            t.wait_for(lambda: not window_open(t, "Export Special"), timeout=10)

            # --- Merge Effects ---
            merged = wd + "/merged.json"
            files = ";".join("%s/%s.json" % (wd, n)
                             for n in ("Cadence-Slash", "Minnie-Slash", "Hiroto-Spark"))
            t.lua('app.preferences.merge_effects.effects = "%s"' % files)
            t.lua('app.preferences.merge_effects.output = "%s"' % merged)
            menu(t, "Export", "Merge Effects...")
            t.wait_for(lambda: window_open(t, "Merge Effects"), timeout=10)
            check("menu opens Merge Effects", True)
            check("no character JSON or match rows",
                  not shown(t, "character_file") and not t.find(cls="ui::ComboBoxEntry"))

            items = [w.get("text") for w in t.find(cls="ui::ListItem")]
            check("effect files listed",
                  items == ["Cadence-Slash.json", "Minnie-Slash.json", "Hiroto-Spark.json"], items)

            def result_lines():
                return [w.get("text") for w in t.find(cls="ui::Label")
                        if w.get("text", "").startswith(("Slash:", "Spark:"))]

            def status_text():
                st = t.find(wid="status")
                return st[0].get("text", "") if st else ""

            def merge_enabled():
                mb = t.find(wid="merge_button")
                return bool(mb) and mb[0].get("enabled", True)
            check("another effect refused",
                  status_text().startswith("Hiroto-Spark.json is the effect") and not result_lines()
                  and not merge_enabled(), (status_text(), result_lines()))

            t.click_widget(cls="ui::ListItem", text="Hiroto-Spark.json")
            t.sleep(200)
            t.click_widget(wid="remove_effect")
            t.sleep(300)
            lines = result_lines()
            check("one effect with both characters", lines == ["Slash: Cadence, Minnie"], lines)
            check("Merge enabled again", merge_enabled() and status_text() == "", status_text())

            t.click_widget(wid="merge_button")
            t.wait_for(lambda: not window_open(t, "Merge Effects"), timeout=15)
            t.sleep(300)
            check("merged JSON written", os.path.exists(merged))
            if os.path.exists(merged):
                doc = load_json(merged)
                fx = doc.get("effect", {})
                check("one effect object, like an export",
                      "effects" not in doc and fx.get("name") == "Slash" and "meta" in doc,
                      list(doc.keys()))
                chars = [(c["name"], c["animation_pivot"], c["offset"])
                         for c in fx.get("character", [])]
                check("character list with pivots and offsets",
                      chars == [("Cadence", {"x": 96, "y": 128}, {"x": 64, "y": 88}),
                                ("Minnie", {"x": 50, "y": 60}, {"x": 18, "y": 20})], chars)
                check("first export's frames and meta",
                      doc.get("meta", {}).get("image") == "Cadence-Slash.png"
                      and [s["state_name"] for s in fx.get("states", [])] == ["Harmony", "Beat"],
                      doc.get("meta", {}).get("image"))
            out = t.lua("print(app.preferences.merge_effects.output)").strip()
            check("output remembered", str(out).replace("\\", "/") == merged, out)
            fx_pref = t.lua("print(app.preferences.merge_effects.effects)").strip()
            check("effect list remembered", fx_pref.count(";") == 1, fx_pref)
    except UiTestError as e:
        check("ran without harness errors", False, e)

    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
