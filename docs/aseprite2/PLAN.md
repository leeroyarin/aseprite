# Aseprite 2.0 — Plan

Status of each phase lives in [HANDOFF.md](HANDOFF.md). This file = design. Change design here, not in HANDOFF.

## Goals
1. MCP server so AI agents (Antigravity, Claude Desktop/Code, Cursor, …) drive a **running** Aseprite 2.0.
2. PixelLab Aseprite extension (user-owned, proprietary) auto-installed into 2.0 and reachable by agents.
3. Save multiple versions of same project file; browse/restore/open/delete them.
4. Rebrand as "Aseprite 2.0" without clashing with a stock Aseprite install.

## Decisions (locked unless user says otherwise)
| Topic | Decision |
|---|---|
| PixelLab | Use user's own `.aseprite-extension`; auto-install at first launch; expose its commands through MCP. Never committed. |
| Versioning | Native C++ (`src/app/versions/`), commands `SaveVersion`, `VersionHistory`, `RestoreVersion`, `OpenVersion`, `DeleteVersion`. Storage `<dir>/<name>.versions/` (see VERSIONING.md). |
| MCP server | Node.js + TypeScript, `@modelcontextprotocol/sdk`, stdio transport. Location `tools/aseprite2-mcp/`. |
| Transport to app | Lua `WebSocket` in Aseprite is client-only ⇒ MCP server hosts WS server on `127.0.0.1:8765`; bundled Lua extension connects in, auto-reconnects. Token auth. |
| Branding | Name "Aseprite 2.0", version "2.0" (`2.0-dev` from git builds), exe stays `aseprite.exe`, user config dir `%APPDATA%\Aseprite2` / `~/.config/aseprite2` / `~/Library/Application Support/Aseprite 2.0`. |
| Port | 8765 (env `ASEPRITE2_MCP_PORT` overrides on server; pref overrides on bridge). |
| `lua.exec` | Exists, **disabled by default**; user enables in Help > AI Bridge. |
| Restore | Auto-snapshot current state as a version (note "Auto-backup before restore"), then replace current document content from the chosen version. |

## Architecture

```
AI agent ──MCP stdio──> tools/aseprite2-mcp (Node/TS)
                              │  WS server 127.0.0.1:8765, token
                              ▼
            data/extensions/aseprite2-bridge (Lua, bundled, trusted)
                              │  Aseprite Lua API + app.command.*
                              ▼
                 Aseprite 2.0 C++ core  ── VersionStore ──> <name>.versions/
                              │
                              └── PixelLab extension commands (plugin:newCommand)
```

## Phases

### Phase 1 — Branding
- `src/ver/CMakeLists.txt`: base version `2.0`; git builds → `2.0-dev`.
- `src/ver/info.c`: `PACKAGE "Aseprite 2.0"`.
- `src/main/win/resources_win32.rc`: FileDescription / ProductName.
- `src/app/resource_finder.cpp`: user dir names (see table).
- Note `app.cpp` CLI-only warning compares exe title to app name (only non-Skia builds) — harmless.
- Note `ase_format.cpp:166` inspects version chars for "1.1" — fine with "2.0".
- Scripts check `app.version`; 2.0 > 1.3 so extensions (PixelLab) requiring ≥1.3 keep working.

### Phase 2 — Versioning (C++)
- `src/app/versions/version_store.{h,cpp}`: list/save/restore/delete; manifest JSON via bundled `json11` (already in third_party, used by app).
- Save path: write snapshot with existing file-op machinery as a *copy* (doc filename + dirty flag unchanged). Thumbnail PNG 128px max.
- Commands in `src/app/commands/cmd_*_version*.cpp`, register in `src/app/commands/commands_list.h`, add to `src/app/CMakeLists.txt`.
- UI: `data/widgets/version_history.xml` (or code-built window) + strings in `data/strings/en.ini` + menu entries in `data/gui.xml` File menu, key `Ctrl+Alt+S` for SaveVersion (verify no conflict in gui.xml `<keyboard>`).
- Params so scripts/MCP can call: `SaveVersion{note, author, ui=false}`, `RestoreVersion{id}`, `OpenVersion{id}`, `DeleteVersion{id}`.
- Unsaved (no file) doc → SaveVersion asks Save As first (UI) / returns error (no UI).

### Phase 3 — Lua bridge extension
- `data/extensions/aseprite2-bridge/package.json` + `bridge.lua` (+ modules). Installed with other bundled extensions (check `data/CMakeLists.txt` / install rules copy whole `data/extensions`).
- Implements PROTOCOL.md. Every mutating handler runs inside `app.transaction("AI: <method>", fn)`.
- Menu Help > "AI Bridge…" dialog: status, connect/disconnect, port, allow lua.exec.
- C++: `src/app/script/security.cpp` — treat scripts under `<data>/extensions/aseprite2-bridge/` as trusted (skip ask-access dialog) so WS + token-file I/O need no prompt.

