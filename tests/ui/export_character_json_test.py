"""Export Sprite Sheet > Output: the "Character (Base-Variant)" data format shows the
Character name and Pivot fields (hidden for Hash/Array), and they are remembered per sprite.

Run: python tests/ui/export_character_json_test.py"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

TITLE = "Export Sprite Sheet"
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


def dialog_open(t):
    return bool([w for w in t.ui()["windows"] if w.get("text", "").startswith(TITLE)])


def shown(t, wid):
    return bool(t.find(wid=wid))


def pick_format(t, index):
    """Selects item `index` of the data format combobox (0 Hash, 1 Array, 2 Character)."""
    # The list pops up in its own native window (multiple-windows mode), so click it by
    # widget: the harness targets the right display.
    names = ["Hash", "Array", "Character (Base-Variant)"]
    t.click_widget(wid="data_format")
    t.sleep(250)
    t.click_widget(cls="ui::ListItem", text=names[index])
    t.sleep(250)


def main():
    try:
        with UiTest(timeout=120) as t:
            path = os.path.join(t.workdir, "Cadence-Basic_Animation.aseprite").replace("\\", "/")
            script = os.path.join(t.workdir, "mk.lua")
            with open(script, "w", encoding="utf-8") as f:
                f.write('local s = Sprite(32, 32) s:newEmptyFrame() '
                        's:newTag(1, 2).name = "Hit-Heavy" s:saveAs("%s")' % path)
            env = dict(os.environ, ASEPRITE_USER_FOLDER=t.user_dir)
            subprocess.run([t.exe, "-b", "--script", script], env=env, check=True)
            modal(t, 'app.command.OpenFile{ filename = "%s" }' % path)
            t.sleep(400)
            # Open the dialog on its Output section.
            t.lua('app.preferences.sprite_sheet.sections = "output"')

            modal(t, "app.command.ExportSpriteSheet()")
            t.wait_for(lambda: dialog_open(t))
            t.click_widget(wid="data_enabled")
            t.sleep(200)
            check("data format combobox is shown", shown(t, "data_format"))
            check("Character fields hidden for JSON Hash", not shown(t, "character_meta"))
            check("Item Filename shown for JSON Hash", shown(t, "data_filename_format"))

            pick_format(t, 2)
            check("Character fields shown for Character (Base-Variant)",
                  shown(t, "character_meta") and shown(t, "pivot_x") and shown(t, "pivot_y"))
            check("Center and Effect hidden for Character (effects only)",
                  not shown(t, "center_x") and not shown(t, "effect_name"))
            name = t.find(wid="character_name")
            check("Character name entry is shown", bool(name))
            check("Item Filename hidden for Character", not shown(t, "data_filename_format"))

            pick_format(t, 1)
            check("Character fields hidden again for JSON Array", not shown(t, "character_meta"))

            pick_format(t, 2)
            t.click_widget(wid="character_name")
            t.type("Minnie")
            t.click_widget(wid="pivot_x")
            t.key("a", mods="ctrl")
            t.type("96")
            t.click_widget(wid="pivot_y")
            t.key("a", mods="ctrl")
            t.type("128")
            t.click_widget(text="Export")
            t.wait_for(lambda: not dialog_open(t), timeout=15)
            t.sleep(500)

            jsons = [f for f in os.listdir(t.workdir) if f.endswith(".json")]
            check("JSON file written", bool(jsons), os.listdir(t.workdir))
            if jsons:
                import json
                with open(os.path.join(t.workdir, jsons[0]), "r", encoding="utf-8") as f:
                    data = json.load(f)
                ch = data.get("character", {})
                check("exported character name", ch.get("name") == "Minnie", ch.get("name"))
                check("exported pivot", ch.get("animation_pivot") == {"x": 96, "y": 128},
                      ch.get("animation_pivot"))
                check("no center in character JSON", "animation_center" not in ch, ch.keys())
                bases = [b["base_animation_name"] for b in ch.get("base_animation", [])]
                check("Hit-Heavy grouped as base Hit", bases == ["Hit"], bases)

            # Reopen: the values are remembered for this sprite.
            modal(t, "app.command.ExportSpriteSheet()")
            t.wait_for(lambda: dialog_open(t))
            name = t.find(wid="character_name")
            px = t.find(wid="pivot_x")
            check("format remembered (fields shown on reopen)", bool(name) and bool(px))
            check("name remembered", bool(name) and name[0].get("text") == "Minnie",
                  name and name[0].get("text"))
            check("pivot remembered", bool(px) and px[0].get("text") == "96",
                  px and px[0].get("text"))
            t.key("esc")
            t.wait_for(lambda: not dialog_open(t), timeout=10)

            # File > Export > Export Character Animation on a sprite with nested tags:
            # the dialog opens with Character JSON and both outputs already on.
            nested = os.path.join(t.workdir, "Cadence-Nested.aseprite").replace("\\", "/")
            with open(script, "w", encoding="utf-8") as f:
                f.write('local s = Sprite(32, 32) for i = 2, 6 do s:newEmptyFrame() end '
                        's:newTag(1, 4).name = "Hit" s:newTag(1, 2).name = "Normal" '
                        's:newTag(3, 4).name = "Heavy" s:newTag(5, 6).name = "Idle" '
                        's:saveAs("%s")' % nested)
            subprocess.run([t.exe, "-b", "--script", script], env=env, check=True)
            modal(t, 'app.command.OpenFile{ filename = "%s" }' % nested)
            t.sleep(400)

            t.click_widget(wid="file_menu")
            t.sleep(250)
            t.click_widget(cls="app::AppMenuItem", text="Export")
            t.sleep(250)
            t.click_widget(cls="app::AppMenuItem", text="Export Character Animation")
            t.wait_for(lambda: bool([w for w in t.ui()["windows"]
                                     if w.get("text", "").startswith("Export Character Animation")]),
                       timeout=10)
            check("menu opens the Export Character Animation dialog", True)
            de = t.find(wid="data_enabled")
            check("JSON data enabled", bool(de) and de[0].get("selected"), de)
            check("Character fields shown", shown(t, "character_meta"))
            check("Item Filename hidden in Export Character Animation",
                  not shown(t, "data_filename_format"))
            t.click_widget(text="Export")
            t.wait_for(lambda: not [w for w in t.ui()["windows"]
                                    if w.get("text", "").startswith("Export Character")],
                       timeout=15)
            t.sleep(500)
            out = os.path.join(t.workdir, "Cadence-Nested.json")
            check("JSON written next to the sprite", os.path.exists(out), os.listdir(t.workdir))
            if os.path.exists(out):
                import json
                with open(out, "r", encoding="utf-8") as f:
                    ch = json.load(f).get("character", {})
                bases = [(b["base_animation_name"],
                          [v["variant_animation_name"] for v in b["variant_animation"]])
                         for b in ch.get("base_animation", [])]
                check("covering tag is the base, inner tags its variants",
                      bases == [("Hit", ["Normal", "Heavy"]), ("Idle", ["Default"])], bases)
                files = [a["filename"] for b in ch.get("base_animation", [])
                         for v in b["variant_animation"] for a in v["animations"]]
                check("frames named after their variant",
                      files == ["Normal-0", "Normal-1", "Heavy-0", "Heavy-1", "Idle-0", "Idle-1"],
                      files)
            check("PNG written next to the sprite",
                  os.path.exists(os.path.join(t.workdir, "Cadence-Nested.png")))
    except UiTestError as e:
        check("ran without harness errors", False, e)

    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
