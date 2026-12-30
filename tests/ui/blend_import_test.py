"""Imports a .blend in Model Studio through the user's own Blender.

    set BLENDER_PATH=C:\\...\\blender.exe      (or have Blender installed)
    python tests/ui/blend_import_test.py

The character is made on the spot by blend_fixture.py (skinned body, cloth
skirt, hair on a bone, shape key, root motion). The parts run in parallel.
"""
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import traceback
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(REPO, "tools", "ui-test"))
from uitest import UiTest, UiTestError, rect_center  # noqa: E402

FIXTURE = os.path.join(HERE, "blend_fixture.py")
IMPORTER = os.path.join(REPO, "data", "easymetric", "blender_import.py")


def find_blender():
    found = [os.environ.get("BLENDER_PATH", ""), shutil.which("blender") or ""]
    found += sorted(glob.glob(r"C:\Program Files\Blender Foundation\*\blender.exe"), reverse=True)
    for path in found:
        if os.path.isfile(path):
            return path
    sys.exit("SKIP: set BLENDER_PATH to blender.exe")


BLENDER = find_blender()


def blender(script, *args):
    r = subprocess.run([BLENDER, "-b", "--factory-startup", "--python-exit-code", "3", "--python",
                        script, "--", *args], capture_output=True, text=True, encoding="utf-8",
                       errors="replace", stdin=subprocess.DEVNULL, timeout=90)
    assert r.returncode == 0, r.stdout[-2000:] + r.stderr[-2000:]
    return r.stdout