### Phase 4 — MCP server (Node/TS)
- `tools/aseprite2-mcp/` : `package.json`, `tsconfig.json`, `src/index.ts` (MCP), `src/bridge.ts` (WS server + request/response correlation, timeouts), `src/tools/*.ts`, `README.md` with client configs.
- One MCP tool per PROTOCOL method family (names like `sprite_info`, `draw_pixels`, `version_save`). `cel_get_image` returns MCP `image` content.
- Extra server-side tools: `status` (connected?), `launch_aseprite` (spawn exe from `ASEPRITE2_EXE` or repo `build/bin/aseprite.exe`), `import_image` (file/URL/base64 → server reads bytes → `cel.put_image`).
- Resources: `aseprite://sprite/active` (JSON info), `aseprite://versions/{path}`.

### Phase 5 — PixelLab
- C++ first-run hook (after extensions load, GUI only): if no extension named `pixellab` installed, try in order:
  1. pref `aseprite2.pixellab_path` (file or folder)
  2. `%APPDATA%\Aseprite\extensions\pixellab` (stock Aseprite install) — copy folder
  3. `%USERPROFILE%\Downloads\PixelLab.aseprite-extension` — `Extensions::installCompressedExtension`
  Ask user once (Alert) before installing; remember answer in pref.
- Bridge methods `pixellab.status`, `pixellab.list_commands`, `pixellab.run`. Commands discovered from extension `plugin-menu.lua` registrations (bridge records commands whose plugin is `pixellab`; fallback: static list in bridge).
- Limitation: PixelLab tools are dialog-driven; agent can open them, human completes params. Headless gen → PixelLab MCP + `import_image`.

### Phase 6 — Workflow Boosters (Pitch Quest & Pixel Art Pipeline)
- **Visual Version Diff (C++ + MCP)**: `VersionStore::computeVisualDiff` and `VersionDiffWidget` inside `VersionHistoryWindow` (`src/app/commands/cmd_version.cpp`) showing side-by-side Snapshot vs Current vs Pixel Diff (emerald = added, crimson = removed, amber = modified) + `version_diff` MCP tool.
- **Native Preview Sheet Exporter (1x + 4x)**: `sprite.export_preview_sheet` in `bridge.lua`, MCP tool `export_preview_sheet`, and in-app menu `File > Export > Export Preview Sheet (1x + 4x)...`.
- **High-Level Pixel Art Primitives**: `recolor_ramp` (rarity palette swapper), `auto_outline` (1px outer outline/aura), `draw_shapes` (line, rect, fill_rect, ellipse, fill_ellipse, flood_fill), `canvas_expand_centered`.
- **Game Engine Sprite Sheet & Animation Tag Tools**: `tag_manage` and `export_spritesheet` MCP tools.
- **System Installer**: `tools/install-aseprite2.ps1` with live hot-swap support for `%LOCALAPPDATA%\Programs\Aseprite 2.0`, Start Menu & Desktop shortcuts, User PATH, and `.aseprite`/`.ase` file associations.

### Phase 7 — Easymetric Model Studio

- Add a GLB model source alongside Six Surfaces. Model Studio uses the active sprite as its project and leaves its canvas and layers alone until a render is added to it.
- Embed one self-contained GLB per sprite with versioned scene settings. The model, camera, front direction, lighting, and motion stay available after saving, reopening, duplicating, or opening a project version.
- Preview a mesh at the selected sprite resolution with an orthographic camera and fixed lighting. Select and trim imported clips or author whole-model movement, rotation, and scale keys.
- Bake one pose or a timed sequence to a new RGB sprite or append to a matching RGB sprite. Use the existing frame duration, layer, cel, tag, and undo APIs.
- Keep the native GLB loader and rasterizer independent of the Lua bridge and the Six Surfaces projection.
- Bring the adjustable 2–8 shade lighting option to Six Surface Studio's Diffuse preview and render. Keep smooth lighting as the default; leave Normal and Depth maps unaffected. Store the control with the studio preferences.
- Decode each embedded GLB image only once even when several materials or samplers reference it. Keep a 128 MiB decoded texture budget and reduce oversized preview copies rather than rejecting otherwise valid models; preserve the original embedded GLB bytes.
- Offer independent Hold X/Y/Z Position controls for imported clips. Anchor the rendered character to its position at the trimmed clip start on selected axes while preserving local bone animation. Save these choices with the project and config.

### Verification
- `cmake --build build` after each C++ phase.
- Run `build/bin/aseprite.exe`: title "Aseprite 2.0 v2.0…", `%APPDATA%\Aseprite2` created.
- Versioning manual test (3 versions, history, restore, open copy, delete).
- MCP: `npx @modelcontextprotocol/inspector node tools/aseprite2-mcp/dist/index.js`; smoke script `tools/aseprite2-mcp/scripts/smoke.mjs`.


## Standalone tooling scope: Agent Hub cloud foundation (Arin, 2026-11-05)

The user explicitly authorized tools/agent-mesh/cloudflare-hub work separate from Aseprite
C++ phases. The existing agent-mesh-hub Worker stays the cloud middleman; agents connect out.
See that folder's PLAN.md and docs/USER-REQUIREMENTS.md for the six gated parts. Part 1 is
implemented and awaiting review in codex/agent-hub-v2-step1. No merge/deploy/secrets/token
changes are authorized. The earlier local-server/tunnel architecture is superseded.

