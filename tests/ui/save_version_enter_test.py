"""Quick keyboard actions in Save Version: the note field has the focus as soon as the
dialog opens, Enter saves the version with that note, Esc cancels.

Run: python tests/ui/save_version_enter_test.py"""
import glob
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


def open_dialog(t):
    try:
        t.lua("app.command.SaveVersion()")
    except UiTestError as e:  # Modal dialog: the Lua call returns after it closes
        if "no result" not in str(e):
            raise
    t.wait_for(lambda: [w for w in t.ui()["windows"] if w.get("text") == "Save Version"])


def dialog_open(t):
    return bool([w for w in t.ui()["windows"] if w.get("text") == "Save Version"])


def notes(workdir):
    out = []
    for m in glob.glob(os.path.join(workdir, "**", "manifest.json"), recursive=True):
        with open(m, "r", encoding="utf-8") as f:
            data = json.load(f)
        out += [v.get("note") for v in data.get("versions", [])]
    return out


def main():
    try:
        with UiTest(timeout=120) as t:
            path = os.path.join(t.workdir, "verdoc.aseprite").replace("\\", "/")
            script = os.path.join(t.workdir, "mk.lua")
            with open(script, "w", encoding="utf-8") as f:
                f.write('local s = Sprite(16, 16) s:saveAs("%s")' % path)
            env = dict(os.environ, ASEPRITE_USER_FOLDER=t.user_dir)
            subprocess.run([t.exe, "-b", "--script", script], env=env, check=True)
            try:
                t.lua('app.command.OpenFile{ filename = "%s" }' % path)
            except UiTestError as e:  # Loading runs a nested UI loop
                if "no result" not in str(e):
                    raise
            t.sleep(400)

            open_dialog(t)
            t.type("quick note 1")
            t.key("enter")
            t.sleep(500)
            check("Enter closes the Save Version dialog", not dialog_open(t))
            n = notes(t.workdir)
            check("Enter saves the version with the typed note", "quick note 1" in n, n)

            open_dialog(t)
            t.type("cancelled")
            t.key("esc")
            t.sleep(500)
            check("Esc closes the dialog", not dialog_open(t))
            n = notes(t.workdir)
            check("Esc doesn't save a version", "cancelled" not in n and len(n) == 1, n)
    except UiTestError as e:
        check("ran without harness errors", False, e)

    failed = [r for r in results if not r[1]]
    print("\n%d/%d passed" % (len(results) - len(failed), len(results)))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
