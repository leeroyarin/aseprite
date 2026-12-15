"""Smart Object "Override with source durations": Layer Properties toggle, playback timing,
sprite sheet + GIF export durations. The host's stored frame durations must stay unchanged.

Run: python tests/ui/smart_override_durations_test.py"""
import json
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "ui-test"))
from uitest import UiTest, UiTestError  # noqa: E402

results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + ((" -- " + str(detail)) if not cond else ""))


SOURCE_LUA = """
local s = Sprite(2, 2)
s:newEmptyFrame(2)
for f = 1, 2 do
  local img = Image(2, 2)
  img:clear(Color{ r = 255, g = 0, b = 0, a = 255 })
  if s.layers[1]:cel(f) then s:deleteCel(s.layers[1], f) end
  s:newCel(s.layers[1], f, img)
end
s.frames[1].duration = 0.3
s.frames[2].duration = 0.5
s:saveAs(%s)
"""

HOST_LUA = """
local h = Sprite(8, 8)
for i = 2, 4 do h:newEmptyFrame(i) end
for i = 1, 4 do h.frames[i].duration = 0.05 end
app.command.PlaceSmartObject{ filename = %s, ui = false }
"""

# Counts frame changes during playback with a 5 ms polling timer.
PLAY_START = """
app.frame = 1
_G.__changes = 0
_G.__last = app.frame.frameNumber
_G.__timer = Timer{ interval = 0.005, ontick = function()
  if app.frame.frameNumber ~= _G.__last then
    _G.__changes = _G.__changes + 1
    _G.__last = app.frame.frameNumber
  end
end }
_G.__timer:start()
app.command.PlayAnimation()
"""

PLAY_STOP = """
app.command.PlayAnimation()
_G.__timer:stop()
print(_G.__changes)
"""


def last_line(out):
    return out.strip().splitlines()[-1]


def gif_delays(path):
    """Delays (1/100 s) from each Graphic Control Extension block."""
    data = open(path, "rb").read()
    delays, i = [], 0
    while True:
        i = data.find(b"\x21\xf9\x04", i)
        if i < 0:
            return delays
        delays.append(struct.unpack_from("<H", data, i + 4)[0])
        i += 8


def save_gif(t, path):
    """Save a GIF copy. Even with ui=false the "gif doesn't support layers" warning (Yes) and
    GIF Options (OK) show, so answer them. Select buttons by text: the harness uses "id" for
    its own request id."""
    try:
        t.lua("app.command.SaveFileCopyAs{ ui = false, filename = %s }" % json.dumps(path))
    except UiTestError as e:
        if "no result" not in str(e):
            raise
    for _ in range(20):
        if os.path.exists(path):
            break
        for label in ("Yes", "&Yes", "OK", "&OK"):
            if t.find(text=label):
                t.click_widget(text=label)
                break
        t.sleep(300)
    t.wait_for(lambda: os.path.exists(path) and os.path.getsize(path) > 0, timeout=10)
    t.sleep(300)


def measure_playback(t, ms=1300):
    t.lua(PLAY_START)
    t.sleep(ms)
    return int(last_line(t.lua(PLAY_STOP)))