## Smart Object tag states (Arin, 2026-11-23)

Smart Object Layer Properties has an Animation states entry and Apply states button.
A schedule such as `1=Idle;25=Attack;41=Idle` selects source tag names at one-based
host frames, restarting each tag when its cue begins. A single `1=Idle` selects one tag.
Loop follows the tag direction and repeat count (0 repeats indefinitely). Finite repetitions
hold the final cycle frame until the next cue. Hold plays one cycle and holds. Fixed displays
the selected tag's initial frame. Reverse and both ping-pong directions are supported.

Frame advancement uses host frame timing. Tags are matched by exact names. A missing tag
after a source rename/reload shows source frame 1 while retaining the cue for repair.
An empty schedule restores the existing whole-source mapping. Lua/MCP exec_lua exposes
`layer.smartObjectAnimationStates` with the same string format and undoable changes.
Schedules persist in Smart Object user data and clone with the layer.

Layer Properties > New animation state also accepts an inclusive first and last host frame,
a tag from the linked sprite and an explicit Loop option. A loop repeats through the range.
With Loop off, the tag plays once and holds through the range. Outside explicit ranges the
layer uses its ordinary source mapping unless a legacy open-ended cue applies. A new state
with the same start replaces the previous one. Overlapping ranges are rejected.

### Pen-first touch input (Arin, 2026-12-15)

On a touch screen with a pen, **pen mode** makes only the pen draw.
- It turns on when a pen is detected: at startup from Windows' pointer-device list, on device changes, or on the first pen or Wintab pen event. It is remembered in `touch.pen_detected`.
- It is also on when "Always use pen mode" is set.
- In pen mode:
  - fingers never act on the canvas: one finger pans, two fingers pan and pinch-zoom;
  - finger taps still press buttons, menus, the timeline and panels;
  - a quick **two-finger tap = Undo**, a **three-finger tap = Redo** (≤ 350 ms, fingers barely moving, not during or right after pen contact, not while dragging or over a dialog).
- Outside pen mode, touch behaves as before.
- Settings: Preferences > Tablet > Pen and Touch (`touch.pen_mode_when_detected`, `touch.pen_mode_always`, `touch.two_finger_tap_undo`, `touch.three_finger_tap_redo`), also available to Lua/MCP as `app.preferences.touch.*`.
- Implementation: `app/ui/touch_input.cpp` + `ui/touch_tap_detector.h`. laf is unchanged.

### Override frame durations (Arin, 2026-12-14)

Layer Properties (opened by double-clicking the layer) has **Frame durations: Override with
source durations**, off by default. When on, each host frame is played and exported with the
duration of the source frame the Smart Object shows there, so tag states, Loop/Hold/Fixed and
ping-pong all carry their source timing. If several Smart Objects override, the topmost
visible one with a cel in that frame decides. Hidden ones, ones with no cel there, and ones with
a missing source do not decide. The host's stored durations are never changed: saving
`.aseprite` keeps them, and turning the toggle off restores host timing.

It applies to playback (main editor and Preview) and to exports: GIF/WebP/FLI frame delays, the
sprite sheet JSON `duration`, and `{duration}` in filenames. Persisted as
`smart_object.override_durations` in the layer's user data. It is undoable, cloned with the
layer, and exposed to Lua/MCP as `layer.smartObjectOverrideDurations`. Resolver:
`doc::LayerSmartObject::frameDuration(sprite, frame)`. File saves snapshot it on the UI thread
(`FileOp::frameDuration`) because the writers run in a background thread.

**Per-frame exception: "Keep this duration".** Frame Properties (double-click a frame number)
shows, for the selected frames, **Smart Object timing** (`500 ms from "<layer>"`, a range, or
None), a **Keep this duration (override the Smart Object)** checkbox, and **Plays for**, which
updates live as the duration or the checkbox changes. A kept frame plays and exports with its own
duration even while a Smart Object overrides. The rows show only when a Smart Object decides one
of the selected frames, or one of them is already kept. Changing the checkbox sets or clears it
on every selected frame; leaving it alone keeps a mixed selection mixed. Stored in the sprite's
user data as `smart_object.keep_durations` (a vector of 0-based frame numbers). The flag follows
its frame: inserting or removing frames shifts it, a removed frame takes it along (restored on
undo), a copied frame copies it, and moving/reversing frames moves it. Lua/MCP:
`frame.keepSmartObjectDuration` (get/set, undoable) and `frame.playDuration` (read-only,
seconds, the effective duration). The timeline tooltip, tag/selection totals and the status
bar show effective durations too.

Choose Transform frame in Layer Properties to edit angle, X/Y scale and flips for that
frame without selecting timeline cels. In the main editor with the Move tool, drag the top
handle to rotate, the bottom-right handle to scale uniformly, or the cel body to reposition.
Handle drags apply on mouse release and affect the active frame only. Transforms are
stored in the host document and applied when the linked source is rendered.