def digest(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def exporter(folder):
    """The GLB has every vertex where Blender has it, on every frame."""
    work = os.path.join(folder, "work")
    os.makedirs(work)
    blend, out = os.path.join(folder, "one", "hero one.blend"), os.path.join(folder, "hero.glb")
    job = {"input": blend, "workdir": work, "output": out, "maxBytes": 32 << 20,
           "report": os.path.join(folder, "report.json"),
           "progress": os.path.join(folder, "progress.txt")}
    with open(os.path.join(folder, "job.json"), "w", encoding="utf-8") as f:
        json.dump(job, f)
    blender(IMPORTER, os.path.join(folder, "job.json"))
    with open(job["report"], encoding="utf-8") as f:
        report = json.load(f)
    assert report["ok"], report
    assert {c["name"]: c["loop"] for c in report["clips"]} == {
        "Timeline": False, "Raise": False, "Walk": True}, report["clips"]
    print("PASS every animation is imported, and only the walk loops")
    result = json.loads(re.search(r"CHECK (.*)", blender(FIXTURE, "check", blend, out)).group(1))
    assert set(result["worst"]) == {"Body", "Skirt", "Hair", "Cape"}, result
    assert all(e < 1e-4 for e in result["worst"].values()), result
    assert all(m > 0.05 for m in result["moved"].values()), result
    assert result["time_bases"] == 1, result
    print("PASS body, cloth, hair and shape key match Blender on every frame (worst %.5f mm)" %
          (max(result["worst"].values()) * 1000))
    assert result["normals"] == {"Body": [False], "Skirt": [False], "Hair": [False],
                                 "Cape": [True]}, result
    print("PASS flat faces stay flat and smooth ones smooth")


def open_studio(t):
    t.dismiss_dialogs()
    t.lua("app.activeSprite = Sprite(64, 64); app.command.EasymetricModelStudio()")
    t.sleep(400)
    t.lua("app.preferences.experimental.use_native_file_dialog = false")


def labels(t):
    return [w["text"] for w in t.find(cls="Label")]


def click(t, text):
    t.click(*rect_center(t.find(text=text)[0]["rect"]))


def shown(t, text):
    return bool(t.find(text=text))


def pick(t, folder, name):
    assert [n for n in os.listdir(folder) if n.endswith(".blend")] == [name]
    t.lua("app.preferences.file_selector.current_folder = " +
          json.dumps(folder.replace("\\", "/"), ensure_ascii=False))
    click(t, "Import 3D Model...")
    t.sleep(400)
    entry = next(w for w in t.find(cls="Entry") if w["id"] == "file_name")
    t.click(*rect_center(entry["rect"]))
    t.type(name)
    t.key("enter")


def wait_label(t, text, timeout=25):
    try:
        return t.wait_for(lambda: next((x for x in labels(t) if text in x), None), timeout, 0.3)
    except UiTestError:
        raise UiTestError("%r not shown; labels: %s" % (text, [x for x in labels(t) if x][-12:]))


def blenders_of(t):
    """Blender processes started by this test's Aseprite."""
    out = subprocess.run(
        ["powershell", "-NoProfile", "-Command",
         "(Get-CimInstance Win32_Process -Filter 'ParentProcessId=%d').Name" % t.proc.pid],
        capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout
    return [n for n in out.split() if n.lower().startswith("blender")]


def scene(t):
    return json.loads(t.lua(
        'print(app.activeSprite.properties("aseprite2.easymetric.model").scene)').strip())


def studio(folder):
    blend = os.path.join(folder, "one", "hero one.blend")
    before = digest(blend)
    with UiTest(timeout=90, env={"BLENDER_PATH": BLENDER}) as t:
        open_studio(t)
        assert not shown(t, "Reload from Blender")
        pick(t, os.path.join(folder, "one"), "hero one.blend")
        wait_label(t, "Imported from Blender with 3 animation(s).")
        assert digest(blend) == before and not os.path.exists(blend + "1")
        print("PASS .blend imports in Studio and the file is not touched")
        click(t, "Import Report")
        t.sleep(200)
        report = " ".join(labels(t))
        assert "Timeline, Raise, Walk" in report and "Root Motion" in report, report
        t.key("enter")
        print("PASS the report lists the animations")

        t.lua("app.command.EasymetricModelStudio()")  # Leave, change the camera, return.
        t.sleep(200)
        if shown(t, "Import 3D Model..."):
            click(t, "Exit Studio")
        t.lua('''local p = app.activeSprite.properties("aseprite2.easymetric.model")
p.scene = p.scene:gsub('"yaw": [^,}]+', '"yaw": 90'):gsub('"pitch": [^,}]+', '"pitch": 10')
  :gsub('"groundShadow": true', '"groundShadow": false')''')
        t.lua("app.command.EasymetricModelStudio()")
        t.sleep(500)
        click(t, "Animation")
        for name in ("Timeline", "Raise"):  # The clip list closes after each key.
            click(t, name)
            t.sleep(150)
            t.key("down")
            t.key("enter")
            t.sleep(200)
        assert shown(t, "Walk"), "Walk was not selected"
        saved = scene(t)
        click(t, "Reload from Blender")
        t.sleep(1500)
        wait_label(t, "Imported from Blender with 3 animation(s).")
        after = scene(t)
        assert after["clip"] == saved["clip"] == 2, (saved, after)
        for key in ("yaw", "pitch", "framing", "target", "lights", "width", "end"):
            assert after[key] == saved[key], (key, saved[key], after[key])
        assert after["yaw"] == 90
        print("PASS Reload from Blender keeps the camera, lights and the selected animation")

        sprites = t.lua("print(#app.sprites)")
        click(t, "Bake Sequence")
        t.wait_for(lambda: t.lua("print(#app.sprites)") != sprites, 30)
        out = t.lua('''
local s, seen, n, empty = app.activeSprite, {}, 0, 0
for i = 1, #s.frames do
  local im = Image(s.width, s.height, ColorMode.RGB)
  im:drawSprite(s, i)
  if im:isEmpty() then empty = empty + 1 end
  if not seen[im.bytes] then seen[im.bytes] = true; n = n + 1 end
end
print(string.format('BAKE=%d,%d,%d', #s.frames, empty, n))''')
        frames, empty, different = map(int, re.search(r"BAKE=(\d+),(\d+),(\d+)", out).groups())
        assert frames >= 6 and empty == 0 and different >= frames - 1, out
        print("PASS the walk bakes %d animated frames" % frames)


def errors(folder):
    with UiTest(timeout=90, env={"BLENDER_PATH": BLENDER}) as t:
        open_studio(t)
        pick(t, os.path.join(folder, "empty"), "empty.blend")
        wait_label(t, "no visible meshes")
        t.key("enter")
        print("PASS a file without meshes says so")

        temp = set(glob.glob(os.path.join(tempfile.gettempdir(), "aseprite-blend-*")))
        pick(t, os.path.join(folder, "long"), "long.blend")
        t.wait_for(lambda: blenders_of(t), 15, 0.2)
        mine = set(glob.glob(os.path.join(tempfile.gettempdir(), "aseprite-blend-*"))) - temp
        assert mine, "no work folder"
        t.sleep(700)
        assert shown(t, "Cancel")
        t.key("esc")
        t.wait_for(lambda: not blenders_of(t), 4, 0.2)
        t.wait_for(lambda: not any(os.path.exists(p) for p in mine), 10, 0.2)
        assert "No model imported" in labels(t), labels(t)
        print("PASS Cancel stops Blender and leaves nothing behind")


def missing(folder):
    # Hide any installed copy from the app.
    env = {"BLENDER_PATH": "", "PATH": os.environ["SystemRoot"] + r"\System32",
           "ProgramFiles": folder, "LOCALAPPDATA": folder}
    with UiTest(timeout=60, env=env) as t:
        open_studio(t)
        pick(t, os.path.join(folder, "one"), "hero one.blend")
        try:
            wait_label(t, "uses your own copy of Blender", 8)
        except UiTestError:
            if any("Imported from Blender" in x for x in labels(t)):
                print("SKIP missing Blender: a copy is registered for .blend files")
                return
            raise
        assert shown(t, "Locate..."), "no way to locate Blender"
        t.key("esc")
        t.sleep(200)
        assert not shown(t, "Locate...") and "No model imported" in labels(t)
        print("PASS without Blender it explains what to do")


def run(part):
    try:
        part[0](part[1])
        return True
    except Exception:
        print("FAIL %s\n%s" % (part[0].__name__, traceback.format_exc()))
        return False


def main():
    base = tempfile.mkdtemp(prefix="blend test \u00e5\u00e9 ")
    try:
        # One folder per file: the test can't type in the file dialog, Enter
        # takes the only file.
        make = [("make", "one/hero one.blend"), ("empty", "empty/empty.blend"),
                ("make", "long/long.blend", "1500")]
        for a in make:
            os.makedirs(os.path.join(base, os.path.dirname(a[1])))
        with ThreadPoolExecutor(4) as pool:
            list(pool.map(lambda a: blender(FIXTURE, a[0], os.path.join(base, a[1]), *a[2:]), make))
            ok = list(pool.map(run, [(f, base) for f in (exporter, studio, errors, missing)]))
        print("%d of %d parts passed" % (sum(ok), len(ok)))
        return 0 if all(ok) else 1
    finally:
        shutil.rmtree(base, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
