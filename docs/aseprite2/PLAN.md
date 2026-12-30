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
- Import `.blend` files (Arin, 2026-12-30). Blender owns the rig, mesh deformation, root motion, acceleration and secondary motion; Studio owns cameras, angles, lights, pixel settings and rendering. The `.blend` stays the editable source.
  - The user's own Blender runs in the background with `data/easymetric/blender_import.py`, never writes the `.blend`, and plays every animation. Each frame is sampled once, so all parts share one time base.
  - Skinned meshes keep their weights. What the skeleton doesn't explain (cloth, shape keys, other modifiers) becomes one morph target per frame, stored **before** skinning, so clothing can't drift from the body.
  - Clips: `Timeline` (when the scene mixes several actions, NLA or simulations) and one clip per action that drives bones. Loops are detected; cloth settles for whole loops first and its last 0.75 s is eased into the loop start.
  - Limits: 32 MiB GLB, 2400 frames in total.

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

### Character JSON sprite-sheet format (Arin, 2026-12-15)

Export Sprite Sheet > Output > JSON Data has a third format, **Character (Base-Variant)**. It is also available as `SpriteSheetDataFormat.CHARACTER_JSON` in Lua and `--format character-json` on the CLI.

**File > Export > Export Character Animation** (`ExportCharacterAnimation`, `cmd_export_character_animation.cpp`) is its own export type:
- the same dialog, titled "Export Character Animation", with this format selected;
- image and JSON data turned on; with no earlier sprite-sheet output for the sprite they default to `<sprite>.png` / `<sprite>.json` next to it;
- it shares the sprite's sprite-sheet settings with Export Sprite Sheet, as Export Tileset does.

It writes `{ "character": {...}, "meta": {...} }`:
- `character.name`:
  - set in the dialog's Character field, or the `characterName` param;
  - when empty, the file title up to the first `-` (`Cadence-Basic_Animation` → `Cadence`).
- `character.isPlayable`: `true` when a base animation has three levels (personas), else `false` (Arin, 2026-12-16).
- `character.animation_pivot`: `{x, y}`, from the dialog's Pivot fields or the `pivotX` / `pivotY` params. Default 0,0.
- `character.base_animation[]`:
  - each entry is `{ base_animation_name, variant_animation[] }`;
  - each variant is `{ variant_animation_name, animations[] }`;
  - `animations[]` holds the usual frame entries (filename, frame, rotated, trimmed, spriteSourceSize, sourceSize, duration).
- **Grouping by nesting (Arin, 2026-12-16):** a tag that covers other tags, i.e. is drawn above them in the timeline, is the **base**, and each tag inside it is a **variant**.
  - "Covers": its frame range contains the other tag's range and it comes first in `sprite->tags()`, which is the timeline's stacking order (by first frame, longer first; for an identical range, the one created first).
  - A variant named `<base>-X` drops the prefix: `Hit-Heavy` inside `Hit` → `Heavy`.
  - Base frames no inner tag covers form its `Default` variant, listed where its first frame falls.
  - Tags that only partly overlap are not nested; each stands on its own.
- **Three levels: base > persona > variant (Arin, 2026-12-16).** When tags inside a base have tags of their own:
  - the top tag is the base (`Attack`);
  - the tags inside it are **personas** (`Garen`, `Hiroto`);
  - the tags inside those are the personas' variants (`Harmony`, `Rhythm`, `Beat`).
  - That base entry has `"persona": [ { "persona_name", "variant_animation": [...] } ]` **instead of** `variant_animation`.
  - **When the character is playable, every base has the persona level (Arin, 2026-12-16).** A base without personas of its own puts its variants under one `"persona_name": "Default"` entry, and has no `variant_animation` of its own. That includes `Untagged`.
  - Only when no exported base has personas (`isPlayable: false`) does a base keep `variant_animation` directly.
  - Prefixes drop the same way: `Attack-Hiroto` → persona `Hiroto`; `Garen-Rhythm` → variant `Rhythm`.
  - Persona frames no variant covers form its `Default` variant. Base frames no persona covers form a `Default` persona.
  - Tags nested deeper are variants of their persona.
  - "Inside" uses the nearest covering tag: the latest earlier tag in `sprite->tags()` whose range contains it.
- **Grouping of a tag on its own** (nothing covers it, it covers nothing):
  - its name (after the tag-name format) is split at the first `-`: `Hit-Heavy` → base `Hit`, variant `Heavy`;
  - a name without `-` gets the variant `Default`.
- Bases and variants keep timeline order. Identical names merge. Tags with no exported frame are left out.
- Frames in no tag go under `Untagged` / `Default`.
- An export limited to one tag keeps that tag, the tags covering it and the tags inside it.
- **Filenames (Arin, 2026-12-16):** each frame is named after its variant animation, `<variant>-<index>` (`Heavy-0`), or the persona's / base's name for a `Default` variant (`Garen-0`, `Idle-0`). Variants with the same name under different personas give the same filenames; the JSON nesting tells them apart. The Item Filename format is ignored, and the dialog hides that field for this format.
- **`meta`:** exactly what JSON Hash/Array write.
- **Remembered:** name, pivot and format are saved per sprite (`sprite_sheet.character_name`, `pivot_x`, `pivot_y`).

### Special effects: Effect JSON and Merge Effects (Arin, 2026-12-16; merge reworked 2026-12-23)

The character's **`animation_pivot`** is where something attaches to it. An effect's **`animation_center`** is the point of the effect placed on that pivot. The center is for effects only: Character JSON has no center.