def main():
    with UiTest(timeout=120) as t:
        src = os.path.join(t.workdir, "timing-source.aseprite").replace("\\", "/")
        setup = os.path.join(t.workdir, "source.lua")
        with open(setup, "w") as f:
            f.write(SOURCE_LUA % json.dumps(src))
        env = dict(os.environ, ASEPRITE_USER_FOLDER=t.user_dir)
        subprocess.run([t.exe, "-b", "--script", setup], env=env, check=True)
        t.lua(HOST_LUA % json.dumps(src))
        t.sleep(300)

        check("smart object placed, override off by default",
              last_line(t.lua("print(app.activeLayer.isSmartObject and "
                              "tostring(app.activeLayer.smartObjectOverrideDurations))")) == "false")

        # --- Layer Properties (what double-clicking the layer opens) -------------------------
        try:
            t.lua("app.command.LayerProperties()")
        except UiTestError as e:
            if "no result" not in str(e):
                raise
        t.wait_for(lambda: t.find(text="Override with source durations"))
        box = t.find(text="Override with source durations")[0]
        check("toggle shown in Layer Properties, unchecked", not box["selected"] and box["enabled"], box)
        t.click_widget(text="Override with source durations")
        t.sleep(300)
        check("clicking the toggle turns the override on",
              last_line(t.lua("print(app.activeLayer.smartObjectOverrideDurations)")) == "true")
        check("toggle shows checked",
              t.find(text="Override with source durations")[0]["selected"])
        t.key("esc")
        t.sleep(300)

        out = last_line(t.lua("app.undo() local a = app.activeLayer.smartObjectOverrideDurations "
                              "app.redo() print(tostring(a) .. ',' .. "
                              "tostring(app.activeLayer.smartObjectOverrideDurations))"))
        check("toggle is undoable (undo off, redo on)", out == "false,true", out)

        # --- Playback ---------------------------------------------------------------------
        # Source timing 300/500/300/500 ms: ~3 changes in 1.3 s. Host timing 50 ms: ~26.
        on = measure_playback(t)
        check("playback uses source durations when on", 1 <= on <= 5, on)
        t.lua("app.activeLayer.smartObjectOverrideDurations = false")
        off = measure_playback(t)
        check("playback uses host durations when off", off >= 12, off)
        t.lua("app.activeLayer.smartObjectOverrideDurations = true")

        # --- Export -------------------------------------------------------------------------
        gif = os.path.join(t.workdir, "anim.gif").replace("\\", "/")
        save_gif(t, gif)
        delays = gif_delays(gif)
        check("GIF uses source durations", delays == [30, 50, 30, 50], delays)

        sheet = os.path.join(t.workdir, "sheet.png").replace("\\", "/")
        data = os.path.join(t.workdir, "sheet.json").replace("\\", "/")
        t.lua("app.command.ExportSpriteSheet{ ui = false, askOverwrite = false, "
              "type = SpriteSheetType.HORIZONTAL, textureFilename = %s, dataFilename = %s, "
              "dataFormat = SpriteSheetDataFormat.JSON_ARRAY }" % (json.dumps(sheet), json.dumps(data)))
        t.wait_for(lambda: os.path.exists(data), timeout=10)
        t.sleep(300)
        frames = json.load(open(data))["frames"]
        durs = [fr["duration"] for fr in frames]
        check("sprite sheet JSON uses source durations", durs == [300, 500, 300, 500], durs)

        stored = last_line(t.lua("local d = {} for i, f in ipairs(app.activeSprite.frames) do "
                                 "d[i] = math.floor(f.duration * 1000 + 0.5) end "
                                 "print(table.concat(d, ','))"))
        check("host frame durations unchanged", stored == "50,50,50,50", stored)

        # --- Frame Properties: per-frame "keep this duration" ---------------------------
        name = last_line(t.lua("print(app.activeLayer.name)"))
        try:
            t.lua('app.command.FrameProperties{ frame = "2" }')
        except UiTestError as e:
            if "no result" not in str(e):
                raise
        keep_text = "Keep this duration (override the Smart Object)"
        t.wait_for(lambda: t.find(text=keep_text))
        timing = '500 ms from "%s"' % name
        check("Frame Properties shows the Smart Object timing", t.find(text=timing),
              [w["text"] for w in t.find(cls="ui::Label")])
        check("'Plays for' shows the source duration", t.find(text="500 ms"))
        keep = t.find(text=keep_text)[0]
        check("keep checkbox shown, unchecked", not keep["selected"] and keep["enabled"], keep)
        t.click_widget(text=keep_text)
        t.sleep(200)
        check("checking it makes 'Plays for' show the frame's own duration",
              t.find(text="50 ms"))
        t.click_widget(text="OK")
        t.sleep(300)
        out = last_line(t.lua("local f = app.activeSprite.frames[2] "
                              "print(tostring(f.keepSmartObjectDuration) .. ',' .. "
                              "math.floor(f.playDuration * 1000 + 0.5) .. ',' .. "
                              "tostring(app.activeSprite.frames[1].keepSmartObjectDuration))"))
        check("frame 2 keeps its own duration (frame 1 untouched)", out == "true,50,false", out)

        gif3 = os.path.join(t.workdir, "kept.gif").replace("\\", "/")
        save_gif(t, gif3)
        delays = gif_delays(gif3)
        check("GIF: kept frame uses its own duration", delays == [30, 5, 30, 50], delays)

        out = last_line(t.lua("app.undo() local a = app.activeSprite.frames[2].keepSmartObjectDuration "
                              "app.redo() print(tostring(a) .. ',' .. "
                              "tostring(app.activeSprite.frames[2].keepSmartObjectDuration))"))
        check("keep checkbox is undoable", out == "false,true", out)

        out = last_line(t.lua("app.activeSprite.frames[2].keepSmartObjectDuration = false "
                              "print(math.floor(app.activeSprite.frames[2].playDuration * 1000 + 0.5))"))
        check("Lua can clear the keep flag", out == "500", out)

        # Moving a kept frame carries its flag with it.
        out = last_line(t.lua("local s = app.activeSprite "
                              "s.frames[1].keepSmartObjectDuration = true "
                              "app.range:clear() app.frame = 1 "
                              "local d = {} for i, f in ipairs(s.frames) do "
                              "d[i] = f.keepSmartObjectDuration and 1 or 0 end print(table.concat(d, ','))"))
        check("flag set on frame 1", out == "1,0,0,0", out)
        out = last_line(t.lua("local s = app.activeSprite app.transaction(function() "
                              "s:newFrame(1) end) "
                              "local d = {} for i, f in ipairs(s.frames) do "
                              "d[i] = f.keepSmartObjectDuration and 1 or 0 end print(table.concat(d, ','))"))
        check("copying a kept frame copies its flag", out == "1,1,0,0,0", out)
        t.lua("app.undo()")
        t.lua("app.command.Timeline{ open = true }")  # app.range needs the timeline
        out = last_line(t.lua("local s = app.activeSprite "
                              "app.range.frames = { s.frames[1], s.frames[2], s.frames[3], s.frames[4] } "
                              "app.command.ReverseFrames() "
                              "local d = {} for i, f in ipairs(s.frames) do "
                              "d[i] = f.keepSmartObjectDuration and 1 or 0 end print(table.concat(d, ','))"))
        check("reordering frames moves the flag with its frame", out == "0,0,0,1", out)
        t.lua("app.undo() app.undo() app.range:clear()")

        # Hidden Smart Objects do not override.
        t.lua("app.activeLayer.isVisible = false")
        gif2 = os.path.join(t.workdir, "hidden.gif").replace("\\", "/")
        save_gif(t, gif2)
        delays = gif_delays(gif2)
        check("hidden Smart Object does not override", delays == [5, 5, 5, 5], delays)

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
