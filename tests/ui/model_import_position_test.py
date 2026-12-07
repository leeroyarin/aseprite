"""Import a supplied GLB in Model Studio and check in-place axis controls.

Run with an absolute GLB path as the first argument. This keeps private assets
out of the repository while exercising the actual file selector and renderer.
"""
import os
import json
import re
import sys
import shutil

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest  # noqa: E402


def center(rect):
    x, y, w, h = rect
    return x + w // 2, y + h // 2


def main(path):
    assert os.path.isfile(path) and path.lower().endswith(".glb"), path
    with UiTest(timeout=180) as t:
        t.dismiss_dialogs()
        source = os.path.join(t.workdir, "model.glb")
        shutil.copyfile(path, source)
        t.lua("app.activeSprite = Sprite(128, 128); app.command.EasymetricModelStudio()")
        t.sleep(500)
        t.lua("app.preferences.file_selector.current_folder = " +
              json.dumps(os.path.dirname(source).replace("\\", "/")) +
              "; app.preferences.experimental.use_native_file_dialog = false")
        button = t.find(text="Import 3D Model...")[0]
        t.click(*center(button["rect"]))
        t.sleep(500)
        name = next(w for w in t.find(cls="Entry") if w["id"] == "file_name")
        t.click(*center(name["rect"]))
        t.type("model.glb")
        t.key("enter")
        t.sleep(4000)
        labels = [w["text"] for w in t.find(cls="Label")]
        assert "GLB embedded. See Import Report for warnings." in labels, labels[-5:]
        assert not any("Decoded textures exceed" in text for text in labels), labels[-5:]
        print("PASS supplied GLB imports")
        assert t.find(cls="Preview"), "Model preview is missing"
        print("PASS model preview exists")
        t.click(*center(t.find(text="Import Report")[0]["rect"]))
        report = t.ui()["windows"][0]
        assert "Embedded textures were reduced" not in json.dumps(report), report
        print("PASS repeated image references retain full resolution")
        t.key("enter")
        t.click(*center(t.find(text="Animation")[0]["rect"]))
        for axis in "XYZ":
            control = t.find(cls="CheckBox", text=f"Hold {axis} Position")
            assert len(control) == 1 and not control[0]["selected"], control
        print("PASS X/Y/Z hold controls default off")
        for axis in "XZ":
            control = t.find(cls="CheckBox", text=f"Hold {axis} Position")[0]
            t.click(*center(control["rect"]))
            assert t.find(cls="CheckBox", text=f"Hold {axis} Position")[0]["selected"]
        print("PASS X and Z locks can be selected separately")
        t.click(*center(t.find(text="Exit Studio")[0]["rect"]))
        t.lua("app.command.EasymetricModelStudio()")
        t.click(*center(t.find(text="Animation")[0]["rect"]))
        for axis, expected in (("X", True), ("Y", False), ("Z", True)):
            assert t.find(cls="CheckBox", text=f"Hold {axis} Position")[0]["selected"] == expected
        print("PASS axis choices persist after reopening")
        t.click(*center(t.find(text="Rest Pose")[0]["rect"]))
        t.key("down")
        t.key("enter")
        assert t.find(text="human_000026"), "first imported clip was not selected"
        print("PASS imported clip can be selected with locks active")
        t.click(*center(t.find(text="Bake Sequence")[0]["rect"]))
        t.sleep(3000)
        baked = t.lua('''
local s = app.activeSprite
local first = s.layers[1]:cel(1).image
local last = s.layers[1]:cel(#s.frames).image
local opaque, changed = 0, 0
for y = 0, first.height - 1 do
  for x = 0, first.width - 1 do
    local a, b = first:getPixel(x, y), last:getPixel(x, y)
    if app.pixelColor.rgbaA(a) > 0 then opaque = opaque + 1 end
    if a ~= b then changed = changed + 1 end
  end
end
print(string.format('BAKE=%d,%d,%d', #s.frames, opaque, changed))
''')
        match = re.search(r"BAKE=(\d+),(\d+),(\d+)", baked)
        assert match and all(int(n) > 0 for n in match.groups()), baked
        assert int(match.group(1)) > 1, baked
        print(f"PASS locked clip bakes {match.group(1)} nonempty, animated frames")
        t.screenshot(os.path.join(HERE, "..", "..", "build", "model_import_ui.png"))


if __name__ == "__main__":
    main(sys.argv[1])