**File > Export > Export Special Effect** (`ExportSpecialEffect`, `cmd_export_special_effect.cpp`):
- The Export Sprite Sheet dialog with the fourth data format **Effect (Base-Variant)** selected (`SpriteSheetDataFormat.EFFECT_JSON`, `--format effect-json`).
- Image and JSON are turned on, with the same defaults as Export Character Animation.
- The dialog row shows Character, **Effect**, **Pivot** and **Center**. The Character format shows Character and Pivot and hides Effect and Center.
- An effect is exported **for one character** (Arin, 2026-12-19): Character is the name, and Pivot is that character's point where the effect's center lands.
- Params / per-sprite prefs: `effectName` / `sprite_sheet.effect_name`, `centerX` / `centerY` / `center_x` / `center_y`.
- It writes `{ "effect": { "name", "animation_center", "character": [...], "states": [...] }, "meta" }`.
  - `name`: the Effect field; empty means the file title after the first `-` (`Cadence-Slash` → `Slash`).
  - **`character` is an array** with one entry per character: `{ "name", "animation_pivot", "offset" }`.
    - An export writes one entry: the Character field (empty means the title before the first `-`), the Pivot, and `offset = animation_pivot − animation_center`.
    - The game draws the effect at `offset` in that character's sprite space.
    - Effects exported for several characters are combined by **Merge Effects** (below), or by Arin's own script.
  - **`states`** (Arin, 2026-12-19): an effect has no base/persona/variant levels. Each tag is a state `{ "state_name", "animations": [frames] }`.
    - States are in timeline order, and identical names merge. Nested tags are states too.
    - Frames no tag covers form a `Default` state. A one-tag export has only that state.
    - Frames are named `<state>-<index in tag>`.
  - There is no `isPlayable` and no `animation_pivot`.

**File > Export > Merge Effects...** (`MergeEffects`, `cmd_merge_effects.cpp`, `data/widgets/merge_effects.xml`). It replaced Merge Character Effects on 2026-12-23. Arin: "the merge should have been for multiple effects … different effect will have different characters", then "the effects shouldn't have an array, but it should have a property only".
- **Pivot vs center:** the Pivot typed at export is the character's base pivot. The Center is the effect's transform point.
- **Input:** the exports of **one effect** for different characters, or an already-merged file of it.
  - The list format written on 2026-12-23 before this change (`{ "effects": [...] }`) is still read.
  - A file whose effect name differs is **refused**, and nothing is written.
- **Output:** the shape of one export, `{ "effect": { "name", "animation_center", "character": [ { "name", "animation_pivot", "offset" } ], "states": [...] }, "meta" }`. The `character` list has every character.
  - The first file gives `animation_center`, `states` and `meta`; `meta.image` is rewritten relative to the output folder (absolute when on another drive).
  - Every file adds its `character` entries. A character already in the list is replaced by the later file.
  - `offset` is recomputed as `animation_pivot − animation_center` of the effect (the same value when the centers agree).
  - If a later file has other state names or frame counts, the first file's frames are kept and a warning is shown (status line / console).
  - Keys are written in the exports' order (`write_json` with a fixed key rank, because json11 sorts keys).
- **Dialog:** Effect JSONs (Add… / Remove); a **Result** line (`Slash: Cadence, Minnie`); Output JSON (default `<first file title>-merged.json`); a status line; Merge (disabled while there is an error).
  - The last effects and output are remembered (global `merge_effects.effects` `;`-joined, `merge_effects.output`).
- **Lua / batch:** `app.command.MergeEffects{ ui=false, effects="a.json;b.json", output=... }`.

### Panels and dialogs in their own windows, multi-monitor (Arin, 2026-12-15)

Every dialog, extension pop-up (Lua `Dialog`), the Preview, and the four main panels (Palette = `colorbar`,
Timeline, Tools = `toolbar`, Tool Options = `contextbar`) can live in their own OS window on any monitor.
- `experimental.multiple_windows` now defaults to **on**. Preferences > General "one window" turns it off and docks every panel back.
- **Separate a panel**:
  - Customize the layout, then drag the panel's handle out of the main window and release it.
  - Or right-click the handle > **Separate Window**.
  - Or `app.command.SeparatePanel{ panel=..., separate=true|false|toggle, side=..., x=..., y=... }`.
- **Dock it back**:
  - Close its window.
  - Drag its title bar to an edge of the main window's workspace (Windows only; the edge is highlighted).
  - Run `SeparatePanel{separate=false}`.
  - Reset or Default layout also docks everything.
- **While a panel floats**, an invisible placeholder with the same id keeps its place and size in the dock.
  - User layouts stay complete, and switching layouts keeps floating panels floating.
- **Visibility**: a floating window hides when its panel would be hidden (no document, Tab = editor only) and comes back at its saved frame.
- **Persistence**: floating state and frames are restored on restart (`FloatingPanel:<id>` in aseprite.ini).
- **Implementation**: `app/ui/floating_panels.{h,cpp}`, `Dock::Replace`, tear-off in `Dock::onProcessMessage`. laf is unchanged.

### Enter confirms name dialogs (Arin, 2026-12-15)

In dialogs whose main job is typing a name, **Enter** confirms and **Esc** cancels, with the text field focused and selected on open:
- Save Version;
- Mark a Problem;
- Easymetric New object and Start from a block;
- Smart Object New animation state.

Pattern: `okButton.setFocusMagnet(true)` plus focusing the entry in the window's `Open` signal (the Manager focuses the magnet on open). New dialogs of this kind must follow it.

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
