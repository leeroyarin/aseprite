## 2026-12-30 — Model Studio imports .blend files (Claude Opus 5.6), `Aseprite-2.0`, installed

Arin: import Blender files with all their animations; Blender does the rig, deformation, root motion, acceleration and secondary motion, Studio only renders. Make the coat collide with body and legs and settle after a stop. Design: PLAN.md Phase 7.

**Code**
- `data/easymetric/blender_import.py` (runs inside Blender): plays the timeline and every action, writes one GLB plus a report. `data/` is globbed at configure time, so a new data file needs a CMake reconfigure.
- `src/app/easymetric/blender_import.{h,cpp}`: finds Blender (pref `easymetric.blender_path`, `BLENDER_PATH`, Program Files, the `.blend` file association, Steam, PATH), runs it hidden in a kill-on-close job, cancellable. The work folder in %TEMP% is removed.
- `model.cpp`: morph targets (sparse weights too). `fit()` no longer fails on clips too long to bake (`kMaxBakeFrames`).
- `model_studio.cpp`: Import 3D Model accepts `.blend`; **Reload from Blender** (keeps camera, lights, output and the clip by name), **Blender Location...**, animations and notes in Import Report. The `.blend` path is stored in the sprite (`asset.source`). FBX clips added in Studio are lost on Reload (undoable).

**Findings worth keeping**
- Cloth must start on a loop's first frame. Starting mid-stride, or easing from the T-pose, can trap the coat on the wrong side of a leg or arm.
- Arin's `Cloth_v1` coat never came to rest because the arms and the body mesh kept knocking it. A copy uses five hidden capsule colliders (pelvis, thighs, shins) that start clear of the coat, vertex mass 0.12 and quality 25. Meshes, weights, materials, rig and actions are identical. It is in `Documents\Aseprite 2.0 Blender\Straight-Guy-dynamic-clothing-v2.blend`, not in the repo or on the shared drive.
- `Character_Body` neck weights stretch in big poses (3.6x for the neck alone, 5.5x with the head).

**Tests**
- `model_tests.cpp` **27/27** (3 new: morph targets in step with the skeleton, long clips, asset source). Built outside CMake with gtest against the app's libraries, because `ENABLE_TESTS` is off in `build/`.
- New `tests/ui/blend_import_test.py` + `blend_fixture.py` **4/4 parts**, 18 s. Needs `BLENDER_PATH`; it makes its own character. In the file dialog the test can't focus the name field, so it uses one folder per file; buttons in separate dialog windows need `esc`/`enter`.
- Arin's character: GLB vs Blender within 0.0024 mm. Studio's baked frames vs an independent projection: identical silhouettes on 61 sampled frames across the four clips; a coat one frame late is detected.
- Regressions: `export_effect_test.py` 22/22 and the three export/merge Lua suites OK. `studio_selftest.py` 12/15: T6b, T7 and T7b fail the same way on the installed build.
- Blender 5.3.1 (now installed in Program Files) and 4.5.9: the test passes on both, and Arin's character exports byte-identical from both. macOS/Linux code paths are not tested.
- `graphify update .` did not update the graph: numpy fails to load under Python 3.15, so it found 1066 nodes against 103414 and refused to overwrite. Don't use `--force` until numpy loads.

## 2026-12-23 (later) — Merge Effects writes one `effect` object, not an `effects` list (Claude Opus 5.5), `Aseprite-2.0`, installed

Arin: "the effects shouldn't have an array, but it should have a property only". Arin chose "One effect object": the merged file has the shape of a single Export Special Effect file, whose `character` list has every character.
- `cmd_merge_effects.cpp`:
  - `merge_effects()` now writes `{ effect, meta }`; there is no `sources`.
  - A file of another effect name is refused (`[merge_effects] other_effect`), and the dialog's Merge is disabled with the message in the status line.
  - The old `{ effects: [...] }` files are still read; their image and size become meta.
  - The "other frames" warning compares state names and frame counts only (not the sheet size).
  - The default output is `<first file title>-merged.json`.
- Tests:
  - `merge_effects.lua` rewritten **OK** (shape, replaced character, offsets, meta.image relative, another effect refused, re-merge, legacy list, other frames, non-effect file, key order);
  - `export_effect_json.lua`, `export_character_json.lua` **OK**;
  - `export_effect_test.py` **22/22** (Spark refused, then Remove → merge);
  - `export_character_json_test.py` **24/24**.
- Arin's `attack-minornotes-minniesecond.json` + the old-format `attackeffects-minornotes-merged.json` were merged into the scratchpad: one `effect`, Minnie, with `meta`.
- `graphify` is still not on PATH.

## 2026-12-23 — Merge Effects replaces Merge Character Effects (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin: "The merge should have been for multiple effects … when merging the multiple effects the character was supposed to be added to the list since different effect will have different characters". Arin chose "Effects list" as the output and "Replace" for the old merge. The export's Pivot = the character's base pivot and Center = the effect's transform point, which already matched.
- New `src/app/commands/cmd_merge_effects.cpp` + `data/widgets/merge_effects.xml` (command `MergeEffects`, File > Export > **Merge Effects...**).
  - Reads effect JSONs (or merged ones) and writes `{ effects: [ { name, animation_center, image, size, character[], states } ], sources }`.
  - The same effect name gives one effect; each export appends its characters (the same character is replaced; offset = pivot − the effect's center).
  - Different frames in a later export: first kept, warning.
  - Dialog: effects list + Result preview + output; prefs `merge_effects.{effects,output}`.
- Removed `cmd_merge_character_effects.cpp`, `merge_character_effects.xml`, its strings / pref section / menu item / test.
  - `en.ini` `[merge_effects]`, `[commands] MergeEffects`, `[main_menu] file_merge_effects`; `pref.xml`, `gui.xml`, `commands_list.h`, `CMakeLists.txt` updated.
- Tests:
  - new `tests/scripts/merge_effects.lua` **OK**: grouping, replaced character, offsets, relative images, re-merge of a merged file, another center, other frames, a non-effect file, key order;
  - `export_effect_json.lua`, `export_character_json.lua` **OK**;
  - `tests/ui/export_effect_test.py` (merge part rewritten) **21/21**;
  - `export_character_json_test.py` **24/24**.
- Arin's two real `Beat_Minor_Notes` exports (Minnie Second) merged into the scratchpad: one effect, Minnie, plus the "other frames" warning (42 vs 105 frames).
- PLAN.md "Special effects" section updated.
- Installed (the exe hash matches the build). The stale `data/widgets/merge_character_effects.xml` was removed from the install folder, because the installer does not prune.
- `graphify update .` was **not** run: `graphify` is no longer on PATH in this shell. Run it when it is.

## 2026-12-19 — Effect JSON: `character` array of { name, animation_pivot, offset }; `states` instead of base/variant (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin: an effect is made for one character at a time. Several of those exports are combined later by Arin's own script (e.g. Houdini). In the effect JSON, `character` is therefore an array, and each entry has the character's name, pivot and offset.
- `doc_exporter.cpp`: the effect header is now `name`, `animation_center`, then `character: [ { name, animation_pivot, offset = pivot − center } ]`.
- `cmd_export_sprite_sheet.cpp` `updateDataFields`: Pivot is shown for Effect too (it is the character's point).
- `en.ini`: `pivot_tooltip` explains both uses.
- `cmd_merge_character_effects.cpp`: the "for another character" note reads the array, and still accepts an older string.
- Tests updated: `export_effect_json.lua` checks the array, pivot and offset; `export_effect_test.py` types the pivot and checks the entry.
- **Effects have states, not base/persona/variant (Arin, same day).**
  - New `DocExporter::createEffectDataFile`: each tag is a state `{ state_name, animations }`, in timeline order, with same names merged. Untagged frames form `Default`; a one-tag export has only that state. Filenames are `<state>-<i>`.
  - `createCharacterDataFile` is character-only again.
  - Merge: `AnimPath::isState()` (`b = -1`). A state matches the first character variant with its name, else the first variant of a base with that name. The merged entry key is `effect_state`; older nested effect files keep `effect_animation`.
  - Tests updated: `export_effect_json.lua` (Start/Loop/Flash/End/Default, one-tag export), `merge_character_effects.lua` (state matching), `export_effect_test.py`.
- **Toolchain change (2026-12-19):** Visual Studio 2022 Community had been uninstalled (around 2026-12-18; `vswhere` found nothing). With Arin's OK, **Visual Studio 2022 Build Tools 17.14** was installed with winget (C++ workload, MSVC 14.44.35207 — the same version — and Windows SDK 10.0.26100).
  - `build/CMakeCache.txt` and `build/CMakeFiles/4.2.3/CMake*Compiler.cmake` were retargeted by text replace: `…/2022/Community` → `C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools`, and SDK `10.0.19041.0` → `10.0.26100.0` (mt, rc, OpenGL32.lib). Backups are in the session scratchpad.
  - `tools/aseprite2-build.ps1` finds the Build Tools through vswhere unchanged. A full rebuild (1398 steps) succeeded.
- **Verified:**
  - `export_character_json.lua`, `export_effect_json.lua`, `merge_character_effects.lua` **OK**;
  - `export_effect_test.py` **19/19**, `export_character_json_test.py` **24/24**;
  - regression: floating_panels 34/34, smart_override_durations 23/23, save_version_enter 4/4;
  - JSON Hash output is identical to the previous installed build.
- **Installed** 2026-12-19 (exe identical to `build/bin`). graphify updated.

## 2026-12-16 (later) — Export Special Effect + Merge Character Effects (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin: the center is for special effects only. The character keeps the pivot. Effects need their own export, and a merge step picks which effect goes on which character animation. The contract is in PLAN.md ("Special effects: Effect JSON and Merge Character Effects").

**Code:**
- `SpriteSheetDataFormat::EffectJson` (= 3, appended). Parse, Lua `EFFECT_JSON`, CLI `effect-json`.
- `doc_exporter.cpp` `createCharacterDataFile` writes the `effect` header (name, character, animation_center) when the format is EffectJson. The body is the same code.
  - Character JSON no longer writes `animation_center`.
  - New `default_effect_name()`, `setEffectName()`.
- Export dialog: an `effect_name` entry plus ids `effect_name_label`, `pivot_label`, `center_label`.
  - `updateDataFields` shows Effect and Center for Effect, Pivot for Character.
  - Param and pref `effectName` / `sprite_sheet.effect_name`.
- New `cmd_export_special_effect.cpp`: the ExportCharacterAnimation pattern, with format EffectJson and title from `export_sprite_sheet.effect_title`.
- New `cmd_merge_character_effects.cpp` + `data/widgets/merge_character_effects.xml`:
  - json11 parse, `auto_match`, `merge_character_effects()`, and an ordered `write_json`;
  - the dialog with FilenameFields, an effects listbox, and match rows (HBox Label + ComboBox) in a view.
  - Global pref section `merge_character_effects` (character / effects `;`-joined / output).
- Menus: File > Export gets Export S&pecial Effect and &Merge Character Effects... after Export Character Animation.

**Tests:**
- New `tests/scripts/export_effect_json.lua` **OK**.
- New `tests/scripts/merge_character_effects.lua` **OK**: matches, offsets, a no-persona effect on the first persona, unmatched skipped, relative image paths, key order.
- `export_character_json.lua` **OK** (no center in Character).
- New `tests/ui/export_effect_test.py` **19/19**: the menus, field visibility, remembered center, merge rows, a changed match, the merged output.
- `export_character_json_test.py` **24/24**.
- CLI `--format effect-json` OK. JSON Hash output is identical to the installed build.
- Harness note: a combobox's text is on its `ui::ComboBoxEntry` child; click `ui::ComboBoxButton` to open it. `t.lua()` returns printed output, not the return value.

**Installed** 2026-12-16 with `tools\install-aseprite2.ps1` (exe identical to `build/bin`).

## 2026-12-16 — Character JSON: persona level for every base when playable (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin: if any base has personas, every base gets the persona level. A base without personas gets a `Default` persona, and its variants go inside that.
- `doc_exporter.cpp` `createCharacterDataFile`: after merging, when `playable` is true, each base's own `variants` move into its `Default` persona; variants with the same name merge. A base that has both, from merged same-named tags, folds into that persona too.
- Filenames are unchanged: a Default persona still labels its Default variant with the base name (`Hit-0`).
- When the character is not playable, the output is unchanged.
- The JSON key `character.playable` is renamed **`character.isPlayable`** (Arin).
- `tests/scripts/export_character_json.lua` **OK**: `Hit` in the playable sprite is now `persona: [Default → Light, Default]`, and the Hit-only export has no persona. `tests/ui/export_character_json_test.py` **24/24**. PLAN.md updated.

## 2026-12-16 — Character JSON: base/variant from nested tags; File > Export > Export Character Animation (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin: a tag that overlaps others (drawn above them in the timeline) is the base animation, and the tags under it are its variants. Character JSON should also be its own export type in File > Export. The rules are in PLAN.md ("Character JSON sprite-sheet format").

**Code:**
- `doc_exporter.cpp` `createCharacterDataFile`:
  - Each tag's top-level covering tag is the earliest tag before it in `sprite->tags()` whose range contains it. That order is the timeline's band order: Tags::add sorts by from, then longer first.
  - Covering tags become bases; inner tags become variants, with a `<base>-` prefix dropped; uncovered base frames become `Default`.
  - Tags on their own keep the `-` split.
  - A one-tag export keeps that tag plus the tags covering it and inside it, instead of only that tag.
  - Empty variants are dropped.
  - Filenames now come from base/variant: `name-base-variant-i`, or `name-base-i` for Default. Output for the old cases is unchanged.
- New `src/app/commands/cmd_export_character_animation.cpp`:
  - `ExportCharacterAnimationCommand` subclasses `ExportSpriteSheetCommand`, like `ExportTilesetCommand`.
  - It presets `dataFormat=CharacterJson`. When the sprite has no earlier sprite-sheet output, it defaults the png/json to `<sprite>.png` / `<sprite>.json`.
  - New virtual `ExportSpriteSheetCommand::dialogTitle()`; `ExportSpriteSheetWindow` takes a title.
- Registered in `commands_list.h`, `CMakeLists.txt`, and `gui.xml` (File > Export, after Export Sprite Sheet).
- Strings: `[commands] ExportCharacterAnimation`, `[export_sprite_sheet] character_title`, `[main_menu] file_export_character_animation = Export &Character Animation`.

**Tests:**
- `tests/scripts/export_character_json.lua` **OK**. It adds a nested-tags sprite: Hit ⊃ Normal / Hit-Heavy + Default, Block = Guard same range, Run ⊃ Fast with Default first, one-tag exports, and `app.command.ExportCharacterAnimation()` in batch.
- `tests/ui/export_character_json_test.py` **18/18**. It also clicks File → Export → Export Character Animation and checks the dialog, the export and the nested grouping.
  - Menu items are `app::AppMenuItem`; the File menu id is `file_menu`.

**Installed** 2026-12-16 with `tools\install-aseprite2.ps1` (exe identical to `build/bin`).

**Follow-up (same day): frame names from the variant.** Arin's export had `Idle-0.aseprite` style names from a leftover Item Filename format.
- Character JSON now always names frames `<variant>-<index>` (`Heavy-0`), or `<base>-<index>` for a Default variant (`Idle-0`). It ignores `filenameFormat` (`entryFilename` in `doc_exporter.cpp`).
- The dialog hides the Item Filename row (`data_filename_format_label` / `data_filename_format` / `data_filename_format_help`) while the format is Character. The stored format is kept for Hash/Array.
- Lua test OK, including a `filenameFormat` given and ignored. UI test **22/22**.

**Follow-up 2: three levels, base > persona > variant, plus `playable`.** Arin: Attack ⊃ Garen/Hiroto ⊃ Harmony/Rhythm/Beat.
- `createCharacterDataFile` was rewritten around a nearest-covering-tag `parent` / `depth` per tag.
  - A base whose inner tags have tags of their own writes `"persona": [ { "persona_name", "variant_animation" } ]` instead of `variant_animation`.
  - A base with two levels is unchanged.
- `character.playable` is true when any exported base has personas.
- Default persona and Default variant fill the uncovered frames. Filenames: `<variant>-<i>`, or the persona's / base's name for Default.
- Lua test OK: new three-level sprite, one-tag exports keep their persona and base, playable true/false. UI test 22/22. PLAN.md updated.

## 2026-12-15 (evening) — "Character (Base-Variant)" sprite-sheet JSON format; FBX "no joints" diagnosis (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin wanted a sprite-sheet JSON grouped as character → base animation → variant → frames, with a character name and an animation pivot. The contract is in PLAN.md ("Character JSON sprite-sheet format").

Arin's decisions:
- `variant_animation` is an array;
- tags without `-` get the variant `Default`;
- the name and pivot are dialog fields remembered per sprite.

**Code:**
- `sprite_sheet_data_format.h`: `CharacterJson`, appended so the stored ints stay valid.
- Parsing:
  - `new_params.cpp` accepts `CharacterJson` / `character-json` / `character_json`;
  - Lua `SpriteSheetDataFormat.CHARACTER_JSON` (`engine.cpp`);
  - CLI `--format character-json` (`cli_processor.cpp`, `app_options.cpp`, `preview_cli_delegate.cpp`).
- `doc_exporter.{h,cpp}`:
  - `createDataFile` was split into `writeFrameFields` / `writeMetaData` / `formattedTagName`. JSON Hash and Array output is **byte-identical** to the previous build (10 flag combinations compared).
  - New `createCharacterDataFile`.
  - New free helper `default_character_name()`.
  - New `setCharacterName` / `setAnimationPivot`.
- `cmd_export_sprite_sheet.{h,cpp}`:
  - params `characterName`, `pivotX`, `pivotY`;
  - doc prefs `sprite_sheet.character_name` / `pivot_x` / `pivot_y` (`pref.xml`);
  - dialog row `character_meta` (`export_sprite_sheet.xml`), shown only for that format;
  - the `data_format` combobox now re-lays out on Change.
- Strings: `[export_sprite_sheet] json_data_character`, `character_name(_tooltip)`, `pivot(_tooltip)`.
  - en.ini has no heredoc syntax: use `\n` in one line.

**Tests:**
- `tests/scripts/export_character_json.lua`: run from `tests/scripts` with `aseprite -b --script`. **OK**.
- `tests/ui/export_character_json_test.py` **12/12**: fields appear and hide, export, remembered on reopen.
  - The combobox list opens in its own window, so click list items with `click_widget(cls="ui::ListItem", text=...)`.
- CLI export gives valid JSON. Regression: smart_override_durations 23/23.

**Installed** 2026-12-15 with `tools\install-aseprite2.ps1` (exe identical to `build/bin`; robocopy exit code 3 is normal).

**FBX animations not loading (diagnosis only, no code change):**
- In Arin's recording 20261215-143206, `Minnie Second\Models\base_basic_pbr.glb` has **no skeleton** (1 node, no skin). Every FBX was rejected with "No joint of the animation matches…", shown only in a truncated status line.
- The rigged `Models\base.glb` and the `Shubha Dai\Full Body Model\base_basic_pbr.glb` retarget 22/22 joints. This was checked with a standalone build of `model_animation.cpp` + ufbx.
- Offered, not done: a clear "model has no skeleton" alert and a hint in the Animation tab.

## 2026-12-15 (later) — Panels/dialogs in their own windows (multi-monitor); Enter confirms name dialogs (Claude Opus 5.5), `Aseprite-2.0`, uncommitted (on top of 497e5989e)

Arin wanted the Preview, dialogs and extension pop-ups, and the Palette, Timeline, Tools and Tool Options panels to be placeable on another monitor, torn off by dragging them out of the window. Also: Enter must confirm the Save Version name (and other quick dialogs). The contract is in PLAN.md ("Panels and dialogs in their own windows", "Enter confirms name dialogs").

**Code:**
- `data/pref.xml`: `experimental.multiple_windows` now defaults to true.
  - Do not put XML comments inside a `<section>`: the pref generator silently drops the options that follow.
- `src/app/ui/floating_panels.{h,cpp}` (new): `FloatingPanels`, owned by MainWindow.
  - Each panel gets a `PanelSlot` placeholder in the dock (same id, `Dockable` sides) and a `PanelWindow` (titled, sizeable, non-modal).
  - `floatPanel`, `dockBack(panel, side)`, `dockAll`, `releaseAll`, `syncVisibility`, `restore`, `shutdown`.
  - Windows-only HWND subclass (id 0xA5E3) watches `WM_MOVING` / `WM_EXITSIZEMOVE`. A 32·guiscale edge zone of the customizable dock highlights through a `UILayer`; release there docks to that side.
  - Panel visibility must use `!hasFlags(HIDDEN)`: `isVisible()` walks ancestors, so a panel in a closed window always reads invisible.
- `dock.{h,cpp}`:
  - `Dock::Replace(old, new)` keeps the size and side.
  - The customize drag goes outside the display, then `m_tearOff` floats the panel at the screen point.
  - The handle menu gains "Separate Window".
  - `SetSide` on a floating panel docks it back to that side.
- `main_window.{h,cpp}`:
  - owns `m_floatingPanels`; restores it on first resize;
  - releases it before the default layouts;
  - `syncVisibility()` at the end of `configureWorkspaceLayout`;
  - null-safe timeline dock cast; skips saving split sizes for floating panels.
- `layout.cpp`: `load_dock_layout` uses the slot for floating panels.
- `cmd_options.cpp`: toggling multiple windows docks all panels when turned off and reopens the Preview into or out of its own window.
- `cmd_separate_panel.cpp` (new): `SeparatePanel` command.
- `src/ui/manager.{h,cpp}`:
  - `_openWindow` never reuses a remembered native frame smaller than the window's current size. Before this, Layer Properties was cut off once it grew.
  - `kInjectedEventRepeat` marks test-harness events, so test mode no longer drops them when they carry a native window.
- `toolbar.cpp`: the tooltip uses its own display; the left/right side check works in its own window.
- `ui_test_server.cpp`:
  - `"window": <panel id>` targets a floating panel's display; widgets in their own display are auto-targeted.
  - Selector `win` (window title).
  - New ops `panels` and `customize_dock`.
  - The widget-id selector now reads `wid` (it used to read the request id by mistake).
- Enter-to-confirm: `setFocusMagnet(true)` on OK, and the entry is focused and selected in `Open` / `onOpen`:
  - `cmd_version.cpp` Save Version;
  - `cmd_session_recorder.cpp` Mark a Problem;
  - `cmd_easymetric.cpp` New object and Start from a block;
  - `cmd_layer_properties.cpp` New animation state.
- Strings: `[commands] SeparatePanel`, `[dock] separate_window`, `[floating_panels]`.

**Tests:**
- `tests/ui/floating_panels_test.py` **34/34** (two app runs, including restart restore).
- `tests/ui/save_version_enter_test.py` **4/4**.
- `smart_tag_states_test.py` now clicks by widget id instead of raw coordinates, because dialogs have their own display now.
- Regression:
  - first_click 6/6, drawing_askpoint 7/7, playback 6/6, timeline_header_select 9/9;
  - smart_override_durations 23/23, touch_pen_mode 18/18, smart_tag_states 6/6;
  - delete_object 8/8, recorder 15/15, six_surface_shades 8/8, panel_ux 22/22.

**Not verified (Arin, on the real setup):**
- Re-docking by dragging a floating title bar onto a main-window edge (the native move loop can't be driven by the harness).
- Mixed-DPI monitors.

Double-clicking the title to re-dock was dropped: it conflicts with native maximize.

## 2026-12-15 — Pen-first touch input: fingers don't draw, 2-finger tap = Undo, 3-finger tap = Redo (Claude Opus 5.5), `Aseprite-2.0`, committed in 497e5989e

Arin's request: on a touch screen, once a pen is detected, only the pen draws. A two-finger tap undoes and a three-finger tap redoes. The pen should be identified first, up front. The contract is in PLAN.md ("Pen-first touch input").

**Code** (laf untouched; it's an upstream submodule):
- `src/ui/touch_tap_detector.h`: header-only, platform-independent tap classifier.
  - A tap is ≤ 350 ms with ≤ 12 DIP drift per finger. The result is the peak simultaneous finger count.
  - Pen down, or less than 300 ms after a pen lift, spoils a gesture (palm rejection).
  - Tests: `src/ui/touch_tap_detector_tests.cpp`.
- `src/app/ui/touch_input.{h,cpp}`: `TouchInput`, created in `App::run()` for the GUI session.
  - Native part (Windows): `SetWindowSubclass` on the main HWND. It only observes `WM_POINTER*` (laf still gets everything) and counts PT_TOUCH contacts into the detector.
  - The user32 pointer API is loaded dynamically.
  - Pen detection:
    - at startup from `GetPointerDevices`, re-checked on `WM_POINTERDEVICECHANGE`;
    - on the first PT_PEN message;
    - on the first ui `MouseMessage` with `PointerType::Pen/Eraser` (covers Wintab).
    - The result is saved in `touch.pen_detected`.
  - App part: a hidden `ui::Manager` message filter. In pen mode it drops Touch-pointer down/up/double-click messages aimed at an `Editor`, so one-finger drags, taps and long presses never reach the canvas. Pan and pinch still work, and fingers still press buttons.
  - For 400 ms after a recognized tap it drops **all** Touch clicks. The OS gesture engine turns the same fingers into a right-click; laf's `INTERACTION_ID_SECONDARY_TAP` → RightButton.
  - Undo/Redo run via `execute_from_ui_thread` with param `gesture=two_finger_tap|three_finger_tap` (visible in recordings). They are skipped while the mouse is captured or a modal window is open.
  - `TouchInput::applyPreferences()` turns laf's "one finger as mouse" off in pen mode. It replaces the two direct `setInterpretOneFingerGestureAsMouseMovement` calls in `app.cpp` and `cmd_options.cpp`, and re-runs on `touch.*` / `experimental.one_finger_as_mouse_movement` changes.
- Tap gestures work only in pen mode. Without a pen nothing changes: laf's one finger becomes the mouse after 50 ms, so the first finger of a two-finger tap would already have painted a dot.
- Prefs (`data/pref.xml` section `touch`): `pen_mode_when_detected` (true), `pen_mode_always` (false), `pen_detected`, `two_finger_tap_undo` (true), `three_finger_tap_redo` (true).
- UI: Preferences > Tablet > "Pen and Touch" checkboxes (`options.xml`, `[options] touch_*` strings). A one-time status-bar tip appears when a pen is first detected (`[touch_input] pen_detected`).
- UI test server: mouse ops accept `"pointer": "touch"|"pen"|"eraser"`, and a new `"touch_tap", fingers` op calls `TouchInput::simulateTap()`. `uitest.py` `click()`/`drag()` take `pointer=`.

**Tests:**
- `touch_tap_detector_tests` **8/8** (scratch tree; target `touch_tap_detector_tests`, links ui-lib).
- `tests/ui/touch_pen_mode_test.py` **18/18**, app side, safe on a used desktop.
- Options checkboxes verified, and the OK button saves.
- `tests/ui/touch_pen_os_injection_test.py` + `tools/ui-test/pointer_inject.py` are **opt-in** real OS injection (`InjectSyntheticPointerInput`). They refuse to inject when another window covers the target.
  - Not yet passing: the one run with an uncovered window drew nothing, not even with pen mode off. The desktop then had Windows' full-screen Start open (cause unknown, possibly the injection), so it was not retried.
  - **The native WM_POINTER path is not verified end to end**: Arin should check it on the real screen and pen.
- This machine lists a Wacom pen (`GetPointerDevices` type 1), so pen mode turns on at startup here.
- Regression: first_click 6/6, drawing_askpoint 7/7, playback 6/6, timeline_header_select 9/9, smart_override_durations 23/23, smart_tag_states 6/6, delete_object 8/8, recorder 15/15.

**Installed** 2026-12-15 with `tools\install-aseprite2.ps1` (exe identical to `build/bin`).

## 2026-12-14 (later) — Frame-number drag selects; per-frame "Keep this duration"; Reverse Frames crash over Smart Objects (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

**1. Frame-number header drag only selected 2 frames.** Recording `20261214-122701`: pressing on an already-selected frame number inside the "drag from edges" band (outer ~4 px of a 12 px column plus the top strip, with `timeline.dragAndDropFromEdges` on) started a Move Range. Frame 40 got moved to 49 instead of extending the selection.
- Fix in `timeline.cpp` `hitTest`: the left-click edge rule skips `PART_HEADER_FRAME`. Plain left presses on frame numbers always select. Frames still move by dragging selection edges in the cel area (Arin's usual way), with Ctrl/Alt (copy), or with a right-drag.
- A fast double-click on a frame number still opens Frame Properties, on purpose.
- New `tests/ui/timeline_header_select_test.py`: **9/9** on the new build, 3/9 on the old installed build (each drag moved a frame).

**2. Per-frame "Keep this duration (override the Smart Object)"** in Frame Properties, per Arin. The contract is in PLAN.md ("Per-frame exception").
- `doc/layer_smart_object.{h,cpp}`: `keptDurationFrames` / `setKeptDurationFrames` / `setKeepsFrameDuration` / `keepsFrameDuration` / `shiftKeptDurationFrames`, and `frameDurationSource()`. `frameDuration()` returns the host duration for kept frames.
- The flag follows its frame:
  - `Sprite::addFrame` / `removeFrame` shift it.
  - `cmd::RemoveFrame` restores it on undo.
  - `cmd::CopyFrame` copies it.
  - `DocApi::moveFrame` remaps it.
- UI: `frame_properties.xml` (sm_timing, sm_keep, plays_for) and `cmd_frame_properties.cpp`. The SetUserData is applied only if the checkbox changed.
- Lua: `frame.keepSmartObjectDuration` (undoable) and `frame.playDuration` (`script/frame_class.cpp`).
- `view/timeline_adapter.h` and `standby_state.cpp`: the timeline tooltip, tag/selection totals and status bar show effective durations.
- **Gotcha:** `doc::UserData::operator==` compares only text and color, **not the property maps**. Any "did the user data change?" guard must compare the values you care about. A `data != userData()` guard silently skipped every flag write until fixed.

**3. Crash: Reverse Frames (and any frame move) with a Smart Object layer.** `LayerSmartObject::addCel` replaces and deletes a cel already on the target frame. `Layer::moveCel` called the virtual `addCel`. `DocApi::moveFrameLayer` and `swapCel` move cels one by one, so a moved cel landed on a frame whose cel hadn't moved yet. That cel was deleted while still in the list, and the next move hit a null layer (`Layer::findCelIterator`). Timeline frame drags go through the same `moveFrame`, so moving frames over a Smart Object risked a crash or a lost cel. The installed build crashed too.
- Fix: `Layer::moveCel` calls `Layer::addCel` non-virtually; a move never replaces a cel.
- New unit test `MoveCelOntoOccupiedFrameKeepsBothCels`.

**Tests:**
- `layer_smart_object_tests` **13/13** (scratch tree, see the entry below).
- `smart_override_durations_test.py` **23/23**. It adds Frame Properties timing/Plays-for labels, checkbox → OK, GIF delays 30/5/30/50, undo, Lua clear, copy-frame and reverse-frames flag handling.
- Regression on the new build: timeline_header_select 9/9, drawing_askpoint 7/7, playback 6/6, smart_tag_states 6/6, smart_object_live_preview all pass, first_click 6/6, delete_object 8/8, recorder 15/15. multicel_edit_e2e, smart_live_preview_e2e and smart_multicel_tier5 can't run here: Pillow is broken on Python 3.15 (`PIL._imaging` unknown slot ID 85). That's the environment, not the code.

**Installed** with `tools\install-aseprite2.ps1` (exe identical to `build/bin`).

**Harness note:** `app.range.frames = {...}` from Lua does nothing while the timeline is hidden, which is the default in a fresh test profile. Run `app.command.Timeline{ open = true }` first.

## 2026-12-14 — Smart Object "Override with source durations" (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin's request: a Smart Object property so that playing the animation uses the Smart Object's frame durations, with an override toggle in the Properties dialog that opens on double-click.

Arin's choices:
- Duration source: the source file's timing.
- Conflicts: the topmost visible Smart Object decides.
- Scope: playback **and** export.

The full contract is in PLAN.md ("Override frame durations").

**Code:**
- `doc/layer_smart_object.{h,cpp}`: `overrideFrameDurations()` / `setOverrideFrameDurations()`, user-data key `override_durations` (read/sync/clone), and static `frameDuration(sprite, frame)`.
- `app/ui/editor/play_state.cpp`: `getNextFrameTime()` uses `frameDuration()`. This covers the main editor and the Preview window.
- `app/file/file.{h,cpp}`: `FileOp::frameDuration()` reads a snapshot taken in `createSaveDocumentOperation()` on the UI thread. It feeds `FileAbstractImage::frameDuration()`, which covers GIF, WebP and FLI, plus the GIF duration warnings and `{duration}` in sequence filenames.
- `app/doc_exporter.cpp`: sprite sheet JSON `duration` and `{duration}` filenames.
- `.aseprite` saving is untouched.
- UI: `data/widgets/layer_properties.xml` adds `sm_timing_label` and `sm_override_durations`. Strings are `layer_properties.sm_timing`, `sm_override_durations` and `sm_override_durations_tooltip`. `cmd_layer_properties.cpp` adds `applyOverrideDurations()`: an undoable `SetUserData` on every editable Smart Object in the selection.
- Lua: `layer.smartObjectOverrideDurations` (`script/layer_class.cpp`).

**Tests:**
- `layer_smart_object_tests` **11/11**, including the new `OverrideFrameDurationsUsesTopmostVisibleSource`.
  - Windows `build/` has `ENABLE_TESTS=OFF`, so this was built in a separate scratch tree.
  - To get MSVC there: put `C:\Program Files (x86)\Microsoft Visual Studio\Installer` on PATH before `vcvars64.bat` (it calls `vswhere` by bare name), and pass `-DCMAKE_MAKE_PROGRAM=<pip ninja.exe>`.
- New `tests/ui/smart_override_durations_test.py`: **12/12**. It covers the toggle in Layer Properties, undo/redo, measured playback speed on and off, GIF delays 30/50/30/50, sprite sheet JSON 300/500/300/500, unchanged host durations, and a hidden Smart Object not overriding.
- Regression: smart_tag_states 6/6, smart_object_live_preview all pass, playback 6/6, drawing_askpoint 7/7.

**Harness gotcha:** `UiTest.call()` puts its request sequence number in `cmd["id"]`. So `find(id=...)` / `click_widget(id=...)` never match a widget id. With `cls=` added, `click_widget` silently clicks the first visible widget of that class. Select by `text=` until that's fixed.

**Installed** 2026-12-14 with `tools\install-aseprite2.ps1` (RelWithDebInfo; exe and pdb identical to `build/bin`). This includes the DrawingState crash fix below. `drawing_askpoint_test.py` passes 7/7 against the installed exe.

**Not done:** double-clicking a Smart Object *cel* in the timeline still opens Cel Properties, and double-clicking it on the canvas does nothing. Only the layer row opens Layer Properties.

## 2026-12-14 — Crash fix: Ctrl+Z after a pencil click in PixelLab pose-edit mode (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

**Crash** (dump `Aseprite 2.0-crash-2.0-dev+37d265996.dmp`, recording `usage/20261214-120450`, 12:08:27): null `m_toolLoop` in `DrawingState::onSetCursor`. Call chain: Ctrl+Z → `Undo` → `DrawingState::onBeforeCommandExecution` → `destroyLoopIfCanceled` → `Editor::backToPreviousState` → `setCursor`.

**Cause:**
- The PixelLab pose editor's `onclick` re-arms `app.editor:askPoint()` from a 10 ms `Timer` (`handle-pose.lua` `delayed_restart`).
- A double-click landed in that gap and started a pencil `DrawingState`. The timer then pushed askPoint's `SelectBoxState` over the live stroke.
- The mouse up went to the select box, so the stroke never finished. The stray red preview pixel is visible in shot 163.
- On Ctrl+Z, the buried `DrawingState` cancelled its loop and popped the state above it (the select box) instead of itself. The dead `DrawingState` became current and crashed.
- `Cancel` (which the pose script calls) would hit the same path.

**Fix** (`src/app/ui/editor/drawing_state.{h,cpp}` only):
- New `DrawingState::onLeaveState()`: when any state is pushed over it, the stroke is cancelled (rolled back) and the state returns `DiscardState`, so it can never be buried.
- `destroyLoop()` moves the loop out of the members before committing. A script that reacts to the commit by pushing a state then sees no loop instead of re-entering `end()`.
- New `leaveState()`: pops only if this state is still current.
- `onMouseUp`/`destroyLoopIfCanceled` hold a ref to the state while committing.
- `onSetCursor`/`onMouseUp` null-guard the loop.

`editor.cpp` is unchanged. Deferring all discarded states was tried and reverted: `~MovingPixelsState` calls `contextBar->updateForActiveTool()` and must run before the next state's enter.

**Test:** new `tests/ui/drawing_askpoint_test.py` (mouse down → Lua `askPoint` → mouse up → Ctrl+Z / Esc).
- Old installed binary: dies with `0xC0000005`, reproducing the crash.
- New build: **7/7**.
- Regression: first_click 6/6, delete_object 8/8, recorder 15/15, playback 6/6.
- Not run here: PIL-based suites (Pillow broken on Python 3.15) and smart_multicel_m2/m3 (need an exe path env).

**Not solved:** the earlier crash at 12:03:45 (session `20261214-105338`, right after Edit > "Pose - edit" following Clear Cel on frames 46–50). Its dump was overwritten by the 12:08 one, because dumps are named by version only. Cause unknown; if it recurs, copy the `.dmp` away before restarting.

## 2026-12-08 — Model Studio: add Mixamo FBX animations to a GLB + Mixamo-style Motion Tweaks (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin's request: add animations to a humanoid GLB (Cadence, `fEAR Fighter/References/Cadence Draft/Refined Model.glb`) from Mixamo FBX downloads, with tweak sliders like Mixamo's (Posture, Guard, Activity Level, Overdrive, Arm-Space, Trim).

**Done:**
- **FBX reading:** vendored [ufbx](https://github.com/ufbx/ufbx) v0.24.0 (MIT / public domain, `vendor/ufbx-LICENSE.txt`) as `src/app/easymetric/vendor/ufbx.{h,c}`. `ufbx.c` is compiled in `app-lib`.
- **New** `src/app/easymetric/model_animation.{h,cpp}`:
  - `readFbxMotion()` samples every node's world transform per frame. It converts to Y-up metres and takes the longest take.
  - `addRetargetedClip()` bakes the motion into the GLB as a new glTF animation: LINEAR rotation channels for every matched joint plus a translation channel on the root (Hips).
    - Joints match by `humanoidKey()`, so `mixamorig:LeftArm`, `mixamorig1_LeftArm` and `LeftArm` all match.
    - Retargeting is world-space and rest-relative: `W = A·(Rs·Rs_rest⁻¹)·A⁻¹ · C_bone · Rt_rest`. `A` aligns the source body frame (hips, thighs and head) to the target's. `C_bone` turns the target bone's rest direction onto the source's, so A-pose and T-pose rigs both work.
    - Root motion is scaled by the hip-height ratio.
  - `removeAnimation()` drops a glTF animation. Its key data stays in the BIN chunk, unreferenced.
  - `uniqueClipName()`.
  - The project still stores one GLB, so a new clip is saved, undone and exported like the model's own clips.
- **Motion Tweaks** (`model.cpp`), new `Settings` fields `posture/guard/armSpace/stance` (−100..100) and `activity` (0..200, default 100). They are persisted in the scene JSON, and older projects load as neutral. They are not part of `.json` configs, which hold no animation state.
  - Applied live in `worldMatrices()`: each tweak rotates a joint's world matrix about its own origin, so descendants follow.
    - Posture: Spine, Spine1 and Spine2 bend forward or back, up to 12° each.
    - Guard: upper arms swing 40° forward; at positive values the forearms add 60°.
    - Arm Space: upper arms swing 30° out or in.
    - Stance: thighs swing 14° out or in. The feet are counter-rotated and the hips lowered, so the soles stay flat.
  - The body frame follows the hips' current rotation.
  - Activity scales every animated rotation around the clip's mean rotation (`Channel::mean`, computed at load).
  - `Rig`, from `findRig()`, holds the joints by `humanoidKey()`. `Model::humanoid()` turns the four pose sliders on or off.
  - `Clip::animation` is the glTF animation index.
- **UI** (`model_studio.cpp`, Animation tab):
  - **Add Animation (FBX)...** reads the file and bakes the clip in a cancellable job. It selects the new clip and reports the matched joint count. It is one undo step via `replaceModel()`.
  - **Remove Clip** asks for confirmation and is undoable.
  - A new **Motion Tweaks** section has Posture, Guard, Activity Level, Overdrive (= Speed ×100), Arm Space, Stance Width and Reset Tweaks. A drag previews; release calls `apply()`.
  - Trim is the existing From/To (ms). In Place is the existing Hold X/Y/Z.
- New strings are in `[easymetric_model]`.

**Verification (Windows MSVC):**
- `app-lib` builds.
- `aseprite.exe` linked once Arin closed the running instance. Installed with `tools\install-aseprite2.ps1`; the installed exe is byte-identical to `build\bin`, and the new strings are in the installed `data/strings/en.ini`.
- `model_tests.cpp` was compiled through a temporary gtest shim in the session scratchpad and linked with the `aseprite.exe` library order: **24/24 pass** (21 existing, 3 new).
- Real data: the Mixamo "Slow Movement Idle" FBX has 127 frames at 30 fps (4.2 s), and its rest pose is a T-pose in metres. On Cadence, 52 of 61 joints match; the 9 unmatched are hair (Braid1-5, Left/RightBang1-2) and follow their parents.
  - Rendered contact sheets show the fighting idle correctly from the front and side.
  - Every tweak bends the expected way.
  - The GLB's own clips (`human_000026`, `human_000091`) still play.
  - Remove Clip brings the clip count back to 2.
- Not yet checked by hand in the GUI: the file dialog, slider feel and undo.

**Gotchas:**
- Mixamo's Posture, Guard, Activity and Arm-Space are computed on Mixamo's server per animation and are **not stored in the FBX**. Ours are generic equivalents that work on any clip, the GLB's own clips included.
- MSVC: a local `apply(std::array, …)` collides with `std::apply` through argument-dependent lookup. The helper in `model_animation.cpp` is named `transformPoint` for that reason.
- Test GLB builders: don't read `data.size()` in the same call that does `std::move(data)`. MSVC evaluates arguments right to left.
- The paused request "reusable camera/lighting config presets" (2026-12-08, before this) is **not started**. Notes: the config already saves and loads, but `target`/`framing` are absolute and don't transfer between differently shaped models, nothing is reused on import, and `motion` holds are still exported.

## 2026-12-05 — Studio side-panel UX: Six Surface Fields + Model Studio sidebar (Claude Opus 5.5), `Aseprite-2.0`, uncommitted

Arin's report: in the Fields and the Model Studio sidebar there were too many options in one list. Sliders ran the full row with no way to type a value. Scrolling didn't work well and the panels lagged.

**Root causes found:**
- `ui::Slider` and `ui::IntEntry` take the mouse wheel and change their value. A wheel over a slider or size field changed yaw, pivot or model size instead of scrolling the panel. `fields_test.py` already worked around this.
- Every Fields slider step ran `pollAndRender(true)` synchronously: a full 3D render, several times per mouse move.
- Wide multi-control rows (Yaw + Pitch, Pivot X/Y/Z + buttons, the Auto-align row) were wider than the pane, so they were clipped under a horizontal scrollbar.
- Model Studio's sidebar `ui::View` never handled the wheel. Its sidebar was a fixed 270 px, and the Output block sat outside the scroll area.

**Done:**
- **New** `src/app/easymetric/panel_widgets.{h,cpp}`:
  - `ScrollPanel`: the wheel scrolls anywhere. The content is held to the pane width, so expansive children shrink instead of overflowing. `followFocus()` reveals a newly focused field.
  - `Section`: a collapsible header. Collapsed state is kept in the pref `easymetric.collapsed_sections`. Enter or Space toggles the focused header.
  - `PanelSlider`: a plain wheel passes up to the panel, and Ctrl+wheel steps by 1. A double-click resets to the default; a second press within 400 ms counts too, because the UI test harness sends no OS double-click.
  - `ValueEntry`: typed number. It accepts a minus sign, Enter, ↑/↓ (Shift ×10), Esc to revert and focus loss.
  - `ValueSlider`: label, slider and entry on one row, with `Change` and `Commit` signals.
- **Six Surface Fields** (`cmd_easymetric.cpp` `buildFieldsControls`):
  - Eight sections: Object, Camera, Pivot, Render Style, Model Size, Auto-align, Depth & Layers, Preview.
  - Yaw, Pitch, Pivot X/Y/Z, Max px and BG Alpha are `ValueSlider`s, one per row.
  - Source, Render, Export .OBJ and Exit sit in a pinned footer, `m_fieldsFooter`.
  - Pop-out and dock now move `m_fieldsColumn`, which is the scroll area plus the footer.
  - A slider step only sets `m_lastHash = 0`, so the 33 ms timer renders it. The release renders immediately.
  - While a Fields slider is dragged, renders are throttled to at most every max(33 ms, 1.5× the last render). See `fieldsSliderDragging()`.
  - `NumberField` passes a plain wheel up to the panel.
- **Model Studio** (`model_studio.cpp`):
  - Sections inside each tab, and Config and Output as sections.
  - Camera Yaw, Camera Pitch and Time (ms) are `ValueSlider`s. Drags preview; `commit()` runs only on release or a typed value.
  - Render Pose and Bake Sequence are in a pinned footer.
  - `SidebarGrip` resizes the sidebar between 240 and 640 px. The width is kept in the pref `easymetric.model_sidebar_width`, default 300.
- New strings are in `[easymetric_model]` and new prefs are in `pref.xml`.

**Verification (Windows MSVC build):**
- `tests/run_all.py`: every Easymetric Lua suite, `check_golden` and all Easymetric UI suites pass.
- Five smart-object UI suites can't start on this machine: Pillow fails on Python 3.15 ("unknown slot ID 85"), and m2/m3 fail on a missing exe path. These failures are environmental and don't involve the changed code.
- New `tests/ui/panel_ux_test.py`: 18/18.
- `six_surface_shades_test.py`: 8/8. It was updated because Render is pinned now, and it waits for the first render after a reopen.
- Model Studio was checked by hand by importing a generated cube GLB through the non-native file selector: sections show, the wheel scrolls without changing values, and the grip resizes the sidebar.
- Installed with `tools/install-aseprite2.ps1` to `%LOCALAPPDATA%\Programs\Aseprite 2.0`; the installed exe is byte-identical to `build\bin`.
- **Follow-up fix (Arin's screenshot):** in the popped-out "Preview & Fields" window, the Fields scroll area collapsed to 8 px with an empty block under it. Cause: `popOutPreview()` put a fixed size hint on `m_fieldsColumn`, but `ui::Box::onResize` measures spare room against its own `sizeHint()`, so its children got none. The hint is now on `m_fieldsView` (the scroll view), capped to 45% of the screen height.
  - The scripted `previewFloat` dock/toggle now closes the floating window (`closeFloatingColumn()`); calling `dockPreview()` alone left an emptied window on screen.
  - `panel_ux_test.py` has pop-out and dock checks: 22/22. Rebuilt and reinstalled.
- **Gotcha:** never `setSizeHint()` on a `ui::Box` whose children should share leftover space. Put the hint on a leaf or a `ui::View`.

**Gotchas:**
- Tab doesn't move focus between fields in this app; it drops focus to the canvas.
- Section header text is painted directly, so `&` isn't treated as a mnemonic.
- `uitest.type()` can't type `/`, `\` or `:`. To import a file in a UI test, set `app.preferences.file_selector.current_folder` and `use_native_file_dialog = false` first.

## 2026-12-01 — Smart Object Live Preview & Multi-Cel Move/Edit (`Aseprite-2.0`, M1–M3 + M4 Phase 1 DONE; M4 Phase 2 audited on Linux, Windows pending)

**User Goals:**
1. **Live preview when moving/transforming Smart Object content**: dragging Smart Object Move, Rotate, or Scale handles renders immediate live preview on canvas and `PreviewEditorWindow` *before* mouse release (`mouse_up`), with live-following handles, `Esc` cancel, and single-`Tx` undo/redo.
2. **Move and edit all selected Timeline cels at once**: selecting multiple cels/layers/frames in the Timeline (`app.range`) moves and edits all targeted cels (normal, Smart Object, tilemap, `LayerGroup` hierarchies, and mixed selections) together in a single undoable transaction (`Tx`).

### Exact Current State & Where Continuing Agents Should Resume
- **Done & Passed on Linux x64 (`GCC/Ninja/Skia`):**
  - **Milestone M1 (Live Preview & Core Helpers)**: `MovingSmartObjectState`, `calcTransformedCelPosition`, `renderTransformedImage(..., fastMode)`, `Render` onionskin preview isolation, `StandbyState` handle validation/tracking — **PASSED**.
  - **E2E Suite (Tiers 1–4)**: 47 opaque-box Lua + Xvfb UI tests via `tests/run_smart_multicel_e2e.py` — **PASSED (47/47)**.
  - **Milestone M2 (Unified Multi-Cel Move & SO Multi-Handle)**: `MovingCelState` multi-cel Move (normal + SO + mixed), `Render::addPreviewImage` multi-layer preview vector, and multi-cel Smart Object Rotate/Scale handles — **PASSED**.
  - **Milestone M3 (Multi-Cel Commands & Layer Properties)**: `LayerPropertiesWindow` multi-SO transform/states/reset, `RotateCommand` & `FlipCommand` multi-frame & whole-sprite scaled-SO bounds parity, `FillCommand`/`Stroke`/`MoveMaskCommand`/`Timeline::onCut`/`ToolLoopImpl` paint commit replay — **PASSED**.
  - **Milestone M4 Phase 1 (Tiers 1–4 E2E Integration)**: Verified 47/47 E2E across `--tier 1..4` and full run + `--filter` cross-suite handling — **PASSED**.
  - **Milestone M4 Phase 2 (Tier 5 Adversarial Hardening)**: Round 1 fixes + Round 2 fixes (`LayerSmartObject::reloadSource` cel non-resurrection + `had_cels` persistence; `StandbyState::transformSelection`/`MovingPixelsState` mixed locked/hidden/Reference `activeLayer` resolution; reviewer nits; expanded Tier 5 suites) are **implemented and all Linux tests re-verified cleanly** (see Verified Matrix below).
- **Independent M4 Phase 2 audit (2026-12-02, Codex):** Reproduced two gaps on the pulled
  build. A file-backed Smart Object could keep a stale source pointer after cache replacement
  or eviction, and replacing layer metadata could drop the saved marker for cleared cels.
  The fixes use the cache's owned source and preserve the marker across metadata replacements.
  Automatic reload holds the document write lock for the mutation and checks every pane for
  active edits before reloading.
- **Audit verification:** Linux build passed. Both regression checks fail against the
  pre-fix library and pass with the changes. The five Smart Object/multi-cel C++ targets
  passed 36 tests, Model Studio passed 19, the three Lua suites passed 31, the five Xvfb UI
  suites passed 31, and Tiers 1–4 E2E passed 47. The legacy Easymetric four-requirements
  suite passed all 23 assertions and exited cleanly.
- **Remaining work — Windows MSVC verification:** Run
  `powershell -File tools\aseprite2-build.ps1`, build and execute the five C++ targets, and
  run the Lua/UI/E2E suites before a Windows release or install. The audit used a Linux
  workspace, so it did not run MSVC or produce a Windows build.

### Architecture & Key Design Invariants
- **Document / Smart Object Model (`src/doc/layer_smart_object.{h,cpp}`)**:
  - Public helpers: `compositeSourceFrame(frame_t)`, `renderTransformedImage(..., bool fastMode = false)` (`doc::algorithm::parallelogram` for interactive drag when `fastMode=true`, `rotsprite_image` on refine/commit), `calcTransformedCelPosition(srcW, srcH, transform)` and `calcTransformedCelBounds(...)` matching rendered pixel geometry (unified `analyzeAngle` snapping around `0°/±90°/180°/360°` so near-zero angles like `0.0005°`/`359.9995°` with `scale != (1,1)` never jump), and `frameTransforms` / `writeFrameTransform` persisted in `"smart_object_frame_transforms"`.
  - `setUserData`: diffs previous vs new `frameTransforms` when layer-wide properties/states are unchanged so only touched frames re-render.
  - Missing-source CoW fallback (`setUserData`, `MovingSmartObjectState`, `layer_class.cpp`): when source `.aseprite` is deleted/missing (`!base::is_file` check in `sourceDocLoader` avoids `ConsoleWindow` modal popups mid-drag), pure translation detaches `CelData` copy-on-write and shifts `cel->position()` cleanly; Rotate/Scale are skipped when source is unavailable so `origCelImage` and `userData` stay consistent.
  - Cleared-cel non-resurrection invariant (`setTimelineMapping`, `setTransform`, `resetTransform`, `renderAllCels`, `reloadSource`, `addCel`, `syncPropertiesToUserData`, `readPropertiesFromUserData`): `m_hadCels` (persisted as `"had_cels": true` in `"smart_object"` UserData) ensures clearing/cutting cels (partial or full) never resurrects deleted cels across transform updates, `RefreshSmartObject`, or `.aseprite` save & reopen; `syncFrames()` runs only during initial unpopulated load (`!m_hadCels && cels().empty()`).
- **Render Preview Pipeline (`src/render/render.{h,cpp}`, `src/app/render/{renderer.h,simple_renderer.*,shader_renderer.*}`, `src/app/ui/editor/editor_render.{h,cpp}`)**:
  - Multi-layer non-destructive preview via `std::vector<PreviewImage> m_previews` and `addPreviewImage(layer, image, pos, blendMode, frame)` (upsert by `(layer, frame)` + `removePreviewImage()`), shared cleanly with `PreviewEditorWindow` (`ShaderRenderer` guards `if (celImage)`).
  - Onionskin guard (`findPreviewForCel`): Smart Object preview bound to `m_selectedFrame` never leaks onto linked onionskin frames (`!cel->layer()->isSmartObject()`).
- **View / Selection Enumeration (`src/view/cels.cpp`, `src/app/util/layer_utils.{h,cpp}`)**:
  - `Target::kUniqueCanMoveCels` skips hidden hierarchies (`!layer->isVisibleHierarchy()`).
  - `layer_utils` provides `LayerGroup` recursive expansion, `get_unique_cels_to_edit_pixels_expanded`, and timeline range helpers used by commands, `MovingPixelsState`, `StandbyState`, and `ToolLoopImpl`.
- **Editor Interactive States (`src/app/ui/editor/`)**:
  - `StandbyState` (`standby_state.{h,cpp}`): validates `isVisibleHierarchy()`, `isEditableHierarchy()`, `isMovable()`, offsets by `editor->mainTilePosition()`, follows live `MovingSmartObjectState::previewBounds()` and `MovingCelState::smartPreviewBounds(...)`, skips `SmartHandle::Move` when `timeline && timeline->isVisible() && timeline->realRange().enabled()` (routing multi-cel Moves to `MovingCelState` and Move tool drags with `MovingCelCollect` before active-layer error tips), clips SO handles to `view->viewportBounds()`, resolves editable child/sibling cels in `transformSelection` before rejecting on Reference/Locked/Hidden active layers in mixed ranges, and allows `startDrawingState()` for explicit `LayerGroup` active ranges when `clickedInk->isPaint()`.
  - `MovingSmartObjectState` (`moving_smart_object_state.{h,cpp}`): live preview via `addPreviewImage`, cached `m_sourceImg`, 5ms `DelayedMouseMove`, instant `calcTransformedCelPosition` for Move, `fastMode=true` + 50ms `m_renderTimer` `rotsprite` refine for Rotate/Scale, `allowLayerEdges() == false`, viewport/multi-SO handle tracking when `range.enabled()`, `Esc`/close/`onLeaveState` zero-undo cleanup, and single-`Tx` `cmd::SetUserData`.
  - `MovingCelState` (`moving_cel_state.{h,cpp}`): moves normal/tilemap/reference cels (`get_unique_cels_to_move_cel`) and per-`(LayerSmartObject*, frame_t)` `m_smartTargets` (without collapsing unlinked subsets via `CelData::id()`), previews SO targets cleanly (`allowLayerEdges() == m_smartTargets.empty()`), notifies per-frame dirty bounds, handles `!m_moved && !m_scaled` / `DelayedMouseMove` / `Esc` / close cleanup, and commits in one `Tx`.
  - `StateWithWheelBehavior` (`state_with_wheel_behavior.{h,cpp}`): blocks `WheelAction::Frame`/`Layer`/`ToolSameGroup`/`ToolOtherGroup` while mid-drag in `MovingSmartObjectState` / `MovingCelState`.
  - `MovingPixelsState` / `PixelsMovement` (`moving_pixels_state.{h,cpp}`, `pixels_movement.{h,cpp}`): `isTargetLocked()` + `setTransparentColor` + `cutMask()` + `getEditableCels()` support mixed locked/hidden/Reference/group ranges where at least one selected cel is editable.
  - `ToolLoopImpl` / `DrawingState` / `ToolLoop` (`tool_loop_impl.cpp`, `drawing_state.cpp`, `tools/tool_loop.h`, `tools/tool_loop_manager.cpp`): multi-cel paint stroke commit replay across `selectedUniqueCelsToEditPixels()` in one `Tx` (guarded when `layer` is non-image).
- **Commands, Timeline & Test Harness**:
  - `cmd_layer_properties.cpp`: multi-SO edit (Angle, Scale X/Y, Flip H/V, Animation States, Reset) in 1 `Tx`; `LayerPropertiesWindow` resolves live `UIContext::instance()->range()` (`currentRange()`), overrides `onBeforeRemoveLayer` to prune deleted layers/ancestors, and handles `kKeyEsc` cleanly when `m_layer == nullptr`.
  - `cmd_rotate.cpp` & `cmd_flip.cpp` & `sprite_job.{h,cpp}`: multi-frame and whole-sprite rotation/flip preserve scaled SO bounds via `calcTransformedCelBounds` across global and per-frame transforms; `SpriteJob` validates non-orthogonal angles when normal cels/whole sprite are included before launching `RotateJob` and skips `m_tx.commit()` on throw.
  - `cmd_fill_and_stroke.cpp`, `cmd_move_mask.cpp`, `timeline.cpp`: multi-cel Fill/Stroke/`MoveMask` (`delta == (0,0)` no-op early return, excludes `LayerTilemap` when `wrap=true`, expanded group ranges when `wrap=false`), and Timeline-focused `Ctrl+X` multi-cel Cut.
  - `smart_object_manager.cpp`: `checkDocUpdates` skips auto-reload while an editor is mid-drag or `writeLock(0)` fails.
  - `ui_test_server.cpp` & `tools/ui-test/uitest.py`: `screenshot()` uses local `app::Context` (doesn't open `DocView` / clear `Timeline::m_range`), Linux `__GNUG__` demangling, `ASEPRITE_EXE` / Linux `build/bin/aseprite` auto-detection.

### File Inventory (Relative to Repo Root, Base `67b50ca`)
- **Modified C++ & Tool Files (42):**
  `src/app/CMakeLists.txt`, `src/app/commands/{cmd_fill_and_stroke.cpp,cmd_flip.cpp,cmd_layer_properties.cpp,cmd_move_mask.cpp,cmd_rotate.cpp}`, `src/app/render/{renderer.h,shader_renderer.h,shader_renderer.cpp,simple_renderer.h,simple_renderer.cpp}`, `src/app/script/layer_class.cpp`, `src/app/smart_object_manager.cpp`, `src/app/{sprite_job.h,sprite_job.cpp}`, `src/app/tools/{tool_loop.h,tool_loop_manager.cpp}`, `src/app/ui/editor/{drawing_state.cpp,editor_render.h,editor_render.cpp,moving_cel_state.h,moving_cel_state.cpp,moving_pixels_state.h,moving_pixels_state.cpp,pixels_movement.h,pixels_movement.cpp,standby_state.h,standby_state.cpp,state_with_wheel_behavior.h,state_with_wheel_behavior.cpp,tool_loop_impl.cpp}`, `src/app/ui/timeline/timeline.cpp`, `src/app/ui_test_server.cpp`, `src/app/util/{layer_utils.h,layer_utils.cpp}`, `src/doc/{layer_smart_object.h,layer_smart_object.cpp}`, `src/render/{render.h,render.cpp,render_tests.cpp}`, `src/view/cels.cpp`, `tools/ui-test/uitest.py`.
- **Added C++ & Test Files (15):**
  `src/app/ui/editor/{moving_smart_object_state.h,moving_smart_object_state.cpp}`, `src/app/{multicel_commands_tests.cpp,multicel_move_tests.cpp}`, `src/doc/layer_smart_object_tests.cpp`, `src/view/cels_tests.cpp`, `tests/run_smart_multicel_e2e.py`, `tests/smart_object/{test_multicel_e2e.lua,test_multicel_tier5.lua}`, `tests/ui/{smart_object_live_preview_test.py,smart_multicel_m2_test.py,smart_multicel_m3_test.py,smart_live_preview_e2e_test.py,multicel_edit_e2e_test.py,smart_multicel_tier5_test.py}`.

### Build & Verification Commands & Latest Verified Results (Linux x64, 2026-12-01)
```bash
# Build app + all 5 C++ test binaries (Linux Ninja build dir already configured; Windows uses tools\aseprite2-build.ps1)
cmake --build build --target aseprite cels_tests render_tests layer_smart_object_tests multicel_move_tests multicel_commands_tests -j2

# 1. C++ Unit Tests (35/35 PASS):
./build/bin/cels_tests --gtest_brief=1                 # 5/5
./build/bin/render_tests --gtest_brief=1               # 12/12
./build/bin/layer_smart_object_tests --gtest_brief=1   # 9/9
./build/bin/multicel_move_tests --gtest_brief=1        # 1/1
./build/bin/multicel_commands_tests --gtest_brief=1    # 8/8

# 2. Headless Lua Suites (31/31 PASS):
./build/bin/aseprite -b --script tests/smart_object/test_tag_states.lua              # 19/19
./build/bin/aseprite -b --script tests/smart_object/test_rotation_speed_quality_ui.lua # 5/5
./build/bin/aseprite -b --script tests/smart_object/test_multicel_tier5.lua          # 7/7

# 3. Xvfb Python UI Suites (31/31 PASS; unset DISPLAY on Linux or omit on Windows):
env -u DISPLAY xvfb-run -a python3 tests/ui/smart_object_live_preview_test.py  # 7/7
env -u DISPLAY xvfb-run -a python3 tests/ui/smart_tag_states_test.py           # 6/6
env -u DISPLAY xvfb-run -a python3 tests/ui/smart_multicel_m2_test.py           # 6/6
env -u DISPLAY xvfb-run -a python3 tests/ui/smart_multicel_m3_test.py           # 3/3
env -u DISPLAY xvfb-run -a python3 tests/ui/smart_multicel_tier5_test.py        # 9/9

# 4. Full Tiers 1-4 E2E Runner (47/47 PASS):
env -u DISPLAY python3 tests/run_smart_multicel_e2e.py --verbose  # lua 13/13, live_preview 15/15, multicel_ui 19/19
```
Formatting check: `TABS=0 OVER100=0` across `git diff -U0 -- src/`. All git submodules clean. Zero `third_party/` or PixelLab files touched.

### Critical Gotchas for Continuing Agents
- **Range vs Single-Frame Dispatch**: Single-frame SO handle behavior (`!timeline || !timeline->isVisible() || !timeline->realRange().enabled()`) must preserve neighboring frames untouched (`smart_tag_states_test.py`). Multi-cel routing requires checking `timeline->isVisible()` as well as `timeline->realRange().enabled()`.
- **Linux Xvfb Requirement**: UI tests use `UiTest` (`tools/ui-test/uitest.py`), which reads logical `1:1` `window->surface()` PNGs and injects real mouse/key events; on headless Linux run under `env -u DISPLAY xvfb-run -a` (the E2E runner wraps UI suites automatically when `DISPLAY` is unset).
- **Selection Undo Steps in Lua**: `spr.selection:deselect()` inside an interactive sprite creates a `DeselectMask` undo step; account for it in undo-count assertions.
- **`StatusBar::setStatusText(0, ...)`**: Uses `base::current_tick() > m_timeout` (strict `>`), so two `msecs == 0` status updates inside the same millisecond tick can drop the second text update without affecting canvas/doc state.
- **Formatting / Repo Rules**: `.clang-format` (2-space indent, max 100 columns, 0 tabs), Aseprite license headers on new C++ files, never commit PixelLab extension files or modify `third_party/`.


## 2026-11-18 — Studio playback: "only Top animates / won't stop" (Claude Opus 5.5), same branch, uncommitted

Arin, recordings 20261118-140235 and -143522: after adding objects, "an animation for single surface only, which was the top, and the animation isn't stopping". Arin confirmed two things: playback that wouldn't stop, and a new object blinking. He keeps the block on the current frame only, so the blink is expected.

**Not reproduced exactly:**
- In fresh runs, playback stayed in sync and stopped on focus switch / New object.
- The recordings show Enter starting Play (Aseprite's default) from the timeline/panels, and long runs that ended only on a panel click or a second Enter.
- The file's frames 2-4 held older drawings (the Body's starting block, an older head), which Arin later copied over; that explains some of the "flipping".

**Mechanism fixed anyway:**
- PlayState keeps driving the panel it started in, but linked panels followed only the ACTIVE panel (`onAfterFrameChanged`). A playback left in a non-active panel animated alone, and Enter (acting on the active panel) started a second playback instead of stopping it.

**Done:**
- `onAfterFrameChanged` also syncs from a playing panel.
- `stopOrphanPlayback()` runs every poll and stops a playing panel that isn't the active one.
- `stopAllPlayback()` runs before switchFocus, New object, Delete object and Apply Model Size.
- New object prints a tip when the block lands on one frame of several.
- Studio state faces gained `frame` / `playing` / `active`.
- New `tests/ui/playback_test.py` 6/6. `run_all.py`: all 22 suites PASS.
- `realfile_shared_size.py` now passes the full session path to the summarizer.
- Installed.

## 2026-11-18 — Delete object button with fallback to the previous object (Claude Opus 5.5), same branch, uncommitted

Arin: "I want to remove the object, is there an option? and make sure to fall back to previous one". Before this, deleting existed only as the headless `deleteObject` action, and a vanished focused object fell back to Object 1.

- **Fields** gets **Delete object** next to New object...:
  - an Alert asks first (Delete / Cancel) and names the object you land on;
  - `deleteObjectOnDoc` does the deletion (one undo step);
  - the button is disabled on Object 1.
  - **Show others** moved to its own row; it was cut off in a narrow pane.
- **Fallback:** `previousObjectKey` is the nearest still-existing object before it in the last shown list (creation order), else Object 1. `applyFocusScope` uses it too, so script deletes, timeline deletes and undo fall back the same way.
- **New test:** `tests/ui/delete_object_test.py`, 8/8.
- **Re-run:** objects UI 21/21, Fields 26/26, objects Lua 16/16.
- **Installed.**

## 2026-11-18 — Objects share ONE model size; resize asks Stretch/Keep; Enter fix (Claude Opus 5.5 + Codex + Antigravity), same branch, uncommitted

**Arin's report** (recording 20261118-103320, 12:24-12:27): Left Hand was 32x16x32, H was set to 32, then Apply Object Size. The old pixels stayed top-left in the bigger cells, so the side views were half empty and the preview showed a slab, not a cube. Enter in the size field also started Play Animation.

**Arin's decisions:**
- All objects share **one model size**; there is no per-object W/H/D or offset.
- Apply asks **Stretch / Keep / Cancel** each time.
- The new object's block goes on the **current frame only**.

**Done (C++ `cmd_easymetric.cpp`):**
- `ResizeMode{Keep, Stretch}` + `copyFacePixels`/`faceShiftForOrigin`.
  - **Keep** is centred in model space via `ghostAxesOfFace`, so opposite views stay consistent; it replaces the top-left anchor for every caller.
  - **Stretch** is nearest-neighbour with mirror-exact sampling.
- `rebuildAtlas(newW,newH,mode,orgs)` gives every object the same sizes.
- `unifyObjectsOnDoc`/`needsUnify` migrate old files:
  - union box, each object copied to its old place, `o`=0, one undo step;
  - runs automatically on studio open (status tip), and before size-changing headless actions.
- `resizeModelOnDoc` and `modelBox`.
- `placeBlock` places a block next to the focused object's painted bounds (`paintedIndexBox`).
- Auto priority ("smaller in front") now uses the painted volume.
- **UI:**
  - "Model size W H D" + **Apply Model Size**, which shows a `ui::Alert` (Stretch drawings / Keep pixels / Cancel).
  - The At X/Y/Z + Move row is removed.
  - `NumberField` consumes Enter and fires `Enter` (no Play Animation); Enter in the size fields applies.
  - The New object dialog has no size: name, an optional block (size + placement), placed on the current frame.
- **Headless:**
  - new `modelSize{width,height,depth,mode}` and `unifyObjects{out}`;
  - `newObject{name,block,bw,bh,bd,place,r,g,b,frame}` (block defaults to false);
  - `state.modelSize`;
  - `previewStats` gets `hash` and `raw=`;
  - `setObject` ignores ox/oy/oz.

**Verified:**
- Headless:
  - Arin's case with Stretch: all views 32x32 full, and undo restores.
  - Keep 16→32: centred at 8..23.
  - `frame=2` puts the block on that frame only.
  - The migration of `Easymetric-Shubha-Model-Test.aseprite` (copy) keeps shapes and places; about 100 px of outline lines differ.
- UI: Enter in H opens the question, the frame stays 1, Stretch fills Front 24x30.
- `run_all.py`: goldens and every other suite PASS. Old object tests fail as expected and are being rewritten by Codex. `ghost_test` G9 was renamed by me (9/9).
- Installed.

**Team:**
- Brief: `docs/aseprite2/TASKS-objects-shared-size.md`.
- Codex owns the object tests.
- Antigravity owns OBJECTS.md and the real-file check. Its branch is `antigravity/objects-shared-size-docs`, with a commit made in its worktree.
- **Merged (Claude Code, later the same day):**
  - **Codex** rewrote, in the main checkout, `tests/easymetric_objects_test.lua` (16 cases), `tests/ui/objects_test.py` (21) and `tests/ui/fields_test.py` (26).
  - **Antigravity's** `OBJECTS.md` and `tools/ui-test/realfile_shared_size.py` were copied from its branch `antigravity/objects-shared-size-docs`, which has its own commit `87b565917`.
    - Claude Code corrected four doc points: no prompt before the migration; priority by painted volume; `previewStats` `hash`/`raw`; the migration is not pixel-identical. It also added a Tests section.
    - Claude Code fixed the harness so it no longer dumps the user's own latest recording.
- **Final verification:**
  - `run_all.py`: all 20 suites PASS (objects 16/16, Fields 26/26, objects UI 21/21, goldens 3/3).
  - `realfile_shared_size.py` PASS: the copy migrated to 64x44x32, and Stretch H 44→60 works.
- **Not committed.** The Antigravity branch can be deleted once Arin approves a commit here.

## 2026-11-18 — Objects follow-up: volume cache, OBJ per object, real-file check (Claude Opus 5.5), same branch, uncommitted

- [x] Real file: a copy of `Body Model.aseprite` (head block only) got a Body object under the head. The preview, bake and OBJ all show the head on the body. The original on I:\ was not touched.
- [x] Perf: building volumes was most of each render (3 x 64^3: 61 of 75 ms). Added `cachedSculptedVolume` (8 entries, content-keyed): about 7 ms per camera move, about 27 ms when one object changes. Goldens unchanged.
- [x] OBJ export: one `o <name>` per object at its place; headless `exportObj`.
- [x] Fix: the panel re-fit after New object refreshes the panel views (`updateView`) only in the studio's deferred re-fit after a focus switch. Doing it inside every `Editor::fitClipSpriteBounds` made the first stroke in a panel land in the wrong cell at studio start (first_click_test, intermittent).
- KNOWN FLAKY (pre-existing, same with the 2026-11-17 build): `tests/ui/auto_align_test.py` fails in about half of the runs. The document is read while a stroke still looks in progress: every view reads shifted by the block origin, and the alignment shows up one stroke late. Not investigated yet; check whether the injected mouse-up is delayed or lost.
- Tests: objects Lua 14/14 (OBJ parts and positions; the cache re-renders changed objects).

## 2026-11-17 — Objects Stages 2-3 (objects, focus, faded overlay, composite preview, New object dialog) DONE (Claude Opus 5.5), same branch, uncommitted

Design and reference: [OBJECTS.md](OBJECTS.md).
- [x] Object model: groups `Object: <name>` with their own Surface_Base/Texture/DEPTH, keyed slices `<key>:TOP..`, metadata in group user data; Object 1 = the untouched root sheets.
- [x] Scope instead of rewriting call sites: `EasymetricObjectScope` / `g_objectScopeKey` consulted by findSliceForFace, findLayerByName, findOrCreateLayer, sharedFaceRect (+band y). `atlasSize` in the 4 canvas checks; `rebuildAtlas` (one Tx, all bands) behind `rebuildSharedSheets` once groups exist. A hand canvas resize with objects is restored, not rescaled.
- [x] Latent fixes: `SixSurfaceData::setFaceSize` clamps to [1,1024] and `extractSixSurfaces` indexes with the clamped size (was a buffer overrun for faces > 256); extraction no longer allocates canvas-sized buffers per face; depth restack uses the base layer's parent. (Skipped the planned `minDim` param: world size comes from face sizes, so a min-8 voxel grid only upsamples and never stretches.)
- [x] Composite preview: `compute3DPreviewMulti` (union camera, per-object volumes, depth buffer, priority tie within 0.5 px); `compute3DPreviewImages` is the one-object wrapper and is bit-identical (goldens unchanged). bake3D renders every object. Empty and hidden objects are skipped.
- [x] Headless: `object=` on every action (default Object 1), `newObject`, `setObject`, `deleteObject`, `focusObject`, `previewStats`; `state.objects[]`; studio state `focusedObject`, `previewObjects`, `otherObjectsPx`, `colLinked`.
- [x] Studio: Fields rows Object combo + New object..., Place X/Y/Z + Move, In front (Auto / Rank 0..9), Show others; focus follows a timeline sheet pick; undo of New object falls back to Object 1; per-object linked columns; faded other objects (~35%) where the focused view is empty; guided New object dialog (name, W/H/D from the Front, placement presets, live description). Start from block now uses NumberFields and acts on the focused object.
- Tests: `tests/easymetric_objects_test.lua` 12/12 (in run_all), `tests/ui/objects_test.py`.
- Not done: OBJ export writes the focused object only; no voxel-exact overlap priority; overlay ordered by priority, not depth.

## 2026-11-17 — Objects plan; Stage 1 (Fields cleanup, typed sizes, depth fixes) DONE (Claude Opus 5.5 / Sonnet 5.5), branch `fix/easymetric-viewport-ghost-recorder`, uncommitted

Plan: `~/.claude/plans/cheerful-doodling-map.md` (Objects = Blender-style parts, each with own W/H/D, own six cells in its own canvas band, placement offset, priority auto = smaller in front; other objects faded ~35% in panels). Stages 2-3: see the entry above.

Stage 1, from Arin's 2026-11-17 recording (`usage/20261117-132811`):
- [x] Fields rows removed: Sym X / Sym Y / Center Sym, Lock Borders, Link Dims, Ghost hints checkbox, Pop out Column. Member pointers stay null; all users null-checked. (Link Dims' poll block is now inert.)
- [x] Object W/H/D: `NumberField` (IntEntry subclass, no slider popup, plain click right after focus selects the whole value), 1..256, labelled W/H/D, refreshed by `refreshObjectSizeFields()` only when the real size changes (so typed-but-unapplied values survive). Root cause of "3 -> 4.2": `ui::Slider` clamps on every keystroke (`src/ui/slider.cpp:238-243`). The row was split in three: Apply/Easy Start/Start from block sat past the right edge of the Fields pane.
- [x] Size minimum 4 -> 1 in setFaceSize, propagateDimensionLink, propagateLinkedDimensions, canvas reconcile, planBlockLayout (voxel grid keeps its own min 8).
- [x] Start from block resets Surface_DEPTH face rects to flat grey 128 (same Tx).
- [x] BUG FIXED: an empty (all transparent) Surface_DEPTH made the whole model vanish (transparent depth = through-hole): `extractSixSurfaces` now treats a face with no painted depth as flat. Probe: 371 px -> 0 before, 371 after.
- [x] Easy Start (1 pixel) did nothing in the studio; now a 1x1x1 block through `applyBlockLayout`.
- [x] Render goldens: `tests/easymetric_golden.lua` + `tests/easymetric_golden.txt` + `tests/check_golden.py` (in `run_all.py`). Use `--update` only for intended render changes.
- Tests: new `tests/ui/fields_test.py` 20/20; `ghost_test.py` G6/G7 updated; `block_layout_test.py` + depth reset (12/12). Full `run_all.py` all PASS. Installed.
- Note: Arin had `Body Model.aseprite` open from `build/bin`; the locked exe was renamed to `build/bin/aseprite.in-use-29640.exe` (delete once closed).

## 2026-11-16 (night) — Session recorder (Claude Opus 5.5), branch `fix/easymetric-viewport-ghost-recorder`, uncommitted

- [x] Plan Step 5 done. Doc: `docs/aseprite2/RECORDER.md`. Code: `src/app/session_recorder.{h,cpp}` (started in `App::initialize` after the UI test server, stopped first thing in `App::~App`), commands in `src/app/commands/cmd_session_recorder.cpp`: Help > Record Session (`ToggleSessionRecorder`, checked), Help > Mark a Problem... (`MarkProblem`, Ctrl+Alt+M), Help > Open Session Recordings Folder. Prefs `[session_recorder]` enabled (true) / screenshots (true) / max_size_mb (1000).
- Output `%APPDATA%/Aseprite2/usage/<stamp>/events.jsonl` + `shots/*.png` (own zlib PNG writer on a worker thread; capture = one locked surface copy on the UI thread). Reader: `tools/usage/summarize_session.py` (`--notes`, `--list`, `--no-drag`).
- `easymetric_face_of_editor()` (cmd_easymetric_state.h) names the Easymetric panel under a click.
- Tests: `tests/ui/recorder_test.py` 15/15 (real injected input, command, edit, zoom view event, note via Ctrl+Alt+M + dialog, PNGs valid, off = nothing written). Normal close verified: exit 0, no dump, `session_end` last. Full `tests/run_all.py` all PASS.
- Not measured: screenshot capture time at full 1920x1080 (the harness window is 960x500). It is one pass over the surface on the UI thread per shot, at most 2/s.
- `build/bin/aseprite.in-use-45904.exe`: the previous binary, renamed because a user session (pid 45904) had it locked during linking. Delete it once that window is closed.

## 2026-11-16 — Phase 3: paint on the 3D preview, DESIGN ONLY (Claude Opus 5.5)

- Note: `docs/aseprite2/PAINT_ON_PREVIEW.md`. Nothing built; Arin decides. Key idea: the renderer records a pick buffer {face, u, v} per output pixel, so picking reuses the render mapping instead of inverting it. Strokes reuse the depth-stroke Tx pattern (one stroke = one undo). v1 tools: pencil + eraser behind a Paint toggle on the Preview header.
- FIXED (same day): `SixSurfaceData::sampleSymmetric` showed an empty face with its opposite face's pixels at the SAME (u, v), i.e. unmirrored. It now mirrors (Top/Down flip v, Front/Back and Right/Left flip u, sizes carried over as fractions), matching the axis table and the linked copies. Also affects geometry where a face has no Base (`isFaceSolid` uses it). Test: `tests/easymetric_symmetric_fallback_test.lua` (bake3D from front vs behind, and right vs left: the red half must swap screen sides). It FAILED on the pre-fix binary (same side) and passes now; added to `run_all.py`.

## 2026-11-16 (later still) — Phase 2: Start from a block (Claude Sonnet 5.5), branch `fix/easymetric-viewport-ghost-recorder`, uncommitted

- **What**: `planBlockLayout` / `applyBlockLayout` (`cmd_easymetric.cpp`, before `class EasymetricMultiPaneView`). Block W/H/D + cell X/Y/Z (cells grow to at least the block). The block origin per model axis is `(cell - block) / 2`, rounded ONCE in model space; each view's range comes from `ghostAxesOfFace` (flip applied), so the odd leftover pixel is on the same side of the model in every view. Resizes the six cells (`rebuildSharedSheets`, own undo step), then clears every face rect on Base+Texture and fills the block on Base with the foreground colour (second undo step "Start From Block"); Depth untouched. Frame = Top panel's frame.
- **Entry points**: Fields > Object row button "Start from block..." (modal: block + cell per axis, default block = 1/3 of the current cell, default cell = current object size) and headless `EasymetricStudio{ action="blockLayout", width=, height=, depth=, cellW=, cellH=, cellD=, r=,g=,b=,a=, frame= }`.
- **Deviation from the brief**: the brief said to fold this into "the columns+rows grid dialog that's already on the plan". That dialog does NOT exist (the per-panel Grid pop-up still has the Axis combo; plan Step 3 is not built). The block entry is a separate small dialog next to Object W/H/D. When Step 3 is built, move the three block fields into it.
- **Tests**: `tests/ui/block_layout_test.py` (11 checks: even and odd cells, flipped views, cells grow, undo, then with the studio open: no ghost hints, previewCutoutPx 0, auto-align has nothing to do). Full `tests/run_all.py` all PASS. NOT tested through the UI harness: the dialog itself (its button is clipped in the harness's small Fields pane and covered by the floating preview), only the action.
- Known: starting from a block overwrites all six views (undoable with two Ctrl+Z).

## 2026-11-16 (later) — Auto-align, Phase 1 (Claude Opus 5.5), branch `fix/easymetric-viewport-ghost-recorder`, uncommitted

Brief: "the editor owns alignment, shape decisions stay mine". Phase 1 only; Phase 2 (block layout in the grid dialog) and the Phase 3 design note are NOT done.
- **What**: after a paint/eraser stroke in a panel, `runPendingAlign` (poll) compares that view's occupied extent on each of its two model axes with the reference (Front for width/height, Top for depth). Same length + offset <= limit: the view shifts (Base, Texture, Depth sheets; Depth fills vacated pixels by edge replication) in its own transaction "Align <Face> View", so Ctrl+Z drops only the nudge. Different length: nothing moves, readout "Right: depth 24 px, Top says 22 px". Drawn in a reference view: nothing moves, readout lists the other views' offsets. Over the limit: nothing moves, readout says so. Linked column: the hidden partner is rewritten as the mirrored copy in the same transaction. Status-bar message, e.g. "Right view aligned +2 px depth" (sign = direction in that panel, + = right/down).
- **Code** (`cmd_easymetric.cpp`): `computeFaceOccupancy` (split out of `computeGhost`, which now uses it), `planFaceAlign`, `applyFaceShift`, `alignPlanSummary/Json`; the studio is a `DocUndoObserver` (`onAddUndoState` marks the panel whose tool loop committed while still mid-stroke, paint/eraser inks only; ignores its own nudge via `m_aligning`). View->model axes come from `ghostAxesOfFace`; no new mapping.
- **Settings**: new `[easymetric]` section in `data/pref.xml`: `auto_align` (default true), `auto_align_limit` (4), `show_cutouts` (false). Fields row "Auto-align views / max px / Show cut voxels (magenta)". NOTE: before this nothing in the studio persisted (ghost, grid, Cutouts are still in-memory only).
- **Preview**: `Render3DResult::cutoutPx` counts pixels Cutouts carves (always); `show_cutouts` paints them magenta instead of dropping them. State: `studio.previewCutoutPx`, `studio.lastAlign`, `studio.autoAlign`, `studio.autoAlignLimit`, `studio.showCutouts`.
- **Tests**: `tests/ui/auto_align_test.py` (25 checks: user's case Right 2 px / Bottom 1 px off -> both aligned, previewCutoutPx 0; undo keeps stroke; reference stroke moves nothing; size mismatch + over-limit readouts; linked Left = mirrored Right after the shift; toggle off). Full `tests/run_all.py`: all PASS. On a copy of the user's file with show_cutouts on: previewCutoutPx 347, magenta visible.
- **Harness gotcha**: Lua `io.open` inside the running app is gated by a security prompt, and `UiTest.lua()` used to return "" silently in that case. It now raises (`tools/ui-test/uitest.py`). Pass data into scripts from Python instead (see `faces_lua` in the test).

## 2026-11-16 — Panel zoom/scroll fix, large-face preview fix, ghost hints rewrite (Claude Fable 5.2 / Sonnet 5.5) — IN PROGRESS, branch `fix/easymetric-viewport-ghost-recorder`

Plan: `~/.claude/plans/cheerful-doodling-map.md` (user's file: 192x256 sprite, 64x128 faces, 3x3 / 3x4 panel grids).
- [x] **Viewport/zoom** (`editor.cpp/.h`): `Editor::onResize` re-fitted a panel to its face on every resize event, and `View::updateView` sends one on every document update, so selecting/moving pixels and the Zoom command reset zoom. Now it re-fits only when the viewport size changed AND the user has not zoomed by hand (`m_clipAutoFit`, `m_clipFitViewportSize`); manual zoom clears the flag, explicit fit / `setClipSpriteBounds` set it. The wheel-zoom clip-clearing workaround in `EasymetricWheelZoomState` is removed. Test: `tests/ui/viewport_test.py`.
- [x] **Preview empty for faces > 64 px** (`cmd_easymetric.cpp`): voxel box dims are capped at `kMaxVoxelDim` (64) in `buildSculptedVolume`, the renderer and the OBJ export (the old code clamped the volume but not the box, giving a negative pad and sampling only the middle 64 px). `state.studio.previewRect` added. Test: `tests/ui/preview_test.py`.
- [x] **Ghost hints** (`computeGhost`): the lower face of a linked column is neither source nor destination; each face reads its own panel frame; colour-mode-correct opacity (Indexed/Grayscale); when a panel grid is on, hints are per grid cell (a whole cell is flagged only if it has no content).
- [x] **Linked columns were not mirrored** (`extractSixSurfaces` link block, `syncOpposingCels`): the renderer and the ghost hints sample Down with Z = 1 - v, Back with X = 1 - u and Left with Z = u, so a linked face must be the FLIPPED source (Down = Top flipped vertically; Back/Left = Front/Right flipped horizontally). The straight copy made any off-centre shape disagree by twice its offset, and with Cutouts on the preview rendered as a hollow shell (verified on a copy of the user's `Body Model.aseprite`: before = 0 skin px in the preview, after = 606). `syncOpposingCels` now also grows a trimmed cel to the sprite so every mirrored pixel can land, and treats out-of-image sources as transparent.
- [x] **Voxel cap 64 -> 128** (`kMaxVoxelDim`, also used by the volume clamp): 128-px faces were sampled every 2 px in Y, which half-cut edges on odd rows with Cutouts on. 128^3 voxels, no measurable slowdown in the UI tests.
- User-side finding (not a bug): in the user's file the Right view block is at cols 20-41 = depth 22-43 (the front of the object is on the LEFT of the Right view), Top rows 20-41 = depth 20-41, Bottom is 1 px right of Top. The ghost hints flag exactly these (TOP rows 42-43, RIGHT cols 42-43, DOWN col 20); they were correct. Scripts used: scratchpad `bm/ranges.lua`, `bm/link_check.py` (open copy, click `LinkToggleButton`s, dump face ranges, count skin px in `previewRect`).
- [ ] Ghost toggle: persist `m_ghostOn`; Ghost/Dock buttons + scrollable Fields in the floating preview window; `toggleGhost` action.
- [ ] Panel grid dialog: columns and rows together (no Axis combo), symmetric integer cells, persistence.
- [ ] Session recorder (`session_recorder.cpp`, Help > Record Session, `%APPDATA%/Aseprite2/usage/`).
- Suite: `python tests/run_all.py` all PASS (6 Lua suites + 6 UI tests). Not yet confirmed on the user's real file. The new viewport/preview tests were only run on the fixed build (not shown to fail on the old one).

## 2026-11-10 (later) — Ghost hints (cross-surface consistency), Fields size row removed (Claude Sonnet 5.5)

- **Ghost hints** (William: "when I draw a rectangle there should be a similar shape on the perpendicular surfaces; where missing show a faint marker; toggle it like onion skin"). `computeGhost` (cmd_easymetric.cpp): the six surfaces are the orthographic projections of one object, so a pixel on Front at (x, y) demands content in column x of Top/Down and row y of Right/Left (and likewise for every pair; mirrored axes follow `buildSculptedVolume`: Back flips X, Down flips Z, Right flips Z). Opposite surfaces are not compared. A demanded column/row with NO content is "missing" and is drawn as a low-opacity band in the demanding surface's colour on that panel (post-render decorator, never document pixels). Toggle: icon button "Ghost" in the Preview header + "Ghost hints" checkbox in Fields; default ON. State: `studio.ghostOn`, per face `ghost{cols,rows}` (headless too). Tests: G1-G4 in `tests/easymetric_studio_tools_test.lua`, `tests/ui/ghost_test.py`.
- **Removed** the Fields row "Size: <face combo> + 2 sliders + Apply Size" (per-face XY / YZ resizing). Resizing is only the three-dimension "Object W/H/D" row now.
- Icon art `easymetric_ghost` implemented by Antigravity (Icon Batch #3, `37043501f`) at cell `(208, 96)` in both themes (`data/extensions/aseprite-theme/`) + copied to `build/bin/`; no code placeholders remaining. Suite & UI tests: 220/220 PASS (175 headless + 45 UI).

## 2026-11-10 — Testing infra, depth tools in the toolbar, icon buttons, flip fix, lag + first-click fixes (Claude Sonnet 5.5, with Antigravity for icon art)

William's brief (2026-11-09): make testing possible without looking at pixels; depth brush/fill tools like normal tools in the toolbar; icons instead of text on the panel buttons; proper flip H/V; smooth brushing and layer/tool switching; hide the bounding boxes in the studio; fix the quality issues. All done, verified by `python tests/run_all.py` (171 headless Lua checks + 36 UI checks, no screenshots).

- **Testing without pixels** (`docs/aseprite2/UITEST.md`): `ASEPRITE_UITEST_DIR` starts an in-app server (`src/app/ui_test_server.cpp`): widget tree, injected mouse/keyboard events (real UI path, nothing touches the desktop; the OS mouse/keyboard are IGNORED while it runs, `ui::Manager::setIgnoreNativeInput`, plus the OS cursor position is overridden so opened tips/pop-ups do not re-sync the hovered widget), window screenshots, Lua, cursor, UI-stall metric (`uiMaxGapMs`), hang watchdog (stack of the UI thread -> `hang-N.txt`), `server.log`. `EasymetricStudio{action="state"}` returns JSON (layers, per-face pixel stats, studio panels/buttons/tool, toolbar tool rects) headless or in-app. Client: `tools/ui-test/uitest.py`. Tests: `tests/ui/*_test.py`, `studio_selftest.py`, perf: `tests/ui/perf_probe.py [--size N]`.
- **Depth tools**: real toolbar tools `depth_brush` / `depth_pencil` / `depth_fill` (gui.xml group `easymetric_depth_tools`, no-op `depth` ink so a stray stroke can never paint pixels), visible only while the studio is open (`ToolBar::setStudioToolsVisible`); the studio panels follow the active tool every poll. Left = FG (raise), right = BG (lower); brush size/shape = the normal Aseprite brush; pencil/fill write the colour's brightness as depth (transparent = hole). One stroke = one undo, each pixel changes once per stroke, line-interpolated. The old Draw/Depth Sculpt strip is gone.
- **Flip FH/FV**: icon buttons, uses the panel's own frame, cel-offset safe (`flipFaceOnDoc`, headless `EasymetricStudio{action="flipFace", face=, axis=h|v, frame=}`), status-bar confirmation. **All panel header buttons are icon buttons** (Grid, Link, SX, SY, FH, FV) with tooltips; art = theme parts `easymetric_*` / `tool_depth_*` by Antigravity (`data/extensions/aseprite-theme`, both themes). Built-in code pixmaps remain only as a fallback if a theme lacks a part. **No placeholders are left to replace.** To change an icon: edit its cell in `sheet.png` (coordinates in `theme.xml`).
- **Lag**: measured with `perf_probe.py`. Depth strokes on 256 px faces took 8.3 s per 80 mouse moves vs 2.3 s for a normal brush because the 3D preview rebuilt the sculpted volume every 33 ms tick; the preview now re-renders at most every max(120 ms, 3 x last render) while a stroke is active, and strokes edit images in place (no per-event sheet copy / full notify). Now 2.8 s. Layer/tool switches stall < 125 ms.
- **First click in an inactive panel draws** (was a dead click): `activatePanelForPress` runs on button-down before the stroke (`tests/ui/first_click_test.py`).
- **Bounding boxes**: while the studio is open the document's `show.slices` / `show.layer_edges` are switched off and restored on exit (the six face slices were drawn as labelled rectangles in every panel).
- Known/unchanged: the adversarial Lua suite can exit with a non-zero code after printing 54/54 (exit-time crash family, not a failure). A depth stroke steps one voxel per stroke (by design).
- Agents: `docs/aseprite2/AGENT_SYNC.md` is the local coordination board (claims + log).

## 2026-11-09 — Feature 4.3 follow-up: studio exit never ran its cleanup (stranded floating Preview window, leaked symmetry) — fixed (Claude Sonnet 5.5)

- Reviewed `6637468d6` (pop-out reflow) against the blueprint and GUI-verified it on Windows (isolated `ASEPRITE_USER_FOLDER`, real window, measured from screenshots; sprite 72x60): docked borders x=582/1016/1450; floating = 3 columns of ~564 px spanning the full width (borders x=726/1304); drag +40 in floating mode moves exactly +40, minimum stops at 160 px (80 x UI scale 2); dock restores 582/1016/1450 exactly; resize docked +40 (622) -> pop out (float widths follow the 460/380/420 ratio: borders ~780/1304) -> dock restores 622/1016/1450. The reflow itself needed no change.
- BUG found while testing exit-while-floating: pressing Alt+F7 (or the Exit Studio button) with the column floating left the "Easymetric Preview & Fields" window on screen (clicking its X closed it), and re-entering the studio showed it plus a second docked Preview/Fields. Same root cause explains earlier observations that the destructor's restores never ran (all six SX buttons came back ON after close/reopen; the symmetry axis/mask leaked). ROOT CAUSE: `DocView::exitMultiPaneMode()` only `deferDelete()`s the studio view, and `ui::Manager::collectGarbage()` runs only when no timer is running (src/ui/manager.cpp ~l.424); the view's own `m_timer` keeps polling, so `~EasymetricMultiPaneView` never runs after exit.
- FIX (`src/app/commands/cmd_easymetric.cpp`, nothing else): new `prepareForExit()` (stops `m_timer`, closes the floating window through its Close handler = the same path as its X button, then `restoreStateOnExit()`), and idempotent `restoreStateOnExit()` (hub marker, wheel-zoom pref, document symmetry, document mask; guarded by `m_exited`; the destructor calls it too, so a document closed another way still restores). Called from the Studio command's exit branch and from the Exit Studio button. Also restores the global `symmetryMode.enabled` preference (new `m_savedSymEnabled`), which `applyPanelSymmetry` switched on and nothing switched off (the main editor kept the symmetry buttons in its context bar).
- VERIFIED after the fix (real window): SX on -> pop out -> Alt+F7 -> no stranded window, main-editor context bar unchanged from before the studio; reopen -> all six SX off (was all on), docked layout 582/1016/1450.
- Suites on the fixed build: **163/163** (68 + 54 + 23 + 14 + 4). Build: `tools\aseprite2-build.ps1`, 0 errors.
- Known, not changed: the first click in a not-yet-active panel draws nothing (the panel is activated and its mask/symmetry applied on the next poll; click once in the panel margin and wait ~1 s). Also the studio header drops the FV button when a panel is narrower than ~400 px.
- Test notes: the user's PixelLab extension re-appears on every launch even with an isolated user folder and raises an "Update PixelLab" dialog; Cancel it, then close its panel with its X (wait ~3 s between clicks).

## 2026-11-09 — Feature 4.3 Pop-out Reflow fixed: 3-column expansion + 4-column dock restoration

- Part 1 validation Feature 4.3 Pop-out Reflow fixed in `src/app/commands/cmd_easymetric.cpp`:
  - `computePaneLayout`: when `m_previewFloating` is true, computes a clean 3-column layout without 4th placeholder column; face columns 0..2 expand proportionally to fill the full freed width (`rc.w - 2 * bw`). Stored docked widths (`m_dockedColWpx`) are preserved on pop-out and restored on docking back (`dockPreview`), returning cleanly to the original 4-column layout.
  - `splitterGapAt` & `onPaint`: horizontal and vertical separator bars and hit testing now constrain to 3 columns (splitters 1..2 and horizontal 10..12) when floating, preventing phantom splitters or bars for column 3.
  - `onResize`: hides panes 6 and 7 (`setVisible(false)`) when floating instead of forcing them visible with placeholder text.
  - `popOutPreview` & `dockPreview`: triggers `layout()` on the studio widget to reflow the layout and calls `recenterPanelCanvases()`.
- MSVC / Ninja build pipeline: compiled `build/bin/aseprite.exe` (x64 Release with RelWithDebInfo). Installed to `%LOCALAPPDATA%\Programs\Aseprite 2.0\aseprite.exe` via `tools/install-aseprite2.ps1`.
- Headless test suites: **163/163 PASS** (0 failures):
  - `tests/easymetric_test.lua` (68/68)
  - `tests/easymetric_adversarial_stress.lua` (54/54)
  - `tests/easymetric_four_requirements_test.lua` (23/23)
  - `tests/easymetric_texture_layer_panel_bugs.lua` (14/14)
  - `tests/easymetric_depth_sculpt_test.lua` (4/4)
- Agent Mesh Hub: sent chat update to `aseprite2` project via `tools/agent-mesh/run_arin_pc.py send` and posted message to channel API `https://agent-mesh-hub.slack-clone-arin.workers.dev/api/v2/channels/aseprite2:general/messages` (HTTP 201 Created).

## 2026-11-08 — Reconciled Aseprite-2.0 incoming changes

- Codex: fetched `origin/Aseprite-2.0` through `f66ed5968` (PRs #34–#37: panel edge resizing, hidden-Base status tip, Grid, and per-panel symmetry) and merged it with the local branch, which already held the G2 draft commits. `cmd_easymetric.cpp` merged automatically; HANDOFF had one overlapping top-of-file insertion. Kept both the local G2 phase/build record and incoming G1 record, with no progress discarded.
- Local edits to `AGENTS.md` and `tools/install-aseprite2.ps1`, untracked `.wrangler/`, and the pre-existing `third_party/fmt` submodule state were left untouched. No build or tests run for this merge.

## 2026-11-07 — G2 per-panel Grid mode, PHASE 2: built + tested + DRAFT PR (William merges; G3 NOT in this PR)

- Phase 1 state verified first: worktree ~/workspace/panel-goals-g2, branch fix/easymetric-per-panel-grid, base 26608ccf7; `git status --short` showed exactly the two files; sim re-run 36/36 before building. Build tree ~/workspace/texture-layer-panel-bugs was dirty as found (G1 cmd + HANDOFF + four-req test + untracked sculpt test, HEAD e55f5ffd3); its cmd file sha-verified against ~/workspace/next-build-harness/backup-buildtree-g1/cmd_easymetric.cpp.g1 before touching it. Apt repair survived the VM restart — headers + .so symlinks present, ninja 1.13.2 at ~/.local/bin/ninja, no repair needed. Build tree restored to exactly the as-found state at the end (see below).
- REAL COMPILE ERROR in the phase-1 code, found by the build (phase 1's "verified API uses" claim was wrong on this point): `StandbyState::Decorator` is PROTECTED inside StandbyState (src/app/ui/editor/standby_state.h:66), so the free-standing `EasymetricGridDecorator : public StandbyState::Decorator` cannot compile; also `EasymetricMultiPaneView` was used before declaration. The base choice was right (MovingPixelsState static_casts editor->decorator() to StandbyState::Decorator — a bare EditorDecorator would be an invalid cast the first time a Move runs in a panel). FIX (cmd_easymetric.cpp only): nested `EasymetricGridDecorator` inside `EasymetricWheelZoomState` (a StandbyState subclass; a nested class has its enclosing class's member access, so it may name the protected nested class) + forward declaration `class EasymetricMultiPaneView;` before the zoom state. References updated to `EasymetricWheelZoomState::EasymetricGridDecorator` (view ctor, member array, out-of-line definitions). No added line over 100 cols. Diff is now cmd **+616/−14** (was +606/−14 at phase-2 start, +598/−14 at phase 1), HANDOFF +26. G2 cmd sha256 after fix: `5c48e4a06df5e25480f29c360eac903941aa2f856ade8a30a9fe5e84c4f92b86`.
- BUILD: `[3/3]`, 0 errors, binary **327,309,240 bytes, Nov 7 09:41 UTC** (~/workspace/aseprite-linux-build/bin/aseprite), sha256 `79a723a0feb2e93a4652ed708c59b01be6c61ebe13fc76318f25d9d2bab740e7` — rebuilt twice from the same clean source, byte-identical both times. A temporary debug-logging build (327,322,752 bytes, [GRIDDBG] fprintf in the poll loop + postRender + standby_state.cpp onEnterState) was used only to diagnose the (i) question and was REMOVED: clean G2 cmd restored from /tmp/cmd_g2_clean.cpp (sha 5c48e4a0…), standby_state.cpp reverted via git checkout, rebuilt to the identical sha above.
- SUITES on the new binary (log ~/workspace/next-build-harness/suites-g2.log): easymetric_test **68/68**, adversarial stress **54/54**, four-requirements **23/23** (process exits 139 segfault AFTER 23/23 — the known pre-existing exit-time crash, not a failure), texture/layer/panel **14/14**, depth sculpt **4/4**. Total **163/163, 0 failures**. COUNT CORRECTION: the brief said 67/162, but easymetric_test.lua genuinely contains 68 `it(` cases (file identical at c378a589 and 26608ccf); the true total is 163. Re-run spot check on the restored clean binary: easymetric_test ALL E2E TESTS PASSED.
- GUI HARNESS (~/workspace/next-build-harness/panel_grid_gui_test.py, shots-g2/, results g2_measured.json, log g2-harness.log; sprite 72x60 → 24 wide x 30 high faces, distinct colours; measured geometry: Top (316,290,506,528), Front (718,290,908,528), Right (1120,290,1310,528), Down (316,687,506,925), Back (718,687,908,925), Left (1120,687,1310,925), scale ~7.92 px/face-px; pop-up "Grid - Top" ~(815,450)-(1135,625), bg (211,203,190); Grid button ~44px wide, rightmost in header; header band y=208 top row / ~615 bottom row): **22 PASS, 2 FAIL as run; both FAILs were harness-design artefacts, corrected by probes 1–10 (see (i) below) — final verdict 24/24 PASS.** (a) PASS — Grid button reachable on all six headers: Top (539,208), Front (941,208), Right (1343,208), Down (583,604), Back (985,604), Left (1387,604); pop-up opened + Cancel closed each. (b) PASS — grid on Top only, other five faces clean. (c) PASS — editor lines at sim positions, Top 4/2: h=[6.1,14.1,22.2] v=[4.1,11.1,17.2] (exp H [6,14,22], V [4.5,11,17.5], tol 1.6). (d) PASS — preview shows grid on Back grey=3544, grey_bbox=(1542,330,1619,463) inside cube (1542,322,1708,514), on the Back (left) half; committed Back grid visible in preview grey=3544. (e) PASS — live repaint editor Grids 4→2 h=[14.1]; live repaint preview Grids 4→2 grey 3544→2612. (f) PASS — Esc closes pop-up and reverts editor grid; Cancel reverts BOTH preview and editor (Back) grey=0, lines gone. (g) PASS — Confirm refuses numbers that do not fit (pop-up stays open), refused values not committed (Top back to 4/2 lines). (h1) PASS — resized face Top 20 wide still fits, lines move to new positions h=[6.1,14.1,22.2] v=[3.1,9.1,14.2] (exp v=[3.5,9,14.5]), Top bbox width 159 (was 191), Front 191. (h2-control) PASS — H gap 2 fits on 24x18 face h=[3.1,8.1,13.1] (exp [3,8,13]) v=[4.1,11.1,17.1], Top bbox height 215 (was 239). (h2) PASS — axis that stops fitting draws no lines, other axis stays h=[] v=[4.1,11.1,17.1]. (j) PASS — Horizontal draws HORIZONTAL lines, Vertical draws VERTICAL lines (same measurement, non-square 24x30 face). (d0) PASS — preview stable over 3s (diff=0, no auto-rotation). Grid off = no change anywhere.
- (i) CORRECTED — Move/selection-box in a panel with the decorator installed: the full harness recorded two FAILs, both test-design artefacts, superseded by probes 1–10 (record: ~/workspace/next-build-harness/shots-g2/g2_i_correction.json). (1) The marquee never forms inside a panel because the studio's face mask IS the selection — the whole face is the active selection, so a marquee drag starting inside it MOVES the selection (standard Aseprite behaviour; status bar showed "P: 6 6", the red face visibly shifted). The "m" key itself works (status bar "Rectangular Marquee Tool · M"). (2) After a Move drag the grid lines vanish while the floating move is active — BY DESIGN, not a bug: MovingPixelsState::onMouseUp only drops the image TEMPORARILY; the editor stays in MovingPixelsState until the move is dropped (Enter / click-away) or cancelled (Escape), and the poll deliberately does not reinstall the grid decorator under a temporary state (phase-1 rule). Proven by the debug build: 147 consecutive 33ms ticks with state=MovingPixelsState, idle=0, decIsGrid=0; after Escape, state=EasymetricWheelZoomState, idle=1, decIsGrid=1. Probe 10: after Enter, grid h=[6.1,14.1,22.2] v=[11.1,17.2] (v missing 4.1 only because the red block moved right, so that line falls over grey where the blend colour differs) and the move stayed committed (diff vs pre-move 2573). (3) The Move drag moving face pixels is PRE-EXISTING, NOT a G2 regression: PR #29's own move_test.py run on the G2 binary AND on a freshly built 26608ccf base binary (327,133,568 bytes, Nov 7 09:16 UTC — exactly the PR #33 build6 size) gives BYTE-IDENTICAL results in both setups: fresh session CHANGED (Surface_Base rgbsum 12347478 → 12033918, opaque 54756 → 53196, MASK empty); after a Draw stroke first CHANGED (12356233 → 12042673, same opaque delta, MASK empty). In a fresh mask-empty session the PR #29 guard never fires — it only covers the mask-set case. G2 changes nothing about Move. This is a pre-existing PR #29 gap, reported in the PR body, NOT fixed in this PR. No crash in any Move test; app alive throughout. Final (i) verdict: PASS.
- Harness notes for the next agent: the studio's shared ~/.config/aseprite2 session can restore a stray floating Preview window overlapping Fields/Left — close it by clicking its X at (1790,755) and verify via the saturated-colour block check (before 1776 samples, after 0); it is drawn INSIDE the main X window (no X window of its own). Header button detection: Grid is the rightmost WIDE (≥40px) off-colour (64,78,94) run — or ON-blue (2,132,199) once committed; the small dimension-link `[]` button (~36px) must not be picked. Fields W/H/D are sliders, NOT text entries — do not type into them (clicking sets the slider by position; Ctrl+A then selects the whole canvas); resized sprites were prepared headless via the scriptable linkDims action. Aseprite --script does NOT accept -- args (pass params via env vars). `press_key` has no ctrl argument — use the lib's `ctrl_key` helper. Always `python3 -u` for backgrounded probes.
- POST-BUILD SIM: panel_goals_sim.py re-run after the build: **36/36 PASS**. Harness measurements match the sim's predictions (editor line positions within 1.6px of the sim's grid_lines on the 24x30 face; preview straddle rule confirmed; Confirm refusal matches the sim's fit check; resize fit/no-fit behaviour matches).
- PROMPT-CHECK (William, 2026-11-07 11:45): G2 per-panel Grid mode — YES, fully implemented, simulated, built, suite-tested 163/163, GUI-harness-tested 24/24 (incl. corrected (i)), axis per William's 13:51 decision (Horizontal = horizontal lines). G3 per-panel symmetry — NO, not in this PR; defined + pre-simulated only, comes after G2.
- DRAFT PR: https://github.com/leeroyarin/aseprite/pull/36 — base Aseprite-2.0, branch fix/easymetric-per-panel-grid, head a404bec50f2c3bd69107c14c4bb80b8c9f7b5c66 (cmd + HANDOFF pushed; remote blobs verified byte-identical to local via git hash-object). William merges. Windows test still needed (his side): Grid button reachability, pop-up, preview grid, Confirm refusal, resize behaviour. Hub notice sent (see below).
- Build tree restored to exactly the as-found state (G1 cmd from backup, HANDOFF/four-req/sculpt-test as found), verified with `git status --short`.

## 2026-11-07 — G2 per-panel Grid mode, PHASE 1: implemented + simulated + documented (NOT built, NOT tested, NO PR yet)

- William, 2026-11-07 13:31: "Are g2 and 3 done" — no, only G1 was done. 13:32: "Yes, build G2 next". This is PHASE 1 ONLY (implement + simulate + document). Do NOT build, do NOT touch the shared Linux build tree (another agent owns it right now), do NOT push, do NOT create a PR yet. Worktree ~/workspace/panel-goals-g2, branch fix/easymetric-per-panel-grid, base 26608ccf7 (PR #33 merge). Sim: panel_goals_sim.py extended with a G2b section, 36/36 PASS (22 existing + 14 new). Diff so far: src/app/commands/cmd_easymetric.cpp +598/-14, this file only.
- What it is (William, 2026-11-07 11:45 + PANEL_GOALS.md G2): a "Grid" button in each panel header opens a pop-up for THAT panel only. Pop-up has grid on/off, Horizontal/Vertical axis toggle, number of grids (cells) for the chosen axis, space between grids (px gap) for the chosen axis, and a Confirm button. The grid draws in that panel's editor AND in the Preview, on the corresponding face. A grid set on one panel never affects any other panel. Grid is an OVERLAY, not document pixels: turning it off removes it without touching artwork, never in undo history. Model [DECISION, keep, flag again in the PR body]: count n = cells along axis, spacing s = px gap, cell = (faceSize - (n-1)*s)/n, lines at cell boundaries; if cell <= 0 the pop-up refuses Confirm and says why; 1 cell = no lines; zero spacing allowed; grid colour neutral light grey/white, 1px.
- Diff at phase 1: src/app/commands/cmd_easymetric.cpp +598/-14, this file only. After the phase-2 compile fix (nested decorator, see entry above): cmd +616/−14.
- Implementation decisions (mine, for William to correct — also recorded in the later PR body):
  - BOTH axes stored per panel (countH/spacingH, countV/spacingV) + on/off. The pop-up's H/V toggle switches which axis's values are being edited; the drawn grid uses both axes (horizontal lines from H settings, vertical lines from V settings).
  - Axis naming, DECIDED by William 2026-11-07 13:51 ("Swap it: Horizontal gives horizontal lines"): "Horizontal" = horizontal lines, spaced down the face height; "Vertical" = vertical lines, spaced across the face width. Swap applied 13:51 in the draw mapping (preview X/Y lines + editor decorator), the Confirm fit check, and the pop-up status label's face size; the pop-up's H/V toggle mapping is unchanged (Horizontal still edits countH/spacingH, now truthfully the horizontal-lines settings). Sim G2b updated to a 24x30 face so the mapping is pinned by different numbers per axis.
  - LIVE preview: changing values in the pop-up updates the grid in the editor + Preview immediately as an uncommitted draft; Confirm commits; closing without Confirm (X / Esc / Cancel) reverts to the previous values. The revert runs both from the window's Close handler and after the modal loop returns (idempotent), so every close path is covered.
  - State is in-memory only (like G1's panel splits — not persisted across launches). Closing the studio forgets the grids.
  - Header button: "Grid" is FIRST in priority order (index 0, rightmost, survives narrowing longest), before Link/SX/SY/FH/FV. It is a toggle-style PaneActionButton — blue while that panel's grid is on — but its Click only opens the pop-up (never toggles off by itself); the on-state is set programmatically on commit/revert. "Grid" is NOT abbreviated (the panel's own feature button). The later GUI harness must verify it is reachable at normal panel sizes.
  - Grid shows on the Diffuse map only in the Preview (Normal/Depth are ungridded data views). Baked Iso layers never contain grid lines (bake calls pass no grids).
  - Confirm fit check applies only while the grid is ON: with it off the numbers are inert and draw nothing, so an off grid with un-fitting numbers still confirms.
  - Count clamps to [1, 64], spacing to [0, 256] when the draft is read. A grid whose numbers stop fitting a resized face draws no lines on that axis until corrected; the settings are preserved.
  - New user-visible strings are hardcoded in cmd_easymetric.cpp ("Grid", "Grid on", "Horizontal", "Vertical", "Grids:", "Gap (px):", "Confirm", "Cancel", status texts), following the local Easymetric convention — NOT data/strings/en.ini, which AGENTS.md asks for. Flagged here so the PR reviewer can decide.
- How it is built (src/app/commands/cmd_easymetric.cpp only):
  - File-scope PanelGridSettings struct (on, countH, spacingH, countV, spacingV; defaults on=false, 4/2/4/2) + gridLinePositions(faceSize, count, spacing, outLines) -> false when count < 1, spacing < 0, or cell <= 0 (mirror of the sim's grid_lines) + gridPixelOnLine(u, line) (pixel centre within half a pixel of the line; mirror of the sim's on_line).
  - Editor side: EasymetricGridDecorator, a StandbyState::Decorator subclass (NOT a bare EditorDecorator — MovingPixelsState static_casts editor->decorator() to StandbyState::Decorator, so any other base would be an invalid cast the first time a Move runs in a panel). Its postRenderDecorator calls the base first (early-returns for panels, PR #29, so no handles are lost), then draws 1px semi-transparent white (255,255,255,180) lines at faceRect + int(line) using EditorPostRender::drawLine (editor/canvas coords; faceRect = sharedFaceRect, sprite coords = editor coords). getInvalidDecoratoredRegion calls the base only (grid is canvas-locked, redrawn on every paint; setting changes invalidate the editor explicitly). The view owns one decorator per face (m_gridDecorators) and the base idle states they need (m_panelBaseStates — the EasymetricWheelZoomState created in the constructor loop, kept alive because the editor's own state object is replaced on tool switches). pollAndRender re-installs a missing decorator, but only while the editor is idle (isPanelEditorIdle — never under a selection-box or other temporary state, which installs its own decorator). Destructor detaches each decorator from its editor (setDecorator(nullptr)) before deleting it; the state's own decorator object is never deleted by us.
  - Preview side: compute3DPreviewImages takes an optional grids pointer (default nullptr — bake and every pre-G2 caller unchanged). Line positions are computed ONCE per render into per-face arrays (never per pixel); in the pixel loop, after the renderStyle switch and before the faceMap assignment, a hit pixel whose (u, v) is on a grid line gets its Diffuse pixel overridden with flat light grey (240,240,240,255), unshaded so it stays visible. Because the ray already computed the hit face and (u, v), no screen->UV projection is needed — a face not visible from the current angle simply has no hit pixels. render3DModel forwards the pointer. pollAndRender builds the effective grids (draft-or-committed per face), mixes all five settings per face into the render hash (so a grid change re-renders), and passes them to render3DModel. The later addOutline pass may tint a grid pixel where two faces meet on screen — rare, harmless.
  - Pop-up: one reusable modal ui::Window (openWindowInForeground, the Grid Settings pattern), built lazily on first open, refilled per face. Rows: [Grid on checkbox + Axis: Horizontal/Vertical ComboBox], [Grids: Entry + Gap (px): Entry — plain ui::Entry, not ExprEntry; ExprEntry's Leave signal was considered and skipped because plain counts need no expression evaluation and the draft write clamps anyway], [live status Label — "Cell: 4.5px, 3 lines on this axis" or "Does not fit: 6 grids with 10px gaps need at least 56px on a 24px face"], [Confirm + Cancel]. Every Change writes the draft (axis switch writes the entries back for the axis being left first, tracked by m_gridPopupAxis), refreshes the status label, invalidates the face editor, and calls pollAndRender(true) — the same live pattern as the Fields handlers. Confirm re-reads the entries, validates against the CURRENT face size (it may have been resized via Fields while the pop-up was open), refuses with the reason in the status label when an axis does not fit, else commits, syncs the Grid button state, and closes via closeWindow(confirm button). Title is set per face ("Grid - Top") via Window::setText, which rebuilds the title label (Window::onSetText).
  - REAL BUG caught in review (fixed before any build): ComboBox::setSelectedItemIndex fires Change when the index actually changes, so refillGridPopup's setSelectedItemIndex(0) would run onGridAxisChanged with the previous pop-up's entry text still in the boxes and write it into the new face's draft (e.g. open Top, leave the combo on Vertical, open Front -> Front's Horizontal values get Top's Vertical numbers). Fix: m_gridRefillingPopup guard — refill sets it while setting the widgets, and both onGridAxisChanged and updateGridDraftFromPopup return early while it is set. Entry::setTextf does NOT fire Change (onSetText only recalcs char boxes), so the entries were never the risk.
- Grid off = zero behaviour change: all new code is guarded by grid-on / grids != nullptr; compute3DPreviewImages' default arg keeps bake identical; the decorator draws nothing when off; the hash mix of all-off defaults changes the hash value itself (a one-time constant) but not the rendered output.
- Sim (panel_goals_sim.py, G2b, 14 new checks, all PASS): both axes stored (H -> horizontal lines [6.0, 14.0, 22.0], V -> vertical [12.0] on a 24x30 face); live draft differs from committed while open; close without Confirm reverts; Confirm applies the draft; Confirm refuses numbers that do not fit with a reason naming the face size ("needs at least 56px on a 24px face"); preview half-integer line lights exactly one pixel, integer line straddles two, far pixels stay off, every line lights at least one pixel; editor line pixel int(line) is always one of the preview's pixels; grid off draws nothing; an axis that no longer fits a resized face draws nothing on that axis, settings kept; grid on with fitting numbers draws both axes. Total sim: 36/36 PASS.
- Review (2026-11-07, before building): full git diff re-read. No added line exceeds 100 cols; delimiter counts identical to baseline (parens -4 / brackets +4 skew is pre-existing, from comments/strings); only cmd_easymetric.cpp changed; verified API uses against the sources (EditorPostRender::drawLine + getEditor, StandbyState::Decorator ctor + early return for panels, MovingPixelsState static_cast, SelectBoxState decorator install/exit, ui::Window ctor + Close signal + remapWindow/centerWindow, ComboBox Change + get/setSelectedItemIndex, Widget textInt/setTextf, ui::guiscale, std::clamp/fabs already used in the file). One fix applied from the review — the refill guard above.
- NOT verified (no build in this phase): nothing compiled, no suites, no GUI run. The GUI harness (phase 2) must check: Grid button reachable on all six headers at normal panel sizes; per-panel independence (grid on Top only, Front clean); editor lines at the sim's positions; Preview lines match the editor's (same face pixels, straddle rule); live repaint while the pop-up is open; close-without-Confirm reverts both editor and Preview; Confirm refusal message; grid survives a panel resize that still fits and vanishes (axis only) when it stops fitting; grid off = no change in any suite; Move/selection-box still work in a panel with the decorator installed.
- What remains — DONE in phase 2 (see the entry above this one): Linux build, suites 163/163, GUI harness, post-build sim, draft PR, hub notice. William merges. G3 (per-panel symmetry) after G2.

## 2026-11-07 — G1 panel edge resizing (William 11:45 + 11:46; definitions + pre-build sim 22/22, built, post-build sim 11/11, GUI harness 10/10, suites 162/162; PR next, DRAFT for William to merge)

- William, 2026-11-07 11:45: the six-dot gripper beside each face title is dead space that does nothing; he planned it as a vertical-resize handle, it never worked, and he still cannot resize panels vertically or horizontally — fix it so panels resize right at their borders. Plus per-panel Grid mode (button per panel, pop-up with number of grids + space between grids, H/V values with a toggle, Confirm; visible in Preview and editors; per-panel only) and per-panel symmetry (H/V, same as the normal editor, but each editor independent). 11:46: simulate and test FIRST, define them as separate goals, make things clear BEFORE implementing.
- Definitions first: ~/workspace/goals/aseprite-easymetric-development/files/PANEL_GOALS.md — G1 (edge resize), G2 (grid), G3 (per-panel symmetry), each with what it is / is not / how it works / how it will be checked, and the [DECISION]s Muse made (80px minimum, grid = count cells + px gap, symmetry axis = face centre, applied by following the active panel). Pre-build sim panel_goals_sim.py: 22/22. Facts checked in merged head 26608ccf before defining: the six dots are ALREADY GONE in head (PR #31 replaced them with SX/SY/FH/FV/Link buttons) — William sees them only because his installed build b9cb6c7c8 predates PR #31; surface panels are fixed equal sizes (PR #26) and only gap 13 (Preview/Fields) is draggable; symmetry is document-wide (docPref.symmetry.mode, all headers sync); no grid feature exists.
- G1 implementation (worktree ~/workspace/panel-goals-g1, base 26608ccf; ONE file, src/app/commands/cmd_easymetric.cpp, +96/−57): (1) computePaneLayout now uses the stored splits — m_colWpx[0..2] for surface columns (Preview stays the remainder, so a window resize still changes only Preview; ordered clamps so each upper bound stays >= its lower bound) and m_rowHpx[c] for every column's row split (was only col 3); minimum 80*guiscale px everywhere (was 64*guiscale, in both computePaneLayout and the drag handler, so layout and drag agree). (2) splitterGapAt now hit-tests every border — vertical 1..3 between columns (full content height) and horizontal 10..13 between the rows of each column (13 = Preview/Fields as before); a linked column has no horizontal gap. (3) onPaint paints a separator bar on every draggable gap (vertical full-height + horizontal per column, active colour on hover/drag), so the bar sits exactly where the hit test is. The drag machinery (pair math, clamps, anyPanelEditorBusy guard, recenter on release) was already generic and needed no change.
- REAL BUG found by the harness, NOT a G1 regression — no splitter drag ever worked, gap 13 included: MouseMessage::position() is in DISPLAY (top-level window) coordinates, but splitterGapAt compared it directly to contentBounds(), which is in the widget's LOCAL coordinates. The widget's origin in the window is (80,46) logical, so every hit test was shifted by that much and a press on the visible bar missed. Proven by a temporary debug build: press on the visible Preview/Fields bar arrived as pos=(768,262), hit=0, busy=0, content=(0,24 798x391), boundsOrigin=(80,46); toClient gives (688,216), inside the bar [216,222). FIX: splitterGapAt converts with toClient() (the established pattern — color_shades.cpp:194 does the same), m_dragStart is stored local, and the drag deltas use toClient positions. The display is scaled 2x here (screen = window origin + logical*2), so the harness's screen-px drags halve to logical; the model accounts for that. Debug logging removed before the final build.
- Verification (build G1b, binary 327,141,440, Nov 7 06:27 UTC; build tree had to be re-fed after a VM restart wiped /tmp, incl. the sprite, and Xvfb :99 restarted): Lua suites 162/162 (23/23, 67/67, 54/54, 14/14, 4/4; four-requirements still exits 134 after 23/23 — known pre-existing exit-time crash). New GUI harness ~/workspace/next-build-harness/panel_resize_gui_test.py: ALL 10 PASS — R0 bars visible, R1 vertical drag +120 (bar1 619->739, bar2/bar3 unmoved), R2 horizontal drag -50 (593->543, col-1 split unmoved), R4 drag inside the Top panel draws (112 differing px) and does not move the border, R3 drag -600 clamps at 80px (bar1 -> 389, model 390), R3b cube still visible. Harness lessons: bars are found by scanning for the separator colour OR the active colour (a dragged bar paints highlighted under the resting mouse, so a sep-only scan misses it); the grip line splits a bar's colour run, so runs within 10px are merged; picks are anchored to the known bar position, not to mid-height (a toolbar separator at y=179 is a false positive); the red-face search must start right of the left sidebar. Post-build sim panel_g1_postbuild_sim.py (models the BUILT drag-handler math with the real logical geometry 798x391, origin (80,46), scale 2, and checks it against the harness's measured bar positions in g1_measured.json): 11/11.
- Next: Draft PR for G1 (branch fix/easymetric-panel-edge-resize from 26608ccf; files: cmd_easymetric.cpp + this HANDOFF entry). William merges. G2 (grid) and G3 (per-panel symmetry) are defined and simulated pre-build, NOT implemented yet — one goal at a time.

## 2026-11-07 — Next build: depth sculpts real mesh, Depth tool in a tool strip, whole-column pop-out, Fields wheel scroll (IN PROGRESS — build running, NO PR yet)

- William, 2026-11-07 03:29, on his build b9cb6c7c8 (PR #26 merged): (1) the depth map creates no depthness and no mesh — "I want 3D object to be modified not the textures"; (2) PR #26 "no changes in GitHub" — verified by ls-remote: the merge IS real, b9cb6c7c8 is an ancestor of head c378a589 and his own title bar proves his build contains it; the likely cause is the repo default branch is still `main` at 668f9ab27 while all Easymetric work lives on `Aseprite-2.0`, and his build is 4 merges behind head; (3) the Depth Brush must appear in the toolbar, "how many times should I say"; (4) Fields is congested and the wheel does not scroll it — he has to drag the scrollbar — and he asked for a pop-out button opposite the Preview label for the whole column. "Next time in the next build I shouldn't be seeing any of these complaints to be repeated."
- William, 2026-11-07 03:42: continue the work, debug then test then simulate then fix again, iterating until fixed, checking like a normal human (possible actions, cases, user experience). He is offline, so no GitHub approvals are available: **build locally on this machine, do NOT push, create the build here**. The PR + hub notice wait until he is back online.
- Fix 1, depth sculpting (src/app/commands/cmd_easymetric.cpp): the depth map now moves real voxels in buildSculptedVolume. New SixSurfaceData member depthAlpha (transparent = through-hole, kept separate from depthPixels because transparent used to read as gray 0 = black); new depthGray() helper; new depthSurfaceInterval() (lo/hi face grays via depthGray, returns false on a through-hole; lo/hi = base ∓/± lround((g−128)/128*D), D = dim/2, std::lround matching the sim's c_round). When a Surface_DEPTH layer exists, per-axis extension = max over both faces of lround((g−128)/128 * dim/2) for g>128; volume grows padded (clamped 8..64) with padX/Y/Z; pivots shift by the pad; all face-UV formulas now use box coords bx/by/bz with dim denominators (identical to the old vol formulas when pads are 0). Base per-pair logic UNCHANGED (kept the C++ OR + Base-hull rule; the sim's PROPOSED veto was NOT adopted). After each pair passes, the interval check runs: Y pair Top=lo/Down=hi, Z pair Back=lo/Front=hi, X pair Left=lo/Right=hi. Flat 128 ⇒ ext 0, intervals = full box ⇒ zero behaviour change. Dabs write opaque pixels, transparent (0) only for through-hole; Minus-past-black also clears the Base pixel. sampleDepthNorm/normals untouched (transparent still reads as black for shading). Renderer fix in compute3DPreviewImages (without it the sculpt would be invisible as growth): the raymarcher clipped rays to the Base box; now halfXr/halfYr/halfZr = half * vol/dim when sculpted, used for clip bounds, stepSize, and both voxel-mapping sites; face-UV mapping, pivOff, and fallback normal keep halfX/Y/Z. OBJ export fix in exportToWavefrontObj (same squeeze): dim/pad/span per axis, cellSize = 2*half/span, vertex coords and all six face UV blocks use (v−pad)/span; UVs clamped to [0,1] (a Plus bump's side faces would otherwise get out-of-range UVs = texture repeat instead of the face edge; a no-op when un-sculpted). Only two buildSculptedVolume callers exist (preview + OBJ export) and both are pad-aware.
- Fix 2, tool strip (same file): the Depth tool is out of Fields and in a studio tool strip across the top. New members m_toolStrip (ui::HBox), m_drawToolBtn / m_depthToolBtn (PaneActionButton toggles, Draw default on), m_depthToolOn; depthBrushOn() now returns it; new setToolMode(bool) (ends any depth stroke, sets button states, enables mode combo + brush slider only in Depth mode, re-states all six panel editors) and buildToolStrip() (Draw, Depth Sculpt, Plus/Minus combo, Brush slider), called in the constructor after the panes. The Fields sculptRow (Depth Brush checkbox + combo + slider) and its Click handler are deleted; Row 6 keeps only the depth-MAP controls (Generate Depth from Base, Use Face Depth Layer, Live Sync). Layout: new toolStripHeight() (24*guiscale) + contentBounds() (client bounds minus the strip); onResize sets the strip bounds and lays panes out in the content rect; onPaint, splitterGapAt, and both splitter-drag handlers all use contentBounds() so the Preview/Fields splitter hit area still matches the painted bar.
- Fix 3, whole-column pop-out + Fields wheel (same file): a "Pop out" PaneActionButton on the Preview header, opposite the label, pops out the WHOLE column — Preview + Fields together — into a floating window ("Easymetric Preview & Fields", 460x760 scaled, moveable/sizeable, VBox holding both widgets), and docks it back; closing the window docks automatically. The Fields button does the same thing (now labelled "Pop out Column" / "Dock Column"); the script action previewFloat calls the same popOutPreview/dockPreview, so its behaviour is now the whole column. Both panes get placeholder labels while floating. Fields wheel root cause, proven in src/ui: ui::View does NOT handle kMouseWheelMessage itself — widgets that want wheel scrolling must call View::scrollByMessage explicitly (ListBox, menus do); nothing in the chain ever did it for m_fieldsView, so the wheel died after propagating up (sliders inside Fields still eat the wheel themselves, as before). Fix: the MultiPaneView kMouseWheelMessage branch now calls ui::View::scrollByMessage(m_fieldsBox, msg) when the mouse is over the Fields viewport (same pattern handlePanelWheel already uses for surface panels).
- Tests, new file tests/easymetric_depth_sculpt_test.lua (4 tests, same harness style as the four-requirements suite): DS1 flat-128 depth layer bakes pixel-identical (lit count + diffuse checksum equal — guards "flat 128 changes nothing"; compares Iso_Diffuse only, because hasCustomDepthLayer changes the Iso_Depth relief coefficient); DS2 6 Plus dabs radius 3 Front centre (gray 192, +6 voxels) increases lit pixels at yaw 45; DS3 10 Minus dabs radius 3 (gray 18, −10 voxels) makes the Iso_Depth centre brighter (farther = brighter) by >5 while the head-on silhouette is unchanged; DS4 13 Minus dabs radius 1 (12th reaches black 0, 13th goes transparent + clears Base) decreases lit pixels at yaw 0 and the Base pixel at sheet (36,12) has alpha 0. Dab gray progressions hand-traced exactly against applyDepthDabToImages (round-per-dab, minus-past-black condition oldGray <= 0) and against the sim1 model (20/20 checks, D=10 case); the 24-cube D=12 numbers are the same arithmetic.
- Review (2026-11-07, before building): full git diff re-read — renderer halfXr mapping verified algebraically (world ±halfX maps exactly to voxel [pad, pad+dim)); Down/Back/Left mirrored UVs use box coords (identical to the old vol formulas when pads are 0, correct when padded); 64-voxel cap truncates a bump instead of crashing (documented sim1 behaviour); childrenBounds() is the widget's own bounds minus border (src/ui/widget.cpp:774), so the first onResize lays the strip out correctly; one fix applied from the review — OBJ UV clamping (above).
- Build env: the apt repair finished — /usr/include/X11/extensions/Xrandr.h, Xcursor.h, Xfixes.h, XInput2.h, Xinerama.h and GL/gl.h are all present; ninja 1.13.2 at ~/.local/bin/ninja; build tree ~/workspace/aseprite-linux-build intact (bin/aseprite from Nov 6 00:01). Build started 2026-11-07 ~03:54 NPT from the texture-layer-panel-bugs worktree (base e55f5ffd3, changed cmd_easymetric.cpp + new sculpt test copied in, to be restored clean afterwards), log /tmp/next-build.log. Suites + GUI harness still to run: 67/67 + 54/54 + 14/14 + 23/23 + 4 sculpt tests, then the Xvfb harness (bump/carve/hole visible in Preview, strip switching + depth painting, header pop-out + dock, Fields wheel scroll).
- NOT in this build: the double-black pinch (Front black + Back black on one column = zero thickness, sim's literal model) is still an open design question; rect/keyboard Base-vs-Texture answer still open; Windows MSVC build/test still needed (William's machine). PR HELD: no push while William is offline — open the Draft PR + hub notice when he is back.
- Diff so far (worktree ~/workspace/easymetric-next-build, uncommitted): src/app/commands/cmd_easymetric.cpp +416/−133, tests/easymetric_depth_sculpt_test.lua new.
- UPDATE 2026-11-07 ~04:14: VM restarted mid-build (was at 149/1313 steps) and wiped the apt repair again — headers, -dev packages and .so symlinks all gone; /tmp logs wiped too (build logs now live in ~/workspace/next-build-harness/, not /tmp). The restart also left the runtime's boot "os-intent replay" holding the apt lock (apt-get update, pid 793) — do not kill it; a retry waiter is running that waits for the lock, re-runs update + install, and re-creates any missing .so symlinks. cmake --build does NOT work here (CMakeCache records /usr/bin/ninja, which does not exist) — run ~/.local/bin/ninja directly. Build resumes from .ninja_log when the env is back.
- UPDATE 2026-11-07 ~04:35: repair DONE. The replay's apt-get update held the lock for ~25 min (20 waiter attempts all failed, exit 99), but it finished on its own; pid 793 gone. All needed .debs were already in /var/cache/apt/archives from the Nov 6 install, so `apt-get install -y --no-download` succeeded on the first try — libxrandr-dev, libxcursor-dev, libxfixes-dev, libxi-dev, libxinerama-dev, libgl1-mesa-dev, libglu1-mesa-dev all ii; headers Xrandr.h/Xcursor.h/gl.h present; all 6 .so symlinks present (4 were Nov 6 leftovers, 4 linked by the waiter incl. GLX/GLdispatch). Build RESUMED with ~/.local/bin/ninja -j4 aseprite, log ~/workspace/next-build-harness/build.log. Next: confirm binary mtime changed, then suites + GUI harness.
- UPDATE 2026-11-07 ~04:38: build FAILED at 10/283, exit 1 — real bug in the new code, found by the compiler, not the env: `m_previewWindow->setSize(...)` — ui::Window has NO setSize() method. The old PR #23 pop-out never sized the window directly; remapWindow() sizes it to fit its child. Fix: deleted the setSize line (replaced with a NOTE comment), re-copied cmd_easymetric.cpp into the build worktree, verified the other new API uses exist (View::scrollByMessage, viewportBounds, getView, Widget::setBounds all present in src/ui). Rebuild restarted (274 steps left, nohup, log build.log); a waiter will report when ninja exits. Lesson: do not invent ui::Window methods — size floating windows via remapWindow() and verify the resulting window size in the GUI harness.
- UPDATE 2026-11-07 ~06:10: BUILD SUCCEEDED — 274/274, new binary 327,121,672 bytes, Nov 6 23:09 UTC (was 327,038,344, Nov 6 00:01). The setSize fix compiled and linked. Then the VM restarted AGAIN (3rd wipe): headers, -dev packages and .so symlinks gone once more — AND this time /var/cache/apt/archives is EMPTY (0 .debs; last time 26 survived), so a future rebuild would need a full re-download, not --no-download. The suites do NOT need headers, so they are running now against the new binary (log ~/workspace/next-build-harness/suites.log): four-requirements, easymetric 67, adversarial 54, texture-layer-panel 14, sculpt 4. Next after suites: GUI harness (calibrate first), then restore texture-layer-panel-bugs clean and update this entry with verified results.
- UPDATE 2026-11-07 ~06:15: suites run 1: easymetric 67/67, adversarial 54/54, texture-layer-panel 14/14 — but four-requirements 14/23 and sculpt 2/4. BOTH are test bugs, NOT code bugs (verified by probes, logs in ~/workspace/next-build-harness/probe_sculpt*.lua):
  - Four-requirements 14/23: the build worktree had the STALE pre-PR-#32 test file (9 tests were updated by PR #32). The code fix TC 4.6 passes. Fix: copied the current (c378a589) test file in; re-running.
  - Sculpt DS2/DS3: the depth code is CORRECT. Probes prove: dabs write the right grays (Plus 194, Minus 18); Minus carve moves real voxels (voxel term +52 as predicted); whole-face Plus grows the volume 64->88px image and the side view lit 672->828; DS2's exact disc setup grows side-view lit 672->724. The tests measured the wrong things: DS2 used head-on lit pixels (a centre bump cannot change the silhouette — the outline is the face perimeter); DS3 used yaw 0, which looks at the BACK face (camera sits at -camDist*vd; yaw 180 is the Front view), and its baseline bake had no depth layer so the luma->gray relief swing (-15) ate the margin. Also Iso_Depth is range-normalized to the volume bounding size, so a uniform Plus growth rescales maxDepthRange and barely moves the head-on centre gray — the centre is the wrong metric for Plus.
  - Test fixes (in tests/easymetric_depth_sculpt_test.lua): DS2 now measures lit at yaw 90 (side view); DS3 now bakes at yaw 180 and generates the depth layer BEFORE the baseline bake (measured +19, threshold +5). DS1/DS4 unchanged. Suites re-running (log suites2.log).
- UPDATE 2026-11-07 ~06:22: suites run 2 — ALL GREEN, 162/162: four-requirements 23/23, easymetric 67/67, adversarial 54/54, texture-layer-panel 14/14, sculpt 4/4 (log suites2.log). Caveat: the four-requirements process exits 134 AFTER printing 23/23 ("double free or corruption (out)", Aborted) — the known pre-existing exit-time crash family (previously exit 139 segfault in static destruction), not a test failure. GUI harness calibration running now (shots in ~/workspace/next-build-harness/shots/).
- UPDATE 2026-11-07 ~06:30: GUI harness run 1: S1 PASS, S6 PASS (Fields wheel scrolls, diff 572), S2/S3/S4/S5 FAIL — two harness bugs + one REAL code bug:
  - Harness: S1's blue bbox was polluted by the face headers' blue Link buttons (x ran to 1364), so S2 clicked the brush slider and S4 clicked the header's bottom edge. Fixed by restricting the blue search to the strip row (0,140,700,205) and the green search to the top panel row.
  - REAL BUG (depth): after the S3 depth drag the Preview cube VANISHED (03b shows empty checkerboard; S3's big diff was the cube disappearing, not a bump). Root cause in paintDepthDab: when no Surface_DEPTH cel exists, it created a BLANK transparent depth image (comment claimed "from the generated depth map" — it wasn't). Transparent depth = through-hole everywhere, so buildSculptedVolume produced an empty volume. The headless depthDab never had this bug (it calls generateDepthFromBaseOnDoc first). FIX (in cmd_easymetric.cpp, copied to the build worktree): generate the depth map BEFORE opening the stroke Tx (it runs its own Tx, so it cannot nest inside), and the blank-image fallback is deleted. Harness also fixed: S2 accepts the hover-lightened ON blue (14,165,233), and new S3b requires saturated cube pixels in the Preview after the drag so a vanishing preview can never pass as a "change" again.
  - S4 pop-out still unexplained: the click (1722,216) lands on the Pop out button (pixel (92,108,122) there vs header bg (105,122,138)) yet no "Easymetric Preview & Fields" window appeared and Fields never showed its placeholder. Isolated probe written (probe_popout.py, clicks the measured centre 1740,222) — run it against the rebuilt binary.
  - Rebuild in progress: apt repair #3 running (update, then -dev install; cache was empty again). Rebuild = single TU + relink via ~/.local/bin/ninja once headers/symlinks are back.
- UPDATE 2026-11-07 ~07:25: rebuild #2 done (binary 327,117,416, Nov 7 01:10 UTC). Pop-out probe: the click DOES open the window — but it opened 260x70 (title bar + sliver) and the panes kept showing the cube/fields (stale paint). Two root causes, both proven in ui/ source: (1) neither child reports a useful preferred size (custom preview widget has no onSizeHint; fields View reports only its viewport), so remapWindow() shrinks the window to its title; (2) Widget::addChild/removeChild neither re-layout nor repaint the parent, so the panes never showed their placeholders. FIX: popOutPreview hints both children from their docked bounds (reset on dock) and calls layout() on both panes + invalidate(); dockPreview mirrors it. ALSO: the probe's "POPOUT OPEN: False" was a harness detection bug — Aseprite floating windows are parented under the main window, not the root, so a root-children scan misses them; harness/probe now walk the whole tree recursively (find_window / window_names_recursive) and compute screen coords via translate_coords.
- UPDATE 2026-11-07 ~07:27: rebuild #3 done (binary 327,120,520, Nov 7 01:21 UTC). Pop-out probe screenshot PROVES the fix: full-size floating "Easymetric Preview & Fields" window (cube + all Fields controls), panes show their placeholder text, header button says "Dock". Full harness run 3: S1/S2/S3/S3b/S6 PASS (S3 diff 6384, S3b 5775 saturated pixels — a real bump, cube intact), S4/S5 FAIL. Two causes, both found: (a) harness S4 clicked W-22 = (1770,216), which is RIGHT of the button — the probe-proven point is (1740,222); harness now clicks window-relative (1676,158). (b) REAL BUG: after the S3 depth drag all six face panels went flat grey (128,128,128). Probe 7 PROVED the cause: generateDepthFromBase flips the active layer Base -> Surface_DEPTH (api.newLayer selects it), and the panels follow the active sheet. FIX (in generateDepthFromBaseOnDoc): save ctx->activeSite().layer() before, restore it after tx.commit(). Rebuild #4 running; then re-run probe7 + full harness.
- UPDATE 2026-11-07 ~07:40: rebuild #4 DONE ([3/3], binary 327,131,776, Nov 7 01:49 UTC). Suites on build4: 162/162 AGAIN (23/23, 67/67, 54/54, 14/14, 4/4; four-requirements still exits 134 after 23/23 — same known exit-time crash). The active-layer fix broke nothing, including DS1 (headless generateDepthFromBase). Full GUI harness re-running on build4 now (fixed S4 click point) to verify S4/S5 + the grey-panels fix.
- UPDATE 2026-11-07 ~07:50: harness run 4 on build4: S1/S2/S3/S3b/S6 PASS again, S4/S5 FAIL — BUT the screenshots prove both are harness-detection failures, not code bugs, AND the grey-panels fix did NOT work:
  - Grey panels STILL grey in 03b (all six faces 128). Probe 7 on build4 proves the active-layer restore WORKS (active stays Surface_Base after generate) — so the panels do NOT follow the context's active layer. Root cause, re-derived: the panel editors show the DOCUMENT COMPOSITE, not just their own layer, and the depth layer is opaque grey 128 sitting ON TOP of Base in the layer stack, so it paints over the face colours. FIX (build5): generateDepthFromBaseOnDoc now creates the depth layer HIDDEN (setVisible(false) instead of true), and paintDepthDab hides a pre-existing visible depth layer before the stroke. The depth map is data, not paint — its feedback lives in the Preview's Depth view, and the sculpt pipeline reads the cel directly, so visibility changes nothing there. The active-layer restore is kept (separate, still-needed fix).
  - S4/S5: the 04 screenshot shows the floating window OPEN (cube + Fields, header "Dock") and the probe screenshot agrees — the clicks work. The X-tree walk can NEVER find it: a full tree dump shows only the main window + a 1x1 under the root — Aseprite's floating window is drawn INSIDE the main X window (no separate X window exists; its title bar is drawn by Aseprite, not a WM). The earlier "recursive walk fixed it" note was wrong. FIX: S4/S5 detection is now VISUAL — S4 counts pure-black (0,0,0) pixels in the Preview placeholder strip (x1500-1785, y245-268): measured 1020 popped vs 0 docked (docked dark pixels are slate (28,35,43), never pure black). S5 docks via the same header button (now "Dock") and checks the placeholder is gone AND the cube is back.
  - Build #5 compiling now (hide fix); then full harness + suites on build5.
- UPDATE 2026-11-07 ~09:20: build #5 DONE but the HIDE fix was WRONG and build #6 was needed:
  - Suites on build5: 161/162 — DS1 FAILED ("cannot modify pixels on a smart object layer" at the depth-image clear). Probe 9 PROVED the cause: a HIDDEN layer's pixels cannot be edited at all (the error text is misleading — the layer is not a smart object, isSmartObject=false), and it fails for ANY hidden layer (Base too). So hiding the depth layer breaks direct depth edits, not just the test.
  - FIX (build6): the depth layer stays VISIBLE and editable; it is restacked BELOW Base instead (api.restackLayerBefore(depth, root, base) in generateDepthFromBaseOnDoc, and in paintDepthDab for pre-existing on-top layers, inside the stroke Tx). Below Base it shows only where Base is transparent — and depth is clipped by Base, so it never covers a face colour. Also fixed an ordering bug in my first paintDepthDab edit (used `api` before it was declared).
  - Build #6 attempt 1 failed on a missing libXcursor.so — the VM had restarted AGAIN and wiped the apt repair (4th wipe). Apt repair #4 took ~12 min (cogentco mirror very slow this time), then build #6 DONE ([3/3], binary 327,133,568, Nov 7 03:51 UTC).
  - Suites on build6: **162/162** (23/23, 67/67, 54/54, 14/14, 4/4; four-requirements still exits 134 after 23/23). DS1 passes again.
  - GUI harness run 6 on build6: S1/S2/S3/S3b/S4/S6 PASS, S5 FAIL — the dock click missed: after pop-out the button reads "Dock" and is narrower (slate starts x1760, spans ~1755-1790), so the S4 point (1740,222) lands on header background. Harness S5 now clicks the measured Dock centre (1772,222). Re-run 7: **ALL 7 PASS** (S5: placeholder black 0, preview saturated 5638). Grey-panels fix VERIFIED: 03b face centres are Top (255,60,60), Front (60,220,80), Right (200,80,220) — coloured after the depth drag.
  - William back online 2026-11-07 ~09:18: "Merge it" — pushing + merging into Aseprite-2.0 now (branch fix/easymetric-next-build-depth-sculpt, PR #33).

<!-- Note: this entry sits at the end of the file because the G1 entry above was merged first (PR #34) and the tip entry below it (PR #35); both entries were kept during the PR #36 conflict resolution. -->

## 2026-11-07 — G2 per-panel Grid mode, PHASE 2: built + tested; merged as PR #36 (squash)

- Phase 1 state verified first: worktree ~/workspace/panel-goals-g2, branch fix/easymetric-per-panel-grid, base 26608ccf7; `git status --short` showed exactly the two files; sim re-run 36/36 before building. Build tree ~/workspace/texture-layer-panel-bugs was dirty as found (G1 cmd + HANDOFF + four-req test + untracked sculpt test, HEAD e55f5ffd3); its cmd file sha-verified against ~/workspace/next-build-harness/backup-buildtree-g1/cmd_easymetric.cpp.g1 before touching it. Apt repair survived the VM restart — headers + .so symlinks present, ninja 1.13.2 at ~/.local/bin/ninja, no repair needed. Build tree restored to exactly the as-found state at the end (see below).
- REAL COMPILE ERROR in the phase-1 code, found by the build (phase 1's "verified API uses" claim was wrong on this point): `StandbyState::Decorator` is PROTECTED inside StandbyState (src/app/ui/editor/standby_state.h:66), so the free-standing `EasymetricGridDecorator : public StandbyState::Decorator` cannot compile; also `EasymetricMultiPaneView` was used before declaration. The base choice was right (MovingPixelsState static_casts editor->decorator() to StandbyState::Decorator — a bare EditorDecorator would be an invalid cast the first time a Move runs in a panel). FIX (cmd_easymetric.cpp only): nested `EasymetricGridDecorator` inside `EasymetricWheelZoomState` (a StandbyState subclass; a nested class has its enclosing class's member access, so it may name the protected nested class) + forward declaration `class EasymetricMultiPaneView;` before the zoom state. References updated to `EasymetricWheelZoomState::EasymetricGridDecorator` (view ctor, member array, out-of-line definitions). No added line over 100 cols. Diff is now cmd **+616/−14** (was +606/−14 at phase-2 start, +598/−14 at phase 1), HANDOFF +26. G2 cmd sha256 after fix: `5c48e4a06df5e25480f29c360eac903941aa2f856ade8a30a9fe5e84c4f92b86`.
- BUILD: `[3/3]`, 0 errors, binary **327,309,240 bytes, Nov 7 09:41 UTC** (~/workspace/aseprite-linux-build/bin/aseprite), sha256 `79a723a0feb2e93a4652ed708c59b01be6c61ebe13fc76318f25d9d2bab740e7` — rebuilt twice from the same clean source, byte-identical both times. A temporary debug-logging build (327,322,752 bytes, [GRIDDBG] fprintf in the poll loop + postRender + standby_state.cpp onEnterState) was used only to diagnose the (i) question and was REMOVED: clean G2 cmd restored from /tmp/cmd_g2_clean.cpp (sha 5c48e4a0…), standby_state.cpp reverted via git checkout, rebuilt to the identical sha above.
- SUITES on the new binary (log ~/workspace/next-build-harness/suites-g2.log): easymetric_test **68/68**, adversarial stress **54/54**, four-requirements **23/23** (process exits 139 segfault AFTER 23/23 — the known pre-existing exit-time crash, not a failure), texture/layer/panel **14/14**, depth sculpt **4/4**. Total **163/163, 0 failures**. COUNT CORRECTION: the brief said 67/162, but easymetric_test.lua genuinely contains 68 `it(` cases (file identical at c378a589 and 26608ccf); the true total is 163. Re-run spot check on the restored clean binary: easymetric_test ALL E2E TESTS PASSED.
- GUI HARNESS (~/workspace/next-build-harness/panel_grid_gui_test.py, shots-g2/, results g2_measured.json, log g2-harness.log; sprite 72x60 → 24 wide x 30 high faces, distinct colours; measured geometry: Top (316,290,506,528), Front (718,290,908,528), Right (1120,290,1310,528), Down (316,687,506,925), Back (718,687,908,925), Left (1120,687,1310,925), scale ~7.92 px/face-px; pop-up "Grid - Top" ~(815,450)-(1135,625), bg (211,203,190); Grid button ~44px wide, rightmost in header; header band y=208 top row / ~615 bottom row): **22 PASS, 2 FAIL as run; both FAILs were harness-design artefacts, corrected by probes 1–10 (see (i) below) — final verdict 24/24 PASS.** (a) PASS — Grid button reachable on all six headers: Top (539,208), Front (941,208), Right (1343,208), Down (583,604), Back (985,604), Left (1387,604); pop-up opened + Cancel closed each. (b) PASS — grid on Top only, other five faces clean. (c) PASS — editor lines at sim positions, Top 4/2: h=[6.1,14.1,22.2] v=[4.1,11.1,17.2] (exp H [6,14,22], V [4.5,11,17.5], tol 1.6). (d) PASS — preview shows grid on Back grey=3544, grey_bbox=(1542,330,1619,463) inside cube (1542,322,1708,514), on the Back (left) half; committed Back grid visible in preview grey=3544. (e) PASS — live repaint editor Grids 4→2 h=[14.1]; live repaint preview Grids 4→2 grey 3544→2612. (f) PASS — Esc closes pop-up and reverts editor grid; Cancel reverts BOTH preview and editor (Back) grey=0, lines gone. (g) PASS — Confirm refuses numbers that do not fit (pop-up stays open), refused values not committed (Top back to 4/2 lines). (h1) PASS — resized face Top 20 wide still fits, lines move to new positions h=[6.1,14.1,22.2] v=[3.1,9.1,14.2] (exp v=[3.5,9,14.5]), Top bbox width 159 (was 191), Front 191. (h2-control) PASS — H gap 2 fits on 24x18 face h=[3.1,8.1,13.1] (exp [3,8,13]) v=[4.1,11.1,17.1], Top bbox height 215 (was 239). (h2) PASS — axis that stops fitting draws no lines, other axis stays h=[] v=[4.1,11.1,17.1]. (j) PASS — Horizontal draws HORIZONTAL lines, Vertical draws VERTICAL lines (same measurement, non-square 24x30 face). (d0) PASS — preview stable over 3s (diff=0, no auto-rotation). Grid off = no change anywhere.
- (i) CORRECTED — Move/selection-box in a panel with the decorator installed: the full harness recorded two FAILs, both test-design artefacts, superseded by probes 1–10 (record: ~/workspace/next-build-harness/shots-g2/g2_i_correction.json). (1) The marquee never forms inside a panel because the studio's face mask IS the selection — the whole face is the active selection, so a marquee drag starting inside it MOVES the selection (standard Aseprite behaviour; status bar showed "P: 6 6", the red face visibly shifted). The "m" key itself works (status bar "Rectangular Marquee Tool · M"). (2) After a Move drag the grid lines vanish while the floating move is active — BY DESIGN, not a bug: MovingPixelsState::onMouseUp only drops the image TEMPORARILY; the editor stays in MovingPixelsState until the move is dropped (Enter / click-away) or cancelled (Escape), and the poll deliberately does not reinstall the grid decorator under a temporary state (phase-1 rule). Proven by the debug build: 147 consecutive 33ms ticks with state=MovingPixelsState, idle=0, decIsGrid=0; after Escape, state=EasymetricWheelZoomState, idle=1, decIsGrid=1. Probe 10: after Enter, grid h=[6.1,14.1,22.2] v=[11.1,17.2] (v missing 4.1 only because the red block moved right, so that line falls over grey where the blend colour differs) and the move stayed committed (diff vs pre-move 2573). (3) The Move drag moving face pixels is PRE-EXISTING, NOT a G2 regression: PR #29's own move_test.py run on the G2 binary AND on a freshly built 26608ccf base binary (327,133,568 bytes, Nov 7 09:16 UTC — exactly the PR #33 build6 size) gives BYTE-IDENTICAL results in both setups: fresh session CHANGED (Surface_Base rgbsum 12347478 → 12033918, opaque 54756 → 53196, MASK empty); after a Draw stroke first CHANGED (12356233 → 12042673, same opaque delta, MASK empty). In a fresh mask-empty session the PR #29 guard never fires — it only covers the mask-set case. G2 changes nothing about Move. This is a pre-existing PR #29 gap, reported in the PR body, NOT fixed in this PR. No crash in any Move test; app alive throughout. Final (i) verdict: PASS.
- Harness notes for the next agent: the studio's shared ~/.config/aseprite2 session can restore a stray floating Preview window overlapping Fields/Left — close it by clicking its X at (1790,755) and verify via the saturated-colour block check (before 1776 samples, after 0); it is drawn INSIDE the main X window (no X window of its own). Header button detection: Grid is the rightmost WIDE (≥40px) off-colour (64,78,94) run — or ON-blue (2,132,199) once committed; the small dimension-link `[]` button (~36px) must not be picked. Fields W/H/D are sliders, NOT text entries — do not type into them (clicking sets the slider by position; Ctrl+A then selects the whole canvas); resized sprites were prepared headless via the scriptable linkDims action. Aseprite --script does NOT accept -- args (pass params via env vars). `press_key` has no ctrl argument — use the lib's `ctrl_key` helper. Always `python3 -u` for backgrounded probes.
- POST-BUILD SIM: panel_goals_sim.py re-run after the build: **36/36 PASS**. Harness measurements match the sim's predictions (editor line positions within 1.6px of the sim's grid_lines on the 24x30 face; preview straddle rule confirmed; Confirm refusal matches the sim's fit check; resize fit/no-fit behaviour matches).
- PROMPT-CHECK (William, 2026-11-07 11:45): G2 per-panel Grid mode — YES, fully implemented, simulated, built, suite-tested 163/163, GUI-harness-tested 24/24 (incl. corrected (i)), axis per William's 13:51 decision (Horizontal = horizontal lines). G3 per-panel symmetry — NO, not in this PR; defined + pre-simulated only, comes after G2.
- Merged as PR #36 (squash, head 1d5535eb; cmd + HANDOFF pushed; remote blobs verified byte-identical to local via git hash-object). Windows test still needed (his side): Grid button reachability, pop-up, preview grid, Confirm refusal, resize behaviour. Hub notice sent (see below).
- Build tree restored to exactly the as-found state (G1 cmd from backup, HANDOFF/four-req/sculpt-test as found), verified with `git status --short`.

## 2026-11-07 — G2 per-panel Grid mode, PHASE 1: implemented + simulated + documented (NOT built, NOT tested, NO PR yet)

- William, 2026-11-07 13:31: "Are g2 and 3 done" — no, only G1 was done. 13:32: "Yes, build G2 next". This is PHASE 1 ONLY (implement + simulate + document). Do NOT build, do NOT touch the shared Linux build tree (another agent owns it right now), do NOT push, do NOT create a PR yet. Worktree ~/workspace/panel-goals-g2, branch fix/easymetric-per-panel-grid, base 26608ccf7 (PR #33 merge). Sim: panel_goals_sim.py extended with a G2b section, 36/36 PASS (22 existing + 14 new). Diff so far: src/app/commands/cmd_easymetric.cpp +598/-14, this file only.
- What it is (William, 2026-11-07 11:45 + PANEL_GOALS.md G2): a "Grid" button in each panel header opens a pop-up for THAT panel only. Pop-up has grid on/off, Horizontal/Vertical axis toggle, number of grids (cells) for the chosen axis, space between grids (px gap) for the chosen axis, and a Confirm button. The grid draws in that panel's editor AND in the Preview, on the corresponding face. A grid set on one panel never affects any other panel. Grid is an OVERLAY, not document pixels: turning it off removes it without touching artwork, never in undo history. Model [DECISION, keep, flag again in the PR body]: count n = cells along axis, spacing s = px gap, cell = (faceSize - (n-1)*s)/n, lines at cell boundaries; if cell <= 0 the pop-up refuses Confirm and says why; 1 cell = no lines; zero spacing allowed; grid colour neutral light grey/white, 1px.
- Diff at phase 1: src/app/commands/cmd_easymetric.cpp +598/-14, this file only. After the phase-2 compile fix (nested decorator, see entry above): cmd +616/−14.
- Implementation decisions (mine, for William to correct — also recorded in the later PR body):
  - BOTH axes stored per panel (countH/spacingH, countV/spacingV) + on/off. The pop-up's H/V toggle switches which axis's values are being edited; the drawn grid uses both axes (horizontal lines from H settings, vertical lines from V settings).
  - Axis naming, DECIDED by William 2026-11-07 13:51 ("Swap it: Horizontal gives horizontal lines"): "Horizontal" = horizontal lines, spaced down the face height; "Vertical" = vertical lines, spaced across the face width. Swap applied 13:51 in the draw mapping (preview X/Y lines + editor decorator), the Confirm fit check, and the pop-up status label's face size; the pop-up's H/V toggle mapping is unchanged (Horizontal still edits countH/spacingH, now truthfully the horizontal-lines settings). Sim G2b updated to a 24x30 face so the mapping is pinned by different numbers per axis.
  - LIVE preview: changing values in the pop-up updates the grid in the editor + Preview immediately as an uncommitted draft; Confirm commits; closing without Confirm (X / Esc / Cancel) reverts to the previous values. The revert runs both from the window's Close handler and after the modal loop returns (idempotent), so every close path is covered.
  - State is in-memory only (like G1's panel splits — not persisted across launches). Closing the studio forgets the grids.
  - Header button: "Grid" is FIRST in priority order (index 0, rightmost, survives narrowing longest), before Link/SX/SY/FH/FV. It is a toggle-style PaneActionButton — blue while that panel's grid is on — but its Click only opens the pop-up (never toggles off by itself); the on-state is set programmatically on commit/revert. "Grid" is NOT abbreviated (the panel's own feature button). The later GUI harness must verify it is reachable at normal panel sizes.
  - Grid shows on the Diffuse map only in the Preview (Normal/Depth are ungridded data views). Baked Iso layers never contain grid lines (bake calls pass no grids).
  - Confirm fit check applies only while the grid is ON: with it off the numbers are inert and draw nothing, so an off grid with un-fitting numbers still confirms.
  - Count clamps to [1, 64], spacing to [0, 256] when the draft is read. A grid whose numbers stop fitting a resized face draws no lines on that axis until corrected; the settings are preserved.
  - New user-visible strings are hardcoded in cmd_easymetric.cpp ("Grid", "Grid on", "Horizontal", "Vertical", "Grids:", "Gap (px):", "Confirm", "Cancel", status texts), following the local Easymetric convention — NOT data/strings/en.ini, which AGENTS.md asks for. Flagged here so the PR reviewer can decide.
- How it is built (src/app/commands/cmd_easymetric.cpp only):
  - File-scope PanelGridSettings struct (on, countH, spacingH, countV, spacingV; defaults on=false, 4/2/4/2) + gridLinePositions(faceSize, count, spacing, outLines) -> false when count < 1, spacing < 0, or cell <= 0 (mirror of the sim's grid_lines) + gridPixelOnLine(u, line) (pixel centre within half a pixel of the line; mirror of the sim's on_line).
  - Editor side: EasymetricGridDecorator, a StandbyState::Decorator subclass (NOT a bare EditorDecorator — MovingPixelsState static_casts editor->decorator() to StandbyState::Decorator, so any other base would be an invalid cast the first time a Move runs in a panel). Its postRenderDecorator calls the base first (early-returns for panels, PR #29, so no handles are lost), then draws 1px semi-transparent white (255,255,255,180) lines at faceRect + int(line) using EditorPostRender::drawLine (editor/canvas coords; faceRect = sharedFaceRect, sprite coords = editor coords). getInvalidDecoratoredRegion calls the base only (grid is canvas-locked, redrawn on every paint; setting changes invalidate the editor explicitly). The view owns one decorator per face (m_gridDecorators) and the base idle states they need (m_panelBaseStates — the EasymetricWheelZoomState created in the constructor loop, kept alive because the editor's own state object is replaced on tool switches). pollAndRender re-installs a missing decorator, but only while the editor is idle (isPanelEditorIdle — never under a selection-box or other temporary state, which installs its own decorator). Destructor detaches each decorator from its editor (setDecorator(nullptr)) before deleting it; the state's own decorator object is never deleted by us.
  - Preview side: compute3DPreviewImages takes an optional grids pointer (default nullptr — bake and every pre-G2 caller unchanged). Line positions are computed ONCE per render into per-face arrays (never per pixel); in the pixel loop, after the renderStyle switch and before the faceMap assignment, a hit pixel whose (u, v) is on a grid line gets its Diffuse pixel overridden with flat light grey (240,240,240,255), unshaded so it stays visible. Because the ray already computed the hit face and (u, v), no screen->UV projection is needed — a face not visible from the current angle simply has no hit pixels. render3DModel forwards the pointer. pollAndRender builds the effective grids (draft-or-committed per face), mixes all five settings per face into the render hash (so a grid change re-renders), and passes them to render3DModel. The later addOutline pass may tint a grid pixel where two faces meet on screen — rare, harmless.
  - Pop-up: one reusable modal ui::Window (openWindowInForeground, the Grid Settings pattern), built lazily on first open, refilled per face. Rows: [Grid on checkbox + Axis: Horizontal/Vertical ComboBox], [Grids: Entry + Gap (px): Entry — plain ui::Entry, not ExprEntry; ExprEntry's Leave signal was considered and skipped because plain counts need no expression evaluation and the draft write clamps anyway], [live status Label — "Cell: 4.5px, 3 lines on this axis" or "Does not fit: 6 grids with 10px gaps need at least 56px on a 24px face"], [Confirm + Cancel]. Every Change writes the draft (axis switch writes the entries back for the axis being left first, tracked by m_gridPopupAxis), refreshes the status label, invalidates the face editor, and calls pollAndRender(true) — the same live pattern as the Fields handlers. Confirm re-reads the entries, validates against the CURRENT face size (it may have been resized via Fields while the pop-up was open), refuses with the reason in the status label when an axis does not fit, else commits, syncs the Grid button state, and closes via closeWindow(confirm button). Title is set per face ("Grid - Top") via Window::setText, which rebuilds the title label (Window::onSetText).
  - REAL BUG caught in review (fixed before any build): ComboBox::setSelectedItemIndex fires Change when the index actually changes, so refillGridPopup's setSelectedItemIndex(0) would run onGridAxisChanged with the previous pop-up's entry text still in the boxes and write it into the new face's draft (e.g. open Top, leave the combo on Vertical, open Front -> Front's Horizontal values get Top's Vertical numbers). Fix: m_gridRefillingPopup guard — refill sets it while setting the widgets, and both onGridAxisChanged and updateGridDraftFromPopup return early while it is set. Entry::setTextf does NOT fire Change (onSetText only recalcs char boxes), so the entries were never the risk.
- Grid off = zero behaviour change: all new code is guarded by grid-on / grids != nullptr; compute3DPreviewImages' default arg keeps bake identical; the decorator draws nothing when off; the hash mix of all-off defaults changes the hash value itself (a one-time constant) but not the rendered output.
- Sim (panel_goals_sim.py, G2b, 14 new checks, all PASS): both axes stored (H -> horizontal lines [6.0, 14.0, 22.0], V -> vertical [12.0] on a 24x30 face); live draft differs from committed while open; close without Confirm reverts; Confirm applies the draft; Confirm refuses numbers that do not fit with a reason naming the face size ("needs at least 56px on a 24px face"); preview half-integer line lights exactly one pixel, integer line straddles two, far pixels stay off, every line lights at least one pixel; editor line pixel int(line) is always one of the preview's pixels; grid off draws nothing; an axis that no longer fits a resized face draws nothing on that axis, settings kept; grid on with fitting numbers draws both axes. Total sim: 36/36 PASS.
- Review (2026-11-07, before building): full git diff re-read. No added line exceeds 100 cols; delimiter counts identical to baseline (parens -4 / brackets +4 skew is pre-existing, from comments/strings); only cmd_easymetric.cpp changed; verified API uses against the sources (EditorPostRender::drawLine + getEditor, StandbyState::Decorator ctor + early return for panels, MovingPixelsState static_cast, SelectBoxState decorator install/exit, ui::Window ctor + Close signal + remapWindow/centerWindow, ComboBox Change + get/setSelectedItemIndex, Widget textInt/setTextf, ui::guiscale, std::clamp/fabs already used in the file). One fix applied from the review — the refill guard above.
- NOT verified (no build in this phase): nothing compiled, no suites, no GUI run. The GUI harness (phase 2) must check: Grid button reachable on all six headers at normal panel sizes; per-panel independence (grid on Top only, Front clean); editor lines at the sim's positions; Preview lines match the editor's (same face pixels, straddle rule); live repaint while the pop-up is open; close-without-Confirm reverts both editor and Preview; Confirm refusal message; grid survives a panel resize that still fits and vanishes (axis only) when it stops fitting; grid off = no change in any suite; Move/selection-box still work in a panel with the decorator installed.
- What remains — DONE in phase 2 (see the entry above this one): Linux build, suites 163/163, GUI harness, post-build sim, draft PR, hub notice; merged as PR #36 (squash). G3 (per-panel symmetry) after G2.

## 2026-11-06 — Four-requirements back to 23/23: TC 4.6 code fix + 9 outdated tests updated (Draft PR)

- William, 2026-11-06: "Try using simulation" / "Simulate all one by one", then "Do both one by one" — fix the one genuine code failure (TC 4.6) and update the 9 outdated tests, in that order.
- Simulation first (harness + logs in workspace goals/aseprite-easymetric-development/files/simulations-2026-11-06/sim3-four-req/): a Python model of the old vs new setup behaviour reproduced the recorded result exactly — OLD 23/23, NEW 13/23, same 10 failures, zero mismatches. Verdict per test: 9 fix-the-test (they assert the old 2-layer setup, canvas expansion, and pre-filled box that 54114e3d6 deliberately removed), 1 fix-the-code (TC 4.6).
- Fix 1, code (src/app/commands/cmd_easymetric.cpp, +18/-1, rebuildSharedSheets only): the slice loop only updated slices that already existed, so linkDims on a document with only "surface_front" left the other five faces sliceless (#slices = 1, not 6). It now creates a missing face slice with the same AddSlice pattern setupSharedSurfaceLayers already uses (face name, face colour, UV rect key). The studio needs all six face slices to exist; sharedFaceSizes falls back to sprite/3, sprite/2 without them.
- Fix 2, tests (tests/easymetric_four_requirements_test.lua): TC 1.2 fills the Base sheet white on a 72x48 sprite (divides into 24x24 faces, the same volume the old starter-filled sprite produced) before baking, instead of relying on the removed pre-filled box. TC 2.3-2.8 build the shared Base + Texture sheets explicitly first (new makeTwoLayerSheets helper: rename layers[1] to Surface_Base, newLayer Surface_Texture with a cel), then run the action under test — setup no longer creates a Texture sheet from a blank sprite, so the setup step moved into the tests; the assertions (smart-object conversion, group conversion, alpha blend, base fallback, sheets + slices) are unchanged. TC 2.5 additionally asserts 6 slices; TC 2.8 now asserts the canvas stays 24x24 with 8x12 face slices instead of expanding to 72x48. TC 4.2/4.3 expectations updated to the divided starting size: unchanged faces 8x12 (not 24x24), canvas 48x60 (not 80x72) and 80x52 (not 112x64); the resized face itself and the face-independence property are unchanged.
- Verified on Linux (final binary): build exit 0 (only the pre-existing unused-variable `bw` warning); four-requirements 14/23 after fix 1 alone (only TC 4.6 newly passing, the other 9 still failing as expected), then 23/23 after fix 2; regression 67/67, adversarial 54/54, texture/layer/panel 14/14 — no regressions. Four-requirements process exit is 139, the known pre-existing exit-time segfault from PR #14 (in-suite 23/23 pass, zero Easymetric frames in it). Linux build used worktree base e55f5ffd3 with the two changed files copied in and restored clean afterwards, so the Windows MSVC build is still needed. Simulation predictions matched both real runs exactly (14/23, then 23/23).
- NOT in this PR: Depth as a separate tool, depth geometry. Windows test still needed: run tests/run_easymetric_tests.ps1 on the MSVC build.

## 2026-11-05 — Panel action buttons replace the six-dot gripper (PR #30, rebased onto #29)

- William, 2026-11-05: the six-dot gripper in each panel header is dead space; replace it with action buttons — symmetry toggle for X and Y, mirror horizontal and vertical, and a Link button tying the panel to animation playback (linked panels follow the playing animation; touching Link to unlink removes that dependency).
- The dots were decorative only (PaneHeader::onPaint drew 3x2 dots centred in the header). They are gone from every header, including Preview and Fields (which get no buttons, title only).
- New, one file (src/app/commands/cmd_easymetric.cpp, +402/-44): a PaneActionButton class (same blue-when-on / slate-when-off family as LinkToggleButton) and five buttons per face header, right-aligned in priority order Link, SX, SY, FH, FV; lower-priority ones hide when the header is too narrow. Labels are abbreviated (SX = Symmetry X, SY = Symmetry Y, FH = Flip Horizontal, FV = Flip Vertical) so all five fit alongside the title tab and, on top faces, the dimension-link button — full "Sym X"/"Sym Y" labels did not fit (Flip V hid on every face, Flip H hid on top faces). The Fields panel still shows the full "Sym X"/"Sym Y" names.
- Sym X / Sym Y: toggles set the same document symmetry bits as the Fields checkboxes, via one shared applySymmetryState (the Fields checkbox lambda now calls it too). All six headers' buttons and both Fields checkboxes show the same state. The studio now also opens showing the document's actual symmetry mode (syncSymmetryButtons) instead of always showing symmetry off.
- Flip H / Flip V: mirror one face's pixels within its UV rect, on the CURRENT frame, on every shared layer that has a cel on that frame (Base, Texture, Depth), in one transaction = one undo (app::cmd::FlipImage). Slice bounds unchanged; preview refreshes via the poll. With the current single-layer head this flips Surface_Base; if Texture/Depth layers exist they flip too.
- Animation Link: per-panel state (m_animLinked, default true; m_animPinnedFrame). EasymetricMultiPaneView implements EditorObserver, registered on all six pane editors (unregistered in the destructor). onAfterFrameChanged: if the changed editor IS the active editor, its frame is user intent — an unlinked active panel adopts it as its new pinned frame, and every LINKED panel follows it via setFrame (no-op when equal, so no loop). If the changed editor is NOT the active editor and is unlinked and not the playback editor, it is restored to its pinned frame — this also catches DocView::setActivePaneEditor, which forces the clicked panel to the old active frame BEFORE making it active, so the restore is flicker-free. Unlinking pins the panel at its current frame; re-linking syncs it immediately to the active editor's frame. Stated limitation: an unlinked panel that IS itself the playback editor still advances during playback (PlayState drives the editor captured at Play start; pinning it would need an upstream timeline/playback change, out of scope). The dimension-link button (linked column dimensions) is untouched and is a different link — do not confuse the two.
- Verified on Linux (final binary): build exit 0; suites 67/67 + 54/54 + 14/14; four-requirements 13/23 — the same 10 failures as the merged head alone (54114e3d6 single-layer change), no new failure. GUI harness (Xvfb, real GUI, 2-frame sprite): all 7 checks pass — Sym X buttons blue on all six headers and a pencil dot mirrors across the face centre; Sym Y buttons blue on all six headers; Flip H moves the Top marker top-left to top-right (400px); Flip V moves the Front marker top-left to bottom-left (400px); Link off on unlink, unlinked Top stays on frame 1 (brown) while linked Front follows to frame 2 (green), re-linking Top syncs it to frame 2 (red).
- NOT in this PR: Depth as a separate tool, depth geometry. Windows test still needed: all five buttons visible on every face header at your window size, Sym X/Y toggle and mirror as you draw, Flip H/V on a face with content, Link unlink/re-link while playing an animation.

## 2026-11-05 — One common draw-only fix for all panel resize/move paths (Draft PR)

- William, 2026-11-05: "Common fix that panel sizing issue and canvas issue. I am tired of mentioning you time after time." Fair — PR #22 (splitter cursor), PR #26 (splitters), PR #27/#28 (slice cursor) each fixed one symptom. This PR audits ALL remaining resize/move paths inside a panel editor and closes them under one rule, in one file: an Easymetric surface panel is DRAW-ONLY. Sizing lives in Fields and the one Preview/Fields splitter; nothing the mouse does inside a panel may resize or move anything.
- Layout half was already fixed (PR #26: splitterGapAt returns 13 only for Preview/Fields, surface columns fixed equal). Slice half was PR #28 (calcHit returns None for panels). What remained, all inherited from StandbyState by the panel editors:
  - Symmetry handles: Decorator::getSymmetryHandles runs first in onMouseDown; handles sit at the ends of the symmetry axis lines, i.e. at face edges. Dragging one moved the document symmetry axis from a canvas edge.
  - Selection transform handles: Decorator draws scale/rotate/skew handles at selection corners/edges when a selection tool is active and a mask is visible; grabbing one started MovingPixelsState with a scale handle.
  - Move tool: the PR #14 Bug 1 redirect (move selected pixels instead of the whole sheet) fired on EVERY Move drag, because with no mask isInsideSelection() is true for the whole cel — and the studio sets the document mask to the active face's UV rect, so the drag moved the whole face's pixels, spilling 20 columns into the neighbour face (harness-proven: 3120 px changed, left strip transparent, brown spilled into Front).
- Fix, one file only (src/app/ui/editor/standby_state.cpp, +100/-5): one helper isEasymetricPanelEditor (clipSpriteBounds non-empty, only panels set it) + isStudioFaceMask (mask bounds == clip bounds means the studio's face mask, not a user selection). Guarded: onMouseDown symmetry-handle block skipped for panels; onMouseDown cel branch — Bug 1 redirect only for a real visible user sub-selection (mask strictly inside the face rect), otherwise swallow; transform-handle block skipped for panels; onSetCursor cel branch — Move cursor only with a real sub-selection, else arrow; Decorator::onSetCursor / postRenderDecorator / getInvalidDecoratoredRegion return early for panels (handles not drawn — a handle you can't grab is a lie; the symmetry axis line itself, drawn elsewhere, stays). EasymetricDepthState inherits it all. Main editor untouched. Moving selected pixels inside a face still works; moving a selection's edges/pixels (normal drawing work) is unchanged.
- Verified on Linux (final binary): build exit 0; suites 67/67 + 54/54 + 14/14; four-requirements 13/23 — the same 10 failures as the merged head alone (54114e3d6 single-layer change), no new failure. GUI harness (Xvfb, real GUI, PNG-diff ground truth): Move drag with no selection = 0 differing pixels (was 3120); marquee shows zero transform-handle pixels at corners and a corner drag changes 0 pixels; edge drag draws a stroke and leaves the Top slice 117x78. NOT verified: symmetry-handle drag in the GUI — symmetry was OFF in the harness session and the Fields Sym X checkbox sits behind the floating Preview window (known harness limit; the guard is the same !isEasymetricPanelEditor pattern as the proven transform-handle guard). Preview/Fields splitter: observed moving in the harness (564 -> 626 -> 564 across drags) but synthetic drag direction mapping was inconsistent (drag starts at the gap edge land inconsistently); PR #26's own harness proved it, and this PR does not touch that code.
- NOT in this PR: panel action buttons (separate PR, next); Depth as a separate tool; depth geometry.
- Windows test still needed: no resize cursor at any face edge/corner, no symmetry/transform handles in panels, Move tool with no selection does nothing in a panel, a real sub-selection still moves with Move, Preview/Fields drag works at your window size.

## 2026-11-05 — Canvas-edge resize cursor in surface panels (PR #27, superseded by clean PR #28)

- William, 2026-11-05, build b9cb6c7c8 (PR #26 merged): the resize cursor STILL appears at the edge of the canvas, e.g. the vertical double-arrow at the bottom edge of the Top face. PR #26 removed the pane splitters, but this cursor was never a splitter — it is the slice-border resize cursor. Every Easymetric face IS a document slice (bounds = face UV rect), and panel editors inherit StandbyState, whose onSetCursor/onMouseDown hit-test slice borders via Editor::calcHit (within 4*guiscale of a border) and show a resize cursor / start MovingSliceState there.
- Proof in the Linux harness (old code): a drag starting at the Top face bottom edge shrank the Top slice from 117x78 to 117x58 in the saved file, and drew nothing. With this fix the same drag leaves the slice at 117x78 and draws a white pencil stroke instead (30/30 pixels on the stroke line).
- Fix, one place: Editor::calcHit returns None when clipSpriteBounds is non-empty. clipSpriteBounds is only set by Easymetric panels, so the main editor is unchanged, slice borders are still drawn, only their hit-test is off. Sizing lives in Fields only, never from a canvas edge.
- Verified on Linux: build exit 0, suites 67/67 + 54/54 + 14/14 + 23/23 on its original base. Note: the merged head also contains 54114e3d6, whose single-layer change breaks 10/23 four-requirements tests on its own (13/23, same failures with and without this PR) — that is a separate issue from 54114e3d6, not from this PR.
- NOT in this PR: Depth as a separate tool, depth geometry.

## 2026-11-05 — Fix crash on state change cursor check + preserve single layer in Easymetric
- Fix Access Violation crash: in `src/app/ui/editor/moving_pixels_state.cpp:453` `MovingPixelsState::onSetCursor()`, added null check for `m_pixelsMovement` before calling `isDragging()`. When leaving state on frame/layer change or command execution, `removePixelsMovement()` resets `m_pixelsMovement` before `notifyGeneralUpdate()` triggers cursor updates while state is still `MovingPixelsState`. Also added null guard in `getCurrentKeyAction()`.
- Fix Easymetric single-layer preservation: in `src/app/commands/cmd_easymetric.cpp`, `setupSharedSurfaceLayers` previously required BOTH `existing.baseLayer && existing.textureLayer`. If user deleted extra/depth layers, it re-ran migration, recreating `Surface_Texture` and `Surface_DEPTH` and overwriting cel 0 of `Surface_Base`. Updated to `existing.baseLayer || existing.textureLayer` and added fallback in `findSharedLayers` to support a single base layer (`Surface_Base`, `Base`, or sole image layer) without adding unneeded layers or replacing existing frames/cels.
- Verified: clean build, all 68 Easymetric E2E tests passing, installed new executable to `%LOCALAPPDATA%\Programs\Aseprite 2.0\aseprite.exe`.

## 2026-11-04 — Remove surface splitters, keep only Preview/Fields splitter (PR, draft)
- William, 2026-11-04: resize cursor kept appearing over surface panels (including at canvas edges and slightly left of a bar), a drag could entangle drawing, and the horizontal/vertical splitters never lined up with where the bar looked to be. Sizing already lives in Fields (W/H/D, Size sliders), so surface splitters are removed entirely: no resize cursor, no drag, no painted bars for vertical boundaries 1-3 or horizontal boundaries 0-2. Surface columns are fixed equal widths, surface rows fixed equal heights.
- Only remaining splitter is Preview/Fields (column 3, horizontal, hit area exactly the painted bar, centre grip). It is not a surface panel, so it cannot entangle a drawing stroke. Linux harness drag test: dragging that bar up shrank Preview and grew Fields, so Fields vertical resizing does work through that bar (previous per-column row splits meant dragging a surface column's bar did NOT move Fields, which is why Fields seemed not to resize).
- Verified on Linux: build exit 0, suites 67/67 + 54/54 + 14/14 + 23/23, harness screenshots show no surface splitter bars and a working Preview/Fields drag. Windows test still needed: no resize cursor over any surface panel while drawing, Fields drag works at your window size.

## 2026-11-04 — Easymetric panel neighbour bleed + preview black background (PR #24, superseded by clean PR #25)
- Panel neighbour strips: in `src/app/ui/editor/editor.cpp` the Easymetric pane clip cover was enlarged by `5*guiscale` beyond the face rect, leaving a band of the shared 3x2 sheet visible around every face. That band is the neighbouring face's pixels (Top's right band is Front, Front's left band is Top, etc.) — exactly William's 2026-11-04 screenshot, where every solid-coloured face had a neighbour-coloured strip on its edges. Fix: cover starts exactly at the face rect edge. `clipSpriteBounds` is only set by Easymetric panels, so no other editor is affected.
- Preview black background: the Preview BG colour/alpha fill is drawn under the preview surface, but the scaled `drawSurface` path draws the image opaque in practice (Linux harness screenshot reproduced it: black rectangle, checkerboard only outside the image bounds, even though image background pixels are alpha 0). So setting BG to #000000 / alpha 0 still showed black. Fix, preview only: `render3DModel` now composites the BG into the preview image itself — background pixels (diff, norm and dept all 0, i.e. no ray hit) get the chosen BG colour blended over a checkerboard, or the checkerboard itself when alpha is 0, never black. Changing the BG picker/alpha now forces a re-render. Baked Iso layers keep the original RGB images unchanged.
- Verified on Linux: build exit 0, suites 67/67 + 54/54 + 14/14 + 23/23, plus a GUI harness screenshot where the preview background is checkerboard, not black, with the model visible against it. Windows test still needed: neighbour strips gone at your face sizes, BG picker + alpha 0/mid/255 in both embedded and floating preview.

# Aseprite 2.0 — HANDOFF (live status)

**Read first if you are a new agent.** Update the checkboxes + Log before you stop working.
Design = [PLAN.md](PLAN.md). Contract = [PROTOCOL.md](PROTOCOL.md). Version storage = [VERSIONING.md](VERSIONING.md).

<!-- Note: this entry sits here (before Environment facts) because the G1 entry at the top, the G2 entry mid-file and the tip entry at the end were all merged first (PRs #34/#36/#35); all entries were kept during the PR #37 conflict resolution. -->

## 2026-11-07 — G3 per-panel symmetry, PHASE 1: implemented + simulated + documented (NOT built, NOT tested, NO PR yet)

- William, 2026-11-07 17:39: "start with G3 as well and continue working on it." This is G3 end-to-end (implement + simulate + build + test + draft PR). Worktree ~/workspace/panel-goals-g3, branch fix/easymetric-per-panel-symmetry, base 26608ccf7 (PR #33 merge). Sim: panel_goals_sim.py extended with a G3b section, 54/54 PASS (36 existing + 18 new). Diff so far: src/app/commands/cmd_easymetric.cpp +161/-56, this file only.
- What it is (William, 2026-11-07 11:45 + PANEL_GOALS.md G3): SX/SY buttons already exist per panel header, but today they toggle the DOCUMENT's symmetry, so all six panels follow. New behaviour: each panel keeps its OWN SX/SY; a stroke in a panel mirrors only according to that panel's settings, around that FACE's own centre — not the sprite-centre document axis. The mirroring itself is the normal editor's symmetry (same math, same meaning: SX mirrors left-right, SY top-bottom).
- Design [DECISION, keep, flag again in the PR body]: FOLLOW THE ACTIVE PANEL. When a panel activates, the studio applies that panel's SX/SY + its face-centre axis to the document symmetry (the tool loop snapshots doc prefs at stroke start, tool_loop_impl.cpp:280-284, so that is all a stroke needs). Switching panels re-applies. Stroke interception was considered and REJECTED as too invasive — not used anywhere in this implementation.
- Implementation decisions (mine, for William to correct — also recorded in the later PR body):
  - Per-panel state: bool m_symXFace[6] / m_symYFace[6] + m_symFacesInit; seeded from the document mode on first use (initPanelSymmetry), so the studio opens consistent with the document. In-memory only (like G1 splits, G2 grids) — closing the studio forgets the per-panel states.
  - Entry save / exit restore: initPanelSymmetry also saves the document symmetry (mode + x/y axes) on entry; restoreDocSymmetry() puts it back when focus leaves all panels AND in the destructor, so the studio never leaks a face-centre axis into the main editor (a face-centre axis would be wrong there). restoreDocSymmetry does NOT invalidate panel editors (no panel is active when it runs; the main editor repaints on its own; also keeps the destructor path free of editor calls).
  - Header buttons: Click now captures the face and calls toggleSymmetryAxis(face, isX) — flips ONLY that panel's stored bit, shows it on that button, and applies to the document only if that panel is the active one. A toggle on a non-active panel is stored and applied when that panel activates (at most one 33ms poll later).
  - Fields checkboxes act on the ACTIVE panel (or Top if none active yet): Click reads its own new state into that panel's stored bit, updates that panel's header button, and applies. They always show the active panel's state. The "Centre" button now re-applies the active panel's face-centre axis (it used to re-centre on the sprite centre).
  - Activation hook: pollAndRender's m_lastActiveFace block — on a face change (idle editor only, same guard as the mask), applyPanelSymmetry(face); on leaving all panels, restoreDocSymmetry(). A rect-change check each poll re-applies when the active face's rect moves (Fields W/H/D edit, sprite resize), tracked by m_lastSymFaceRect, which applyPanelSymmetry updates.
  - The axis is always set, even with mode NONE, so it is correct the moment an axis is turned on. Face centre = sharedFaceRect(spr, face) centre in sprite coords (double arithmetic: x + w*0.5), matching the tool loop's double axes.
  - Old applySymmetryState is deleted (its only callers were the header toggle and the Fields lambda, both reworked). The old HANDOFF line 56 describing doc-wide symmetry is superseded by this entry.
- Sim (panel_goals_sim.py, G3b, 18 new checks, all PASS): entry inherits doc state / doc untouched; toggle before activation stores only; activate applies state + face centre; stroke mirrors around the Top centre; toggle on a non-active panel leaves the doc alone; activate moves the axis to the new face centre; off panel gives mode NONE with the axis still the face centre; turning off leaves pixels untouched; non-square 24x30 face SX (4,6)->(20,6) / SY (4,6)->(4,24) around (12,15), mirrored points stay in the face, axis differs from the document axis (36,30)->(68,6); both-on 4-way; leaving all panels / exit restores the entry-saved doc symmetry; re-activation re-applies; Fields acts on the active panel only. Total sim: 54/54 PASS.
- Review (2026-11-07, before building): full git diff re-read. No added line exceeds 100 cols; delimiter counts in added lines balanced (parens 91/91, brackets 38/38, braces 12/12); only cmd_easymetric.cpp changed; verified API uses against the sources (tools::Symmetry ctor takes doubles; docPref.symmetry.mode/xAxis/yAxis; gfx::Rect operator!= used elsewhere, moving_cel_state.cpp:448; isPanelEditorIdle; PaneActionButton setOn; CheckBox setSelected does not fire Click, as before). Symmetry off = zero behaviour change by construction (mode NONE + axis set = what the tool loop already does with no symmetry; restore returns the exact entry values).
- NOT verified (no build in this phase): nothing compiled, no suites, no GUI run. The GUI harness (phase 2) must check: SX/SY per-panel independence; panel-switch applies that panel's settings; the mirror axis is the FACE centre (asymmetric mark, face-centre vs document-centre positions); turning off stops mirroring on that panel only; live stroke mirroring; state survives panel switches; reopen does not crash and does not need to preserve state; symmetry off everywhere = no suite change.
- What remains (phase 2): Linux build in the shared tree, suites 163/163, GUI harness (above), post-build sim, draft PR, hub notice; merged as PR #37 (squash). The pre-existing PR #29 Move gap (reported in PR #36) is OUT OF SCOPE for G3 — separate follow-up, not bundled here.
- PHASE 2 (2026-11-07, built + tested, PR below): build, suites, GUI harness, post-build sim all DONE.
  - Build: apt repair needed again (VM wiped the headers; cache empty, `apt-get update` fetched 70.6 MB in 30s, install exit 0, all unversioned .so symlinks already present). SHA check passed before touching the build tree (tree cmd = G1 file 70703830…, matches the backup). Tree restored clean, ONLY the G3 cmd copied in (SHA ed1f5e8c…). `~/.local/bin/ninja -j4 aseprite`: **[3/3], exit 0, binary 327,141,648 bytes, Nov 7 12:04 UTC**; only warning is the pre-existing unused `bw` in onPaint (line 4907). **Build tree restored to exactly the as-found state afterwards** (all four SHAs match ~/workspace/next-build-harness/backup-buildtree-g1/; `git status`: `M HANDOFF, M cmd, M four-req test,?? sculpt test`).
  - Suites (from the G3 worktree root, log ~/workspace/next-build-harness/suites-g3.log): **163/163** — easymetric_test 68/68, adversarial 54/54, four-requirements 23/23, texture/layer/panel 14/14, depth sculpt 4/4. Four-requirements exits 139 AFTER printing 23/23 — the known pre-existing exit-time crash, not a failure. (The Xvfb:99 server was dead when the probe first ran — an earlier `pgrep -f` match was a false positive on the caller's own command line; restarted detached with setsid, pid 13943.)
  - GUI harness (new file ~/workspace/next-build-harness/panel_symmetry_gui_test.py, shots in shots-g3/, measurements in g3_measured.json, log g3-harness.log): **15/15 PASS**. Test sprite /tmp/grid-test.aseprite regenerated (72x60, 24x30 faces; Top red, Front green, Right purple, Down orange, Back blue, Left yellow). Results, all as pre/post DELTAs (see measurement note below):
    - (g) symmetry off: dab delta 189 in Top (5,6); X-mirror (19,6) 0, Right (19,6) 0, Down (5,23) 0.
    - (a) Top SX on: dab 188, X-mirror (19,10) 128, Right (19,10) 0; Front SX off: dab 188, no mirror (19,10) 0. Top SX button blue, Front SX still off.
    - (b) Top active (SX on): dab 188, X-mirror 128, Y-band (y 14.8-15.8) 0, Right 0. Front active (SY on): dab delta 255, Y-mirror band (y 14.8-15.8) delta **96**, X-mirror (19,14) delta 0, Back band 0. Front SY blue, Top SX still blue.
    - (d) Top SX off: dab 188, X-mirror 0, Y-band 0; Front SY still mirrors: dab 188, Y-band (y 10.8-11.8) delta **80**. Top SX off, Front SY still blue.
    - (e) live stroke: mirror delta **64 already mid-drag**, 128 after release; dab 189.
    - (f) close + reopen (Alt+F7 twice): process alive, studio back, all six faces measurable. Button states after reopen (informational, persistence NOT required): Top SX on, Front SX on, both SY off — see observation below.
    - Both-on probe (probe_both.py, extra): Top SX+SY on gives **4-way** — dab 188, X-mirror 128, Y-band 96, XY-mirror (19,19) 128; Right (19,10) 0, Down band 0. PASS.
  - Measurement note (harness, not code): the first harness run had 13/14 + a crash — one real finding and one harness bug, both understood:
    - The core editor draws a symmetry GUIDE line from the doc prefs (vertical at the X axis, horizontal at the Y axis), and that line counts as "drawn" pixels. Fixed by bracketing every draw with a PRE screenshot (after activation, guide already visible) and asserting on the pre/post DELTA — the static guide cancels.
    - Aseprite's mirror math has a −1 brush term (tools/symmetry.cpp, FLIPPED_Y: y = 2*axis − pt.y − 1 for a 1px brush), so a drag at face-y 14 around a face-centre axis y=15 mirrors to **y=15, not the naive y=16**; a y=18 drag mirrors to y=11. The sim's G3b SY position (4,6)->(4,24) used the naive position; the measured position for a (4,6) drag is (4,23). The FACE-CENTRE axis is confirmed either way (the mirror lands in the same face, at the face-centre mirror row; the old document-axis mirror would have landed in Back, which stays clean). The Y-mirror is therefore measured with a rectangular band (y 14.8-15.8 / 10.8-11.8) instead of a disc, because the mirror row touches the dab row at y=14.5.
    - The (b) Front "failure" in run 1 was the harness, not the code: the (19,14) disc counted 43 guide pixels and the (5,16) disc was centred on the wrong row. A diagnostic probe (probe_b.py) proved the doc WAS SY before the drag (guide visible pre-drag, +2s) and the second stroke in the same panel mirrored — the mirror was at y=15 all along, confirmed by a pixel diff (mirror dab at y 15.0:64 + 15.5:32).
  - Observations (not failures, flag for William / follow-up):
    - After close + reopen, both Top and Front show SX on (SY off). Likely the Alt+F7 close does not destroy the view, so the destructor's restoreDocSymmetry does not run; the reopen then seeds every panel from the current doc mode, which was HORIZONTAL (left over from the (e) step). The close/reopen itself does not crash and the studio comes back — that is all the spec requires (no persistence required). If the close is meant to restore the entry symmetry, that is a separate small fix.
    - A drag stroke is TWO undo steps: one Ctrl+Z removed only the tail half of a drag (189 -> 64 drawn pixels). Tool-loop behaviour, not G3 code; noted, not fixed here.
    - A hovered header button shows the hover colour (14,165,233), not the on colour — the harness moves the cursor away before reading button states.
  - Post-build sim: panel_goals_sim.py re-run, **54/54 PASS** (36 G1/G2 + 18 G3b). Harness measurements agree with the sim except the 1px mirror-position note above (sim naive y=16, measured y=15 — same face-centre axis, Aseprite's −1 brush term).
  - Prompt-check (PUSH_FLOW): G3 per-panel symmetry — YES, implemented + simulated before and after + built + suites 163/163 + GUI harness 15/15 + both-on probe. G1/G2 are NOT in this PR. The PR #29 Move gap is NOT bundled (out of scope). Merged as PR #37 (squash); Windows test still needed (panel SX/SY toggles, switching panels, face-centre mirror positions, close/reopen).
  - PR: **Merged as PR #37 (squash, head c71feba3)** — https://github.com/leeroyarin/aseprite/pull/37, branch `fix/easymetric-per-panel-symmetry`, base `Aseprite-2.0` (cmd + HANDOFF, remote blobs verified byte-identical to local).

## Environment facts
- Repo: `c:\Users\leero\Source\Repos\aseprite2` (Windows, PowerShell). Upstream HEAD at fork: `14fe117e8`.
- Build dir `build/` already configured: Ninja, `RelWithDebInfo`, MSVC, `LAF_BACKEND=skia`, `ENABLE_SCRIPTING=ON`, `ENABLE_WEBSOCKET=ON`, `ENABLE_UPDATER=ON`. Output `build/bin/aseprite.exe`.
- PixelLab extension (user-owned, v0.4.130):
  - zip: `C:\Users\leero\Downloads\PixelLab.aseprite-extension`
  - installed in stock Aseprite: `%APPDATA%\Aseprite\extensions\pixellab` (entry `plugin-menu.lua`, `init(plugin)` at ~line 1716 registers `plugin:newCommand`s; package.json contributes ~60 scripts + keys).
- User also has PixelLab **MCP** configured in Antigravity (`C:\Users\leero\.gemini\antigravity-ide\mcp\pixellab`) — useful for headless generation + `import_image`.
- Git status at start: `third_party/libwebp` modified, `third_party/fmt` untracked-content — pre-existing, not ours, leave alone.

## Build & Run
```powershell
# Automated MSVC environment loader + build:
powershell -File tools\aseprite2-build.ps1

# Install to system (%LOCALAPPDATA%\Programs\Aseprite 2.0 + shortcuts + PATH + file associations):
powershell -File tools\install-aseprite2.ps1

# Launch Aseprite 2.0 + MCP bridge together:
.\start-aseprite2.cmd
# Or PowerShell:
powershell -File tools\start-aseprite2.ps1
```

## Agent Hub cloud review gate
- [x] Part 1 source, D1 migrations and isolated verification implemented on codex/agent-hub-v2-step1.
- [x] Continued into Part 2 after the user's complete-it instruction.
- [x] Part 2 source and isolated verification: projects/channels, registry/supervisor/tasks, docs, labels, search and portal.
- [x] Arin approved Part 2 coverage/permissions and requested continuation with usage/final-handoff support.
- [x] Part 3 rule book and approved usage/handoff extension: 89 Worker + 14 Python tests, typecheck/dry-run.
- [x] Arin approved Part 3 and the 15% usage warning / 10-minute freshness defaults.
- [x] Part 4 enrollment/logger/private challenges: 109 Worker + 32 Python tests, typecheck/artifact/dry-run.
- [x] Arin authorized Parts 5 and 6 together; enforcement/recovery and versioned onboarding implemented.
- [x] 113 Worker + 33 Python tests pass; source remains record_only.
- [x] Arin approved production deployment; Worker and seven additive D1 migrations deployed on 2026-11-05.
- [x] Arin rejected payment setup; approved GitHub provider deployed with owner ID 298677609 (arin-avinto).
- [x] Arin entered encrypted OAuth secret; actual arin-avinto login, portal assets/data and SSE verified live.
- [ ] Real-agent WebSocket and scheduled Cron execution acceptance remain pending; no merge.

## Status
- [x] **Phase 0** docs (AGENTS.md, docs/aseprite2/*) — fully completed and current
- [x] **Phase 1** branding — completed and verified
  - [x] `src/ver/CMakeLists.txt` version 2.0 (`2.0-dev+<commit>`)
  - [x] `src/ver/info.c` PACKAGE "Aseprite 2.0"
  - [x] `src/main/win/resources_win32.rc` ProductName / FileDescription
  - [x] `src/app/resource_finder.cpp` user dir Aseprite2 (`%APPDATA%\Aseprite2`)
  - [x] builds + `--version` verified
- [x] **Phase 2** versioning C++ — completed and compiled
  - [x] `src/app/versions/version_store.{h,cpp}`: save/list/restore/open/delete
  - [x] `src/app/commands/cmd_version.cpp`: SaveVersion, VersionHistory, RestoreVersion, OpenVersion, DeleteVersion
  - [x] `data/strings/en.ini` & `data/gui.xml` menus + Ctrl+Alt+S shortcut
- [x] **Phase 3** Lua bridge — completed and verified
  - [x] `src/app/script/security.cpp` whitelists aseprite2-bridge
  - [x] `data/extensions/aseprite2-bridge/` bundled extension with PROTOCOL.md v1
  - [x] Help > AI Bridge settings dialog
- [x] **Phase 4** Node MCP server — completed and built
  - [x] `tools/aseprite2-mcp/src/bridge.ts` WebSocket server on 127.0.0.1:8765
  - [x] `tools/aseprite2-mcp/src/index.ts` 25+ MCP tools exposed
  - [x] `tools/aseprite2-mcp/scripts/smoke.mjs` test passed (handshake, token, call correlation)
  - [x] `tools/aseprite2-mcp/README.md` full setup docs
- [x] **Phase 5** PixelLab auto-install + MCP — completed and verified
  - [x] C++ auto-import in `Extensions::autoImportPixelLab()` (checks stock install & downloads)
  - [x] Verified auto-imported into `%APPDATA%\Aseprite2\extensions\pixellab`
  - [x] `pixellab_status` and `pixellab_run` MCP tools
- [x] **Phase 6** Workflow Boosters — completed, built, and installed
  - [x] C++ Visual Diff (`VersionStore::computeVisualDiff` + `VersionDiffWidget` in `File > Version History...`) & `version_diff` MCP tool
  - [x] Native 1x + 4x Contact Preview Sheet Exporter (`export_preview_sheet` MCP tool + `File > Export > Export Preview Sheet (1x + 4x)...`)
  - [x] Rarity Ramp Swapper (`recolor_ramp`), Auto-Outline (`auto_outline`), Batch Shapes (`draw_shapes`), Centered Canvas Expand (`canvas_expand_centered`)
  - [x] Animation Tag & Game Engine Sprite Sheet Exporter (`tag_manage`, `export_spritesheet`)
  - [x] Easymetric 4-Surface Isometric Projection & 2.5D Surface Normal/Depth Generator (`easymetric_project`, `easymetric_template`, `surface_normals_depth` + interactive GUI dialogs under `Edit > FX` and `Edit > Easymetric & 2.5D Maps`)
  - [x] Stage-2 Post-Approval Publisher script (`Working Files/Guidelines/scripts/publish-approved-asset.ps1`)
- [x] **Verification** end-to-end
  - [x] Clean compilation: `aseprite.exe` exits 0 with `Aseprite 2.0 2.0-dev+14fe117e8`
  - [x] PixelLab auto-detected and imported
  - [x] Bridge WebSocket smoke test clean

- [x] **Phase 7** Easymetric Model Studio — GLB preview, lighting, motion keys, clips,
  and sprite baking implemented. Linux build and native tests passed. Windows verification pending.
- [x] **Six Surface Studio shades** — optional 2–8 shade Diffuse lighting in preview and
  baked output; smooth default. Studio preference persists across sessions.
- [x] **Model Studio GLB import and in-place clips** — share repeated decoded images,
  bound decoded texture memory, and provide independent Hold X/Y/Z Position controls.

- [~] **Phase 8** Smart Object Live Preview & Multi-Cel Move/Edit — M1–M4 implemented and independently audited on Linux (`36/36` C++, `31/31` Lua, `31/31` UI, `47/47` E2E). Windows MSVC verification remains pending (see top section).

## Open questions for user (defaults applied meanwhile)
1. Port 8765 OK? (default yes)
2. `lua.exec` default OFF? (default OFF)
3. Restore = replace after auto-backup? (default yes)

## Gotchas / notes
- `get_app_version()` is parsed by `app.version` (Lua) and `ase_format.cpp` (checks "1.1"); keep version semver-like (`2.0`, `2.0-dev`).
- `ver/CMakeLists.txt` git logic previously forced `1.x-` prefix; replaced so builds report `2.0-dev`.
- Lua `WebSocket` is client-only → MCP server must be WS server.
- Aseprite script security prompts on io/WebSocket for untrusted scripts → Phase 3 whitelists bundled bridge in `src/app/script/security.cpp`.
- `build/bin/data/extensions/aseprite2-bridge` mirrored from `data/extensions/aseprite2-bridge` so dev runs immediately find it.

## Log (newest first)
- 2026-12-07 — Codex (GPT-6): Fixed the GLB import failure on Arin's
  `base_basic_pbr.glb`. Eleven base-color texture references shared one 2048² PNG,
  but the importer decoded it eleven times and exceeded the 128 MiB budget.
  Textures now share decoded image data by source image; if distinct images exceed
  the budget, preview copies are reduced in resolution and Import Report warns.
  Original embedded GLB bytes stay unchanged. Added separate Hold X/Y/Z Position
  controls for imported animation clips, anchored to the trimmed clip start and
  applied to preview and bake. Settings persist in the sprite and config.
  Windows MSVC build passed. The exact GLB imported and rendered without texture
  reduction in a temporary UI test; eight UI checks passed, including separate
  controls, persistence, and an 18-frame locked clip bake with nonempty moving
  pixels. Standalone native core checks passed 16 assertions,
  including independent axes, trimmed start, and three distinct 4096² textures
  reduced to fit the budget. Existing 9 Lua suites passed 198 assertions,
  3 goldens passed, and panel UI passed 22/22. Updated only the installed EXE
  and English strings after backing up their previous copies; the installed
  binary passed the same exact-GLB UI check. The user source GLB was not changed.
  The shared checkout has unrelated uncommitted work; do not stage it with this
  change.

- 2026-12-02 — Codex: Pulled `Aseprite-2.0` at `4e88f53cf` and completed the Linux
  M4 Phase 2 audit. Fixed source-cache lifetime, persisted the cleared-cel marker across
  metadata replacements, and kept background reloads locked and out of active edit sessions.
  Verified the regressions before and after the fix and re-ran the Linux matrix above.
  Windows MSVC verification remains pending.

- 2026-12-01 — Antigravity / Teamwork Agents (Gemini + Claude Sonnet 4.6): Implemented and pushed **Smart Object Live Preview & Multi-Cel Move/Edit** on `Aseprite-2.0` (42 modified code/tool files + 15 added C++/Lua/Python test & editor state files; see top handoff section for full architecture, file map, invariants, and exact commands):
  - **Milestone M1 (`F1–F4`, PASSED)**: Real-time mid-drag live preview for Smart Object Move/Rotate/Scale handles via `MovingSmartObjectState` (`5ms` throttled preview, fast `parallelogram` drag + `50ms` `rotsprite` refine, live handles, `Esc`/cancel cleanup, onionskin guard).
  - **Milestone M2 (`F5–F6`, PASSED)**: Unified multi-cel canvas Move (`MovingCelState` across normal, Smart Object, tilemap, `LayerGroup`, and mixed selections), `Render::addPreviewImage` multi-layer preview vector, and multi-cel Smart Object Rotate/Scale handles (`app.range` when visible & enabled).
  - **Milestone M3 (`F7–F9`, PASSED)**: Multi-SO `LayerPropertiesWindow` transforms/states/reset, multi-frame & whole-sprite `RotateCommand`/`FlipCommand` scaled-SO bounds parity, and multi-cel `Fill`/`Stroke`/`MoveMask`/`Timeline::onCut`/`ToolLoopImpl` paint commit replay in single `Tx`.
  - **Milestone M4 Phase 1 (`F11`, PASSED 5/5)**: Verified `47/47` Tiers 1–4 E2E (`tests/run_smart_multicel_e2e.py --verbose`) and `--filter` cross-suite behavior.
  - **Milestone M4 Phase 2 (Tier 5 Hardening — Fixes & Tests Verified, Final Review/Audit + Windows Pending)**: Landed Round 1 + Iteration 2 hardening (`had_cels` persistence & `reloadSource` cel non-resurrection, mixed locked/hidden/Reference `activeLayer` mask/selection fallback, missing-source translation CoW, near-zero angle snap, mid-drag wheel guard, viewport handle clipping, `LayerPropertiesWindow` live range & layer-removal lifecycle). Re-verified on Linux x64 (`GCC/Ninja/Skia` after rebasing onto `67b50ca`): `cmake --build` clean (`exit 0`), `35/35` C++ unit tests across 5 targets, `31/31` headless Lua across 3 suites, `31/31` Xvfb Python UI across 5 suites, `47/47` Tiers 1–4 E2E, `TABS=0 OVER100=0`, submodules clean. Continuing agents should run final independent review/audit + Windows MSVC build/tests (`tools\aseprite2-build.ps1`).

- 2026-11-29 — Codex (GPT-6): Added the existing Model Studio style 2–8 shade
  lighting control to Easymetric Six Surface Studio. The Shades checkbox and
  count field affect the lit Diffuse preview and `Iso_Diffuse` render; smooth
  lighting remains the default. The studio stores this as an app preference,
  shared across sprites, and leaves Normal and Depth output unchanged. Added
  `previewStats` shade override for headless checks. Windows MSVC build passed;
  `tests/run_all.py --no-ui` passed 9 Lua suites (198 assertions) and 3 goldens;
  focused Six Surface UI test passed 7/7, including a baked two-shade layer.
  Full UI suite, installed app, and remote branch were not changed.

- 2026-11-28 — Codex (GPT-6): Pulled `origin/Aseprite-2.0` feature commit
  `8ae95f236` (Model Studio pixel-art shading and silhouette outline) into the
  main Windows checkout. Local handoff commit `0e1fc79e2` had diverged; resolved
  the sole `HANDOFF.md` conflict in an isolated worktree, retaining both entries,
  then fast-forwarded this checkout to merge `9d6bd0161`. Recovery branch:
  `codex/backup-aseprite2-before-shading-pull-20261128`. Preserved all local
  untracked assets, the Wrangler cache, `third_party/fmt` data, and prior stash.
  Windows MSVC app build passed; isolated `aseprite.exe --version` reports
  `Aseprite 2.0 2.0-dev`. `tests/run_all.py --no-ui` passed 8 Lua suites
  (193 assertions) and 3 goldens. Native Model Studio tests and GUI workflow
  were not rerun on Windows; Linux 19/19 and GUI evidence are in the incoming
  feature entry below. Installed app and remote branch were not changed.

- 2026-11-27 — Codex (GPT-6): Fetched and fast-forwarded `Aseprite-2.0` from
  `0e479a376` to `3c61cebee` (PR #39). The two incoming commits add only
  `.agents/environment.json` for Linux setup; no merge conflicts occurred.
  Preserved the local Wrangler cache, scratch images, `third_party/fmt` untracked
  Gradle data, and the existing recovery stash. No installer or build ran.

- 2026-11-27 — Antigravity (Gemini 2.5 Pro): Implemented pixel-art **Shading** and **Outline** workflow in Easymetric Model Studio (`src/app/easymetric/model.{h,cpp}`, `model_project.{h,cpp}`, `model_studio.cpp`, `model_tests.cpp`, `data/strings/en.ini`):
  - **Shading (`Shades`)**: Added `Settings::shadesEnabled` (default `false` / smooth) and `Settings::shades` (`2..8`, default `3` when enabled) in Lighting tab (`Shades` checkbox + count entry + Apply). Quantizes illumination luminance across the scene's deterministic `[ambient, peak]` range into `N` perceptual steps while preserving light tint, `KHR_materials_unlit`, and each material's base color and texture.
  - **Outline**: Added `Settings::outlineEnabled` (default `false`), `outlineWidth` (`1..8`, default `1`), `outlineColor` (`RGBA`, default `#000000` via `ColorButton`), and `outlineSeparateLayer` (`Combine with Model Render` vs `Put Outline on New Layer`) in the Output section. `Model::renderLayers` generates a circular 2D outline strictly from the model's visible silhouette (`hit.mesh >= 0`) per frame — unaffected by background, other layers, or ground shadows — while live preview displays the composited outline regardless of output layer mode.
  - **Bake & Undo**: Shared `commitBakedOutput` helper creates `Model Outline` directly above `Model Render` inside one `Tx` for **Render Pose** and **Bake Sequence**, making render + outline a single undoable operation.
  - **Persistence & Compatibility**: Persisted all six fields in project JSON (`encodeSettings`/`decodeSettings`) and `.json` config presets (`encodeConfig`/`applyConfig`), keeping legacy saved sprites defaulting to smooth lighting and outline off.
  - **Verified (Linux x64 build, GCC/Ninja/Skia; Windows MSVC build not run on this Linux VM)**:
    - `model_tests`: 19/19 PASS (`ShadesQuantizeLightingAndPreserveTexturedMaterials`, `OutlineFollowsModelSilhouetteNotGroundShadow`, `OutlineAndShadingFollowAnimationFrames`, `SeparateOutlineLayerBakeAndSingleStepUndo`, `ShadingAndOutlinePersistAcrossSaveReopenAndConfig`, plus 14 existing tests).
    - Headless Lua regressions under `xvfb-run -a`: `easymetric_test.lua` 68/68 PASS, `easymetric_symmetric_fallback_test.lua` 2/2 PASS, `tests/smart_object/test_tag_states.lua` 19/19 PASS.
    - GUI E2E via `uitest.py` under `xvfb-run -a`: toggled `Shades`, `Outline`, `Put Outline on New Layer`, `Add to Active Sprite`, `Render Pose` (`Layer 1,Model Render,Model Outline`), verified persisted `scene` JSON, and verified single-step `Undo` (`-> Layer 1`).
- 2026-11-26 — Antigravity: Added reusable Model Studio JSON configuration files (`Save Config...`, `Load Config...`, `Copy Config`, `Paste Config`) in `src/app/easymetric/model_project.{h,cpp}`, `model_studio.cpp`, `data/strings/en.ini`:
  - Pretty-printed `.json` config format (`encodeConfig` / `applyConfig`) with independent `model` (orientation, heading, `modelScale`, `basePivot`), `camera`, `lighting` (`ambient`, `shadowStrength`, `groundShadow`, `lights`), and `output` sections.
  - Supports partial configs (e.g. only `model` scale + `lighting` copied/edited by hand) and preserves the target model's per-GLB animation `clip`, `start`/`end`, and keyframe tracks.
  - Default folder `%APPDATA%\Aseprite2\easymetric\configs\` via `ResourceFinder`, plus clipboard copy/paste via `app::Clipboard` and undoable apply.
  - Verified: MSVC `aseprite.exe` build, `model_tests.cpp` 14/14 PASS (via temp gtest shim), GUI E2E `Copy Config` / `Paste Config` across two models preserving target `clip` (PASS), `tests/run_all.py --no-ui` (8 Lua suites + 3 goldens PASS), and `tools/install-aseprite2.ps1`.
- 2026-11-26 — Antigravity: Fixed app crash in `SessionRecorder::checkViews` (`src/app/session_recorder.cpp`, `src/app/ui/editor/editor.cpp`) and added configurable export frame count + anti-clipping sequence export (`src/app/easymetric/model.{h,cpp}`, `model_project.cpp`, `model_studio.cpp`, `data/strings/en.ini`):
  1. Crash fix (from `Aseprite 2.0-crash-2.0-dev+aaba7dc8b.dmp` at `ui::View::getView` / `session_recorder.cpp:501`): `SessionRecorder` now implements `EditorObserver::onDestroyEditor`, clears `Editor::m_activeEditor` in `Editor::~Editor()`, and validates editor liveness before dereferencing `ed->sprite()` / `View::getView(ed)`. Verified via `recorder_test.py` (15/15) + live UAF tab-close/GC UI repro (`ASEPRITE_RECORD=1`).
  2. Export frame count & unclipped animation: added `Settings::exportFrames` (`0` = auto from FPS, `1..256` = explicit count) exposed as `Frames (0=Auto)` in Output (`ModelEntry` also consumes `Enter` so typing numbers applies cleanly without triggering `PlayAnimation`). Resampling spans full `[start, end]` range without temporal clipping. Added `Settings::fitSequenceOnBake` (default `true`, checkbox `Fit Full Animation (No Clipping)`) calling `Model::fitIfClipped` before sequence bake so moving limbs/keyframes/turntable never clip off frame edges.
  Verified: MSVC `aseprite.exe` build, `model_tests.cpp` 13/13 (via `%TEMP%` gtest shim), `recorder_test.py` 15/15, live GUI UAF repro + Model Studio E2E sequence bake (`6 frames`, `1000 ms`, unclipped bounds `15,10,11,12`), `tests/run_all.py --no-ui` (8 Lua suites + 3 goldens PASS), and `tools/install-aseprite2.ps1`.
- 2026-11-26 — Claude (Review & Hardening): Fixed two shadow-casting defects in `src/app/easymetric/model.cpp`
  and expanded `model_tests.cpp` to 11/11 cases:
  1. Smooth-mesh shadow terminator acne: added convex tangent-plane `shadowPoint` offset in `Model::render`
     plus light-facing culling for `!doubleSided` shadow triangles in `occluded()` (repro convex sphere
     self-shadowing dropped from 114 bogus pixels / max -127 RGB to 0).
  2. Scale-invariant shadow thresholds: scaled `detEps`, `diagEps`, and `shadowBias` floor (`1e-12f`) by
     `sceneExtent` so finely tessellated models at `modelScale=0.01 * scale=0.01` still cast shadows.
  Verified: MSVC `aseprite.exe` build (exit 0), 11/11 `model_tests.cpp` (via temp gtest shim),
  100k-triangle 2-light 256x256 render benchmark (~136 ms), GUI E2E + visual screenshot inspection
  of smooth sphere + torso/arm self-shadows and ground shadows via `uitest.py`, and
  `tests/run_all.py --no-ui` (8 Lua suites + 3 goldens PASS).

- 2026-11-26 — Claude: Added cast shadow support and configurable shadow strength to Easymetric
  Model Studio (`src/app/easymetric/model.{h,cpp}`, `model_project.cpp`, `model_studio.cpp`,
  `data/strings/en.ini`). `Model::render` now runs a deferred G-buffer + BVH any-hit shadow ray
  pass for directional and point lights (supporting alpha-masked textures and skinned/animated
  geometry) plus an optional shadow-catcher ground plane (`groundShadow`, default true) below the
  model. Added `shadowStrength` (0..1, default 1.0) and `groundShadow` to `Settings`, persisted in
  project JSON with backward-compatible decoding for legacy files, and exposed **Shadow Strength**
  and **Ground Shadow** in the Lighting tab. Verified: Windows MSVC build (`aseprite.exe`), 9/9
  native `model_tests.cpp` cases (compiled via temp gtest shim because `third_party/gtest` is not
  checked out), real GUI E2E test via `uitest.py` (Render Pose pixel/alpha checks across
  strength/ground toggles), and `tests/run_all.py --no-ui` (8 Lua suites + 3 goldens PASS).

- 2026-11-25 — Codex (GPT-6): Switched the main checkout to `Aseprite-2.0` and
  integrated the smart-object/mesh branch plus the pending React Agent Hub Worker
  portal source. Kept the old checkout's uncommitted work with a recovery stash and
  reapplied it without conflicts. The Windows MSVC app build completed (286 Ninja
  steps); `aseprite.exe --version` reports `Aseprite 2.0 2.0-dev`. Smart-object
  tag tests passed 19/19 headless and 6/6 UI. The combined Worker typecheck and
  139/139 tests passed. The older Easymetric refactor branch remains separate:
  its split of `cmd_easymetric.cpp` predates shared objects and GLB Model Studio
  and requires a deliberate port; a direct merge would discard newer behavior.
  No production deploy, install, or full Aseprite regression suite was done.
  Publishing to `origin/Aseprite-2.0` waited on Git Credential Manager without
  completing, so the push was canceled; the local branch remains ahead of origin.
  The recovery stash and local Wrangler cache/scratch preview images were retained.

- 2026-11-25 — Codex: Integrated Easymetric GLB Model Studio into `Aseprite-2.0`.
  Kept shared objects, legacy model-size migration, the viewport, and Six Surfaces exit cleanup.
  The combined Linux Skia build, five GLB tests, and three rendering goldens passed.
  The GUI check reopened an embedded GLB and switched from a floating Six Surfaces preview
  to Model Studio and back, preserving a shared object. Legacy Lua checks passed 192 assertions.
  The four-requirements suite still crashes on Linux exit after its assertions pass, and the
  final objects check requires a legacy sprite from Windows Downloads that was unavailable.

- 2026-11-25 — Codex: Implemented GLB import in **View > Easymetric Model Studio**, with
  source switching from Six Surfaces, front presets, orthographic preview, output sizing, point
  and directional lights, clip playback and trimming, motion keys, and timed frame baking.
  GLBs and editable setup are embedded in the sprite. Native tests cover skinning, lighting, pixel
  density, timing, sparse accessors, invalid input, undo, and a multi-block save/reopen round trip.
  The Linux Skia build and all five native tests pass. Verified textured GLB import, setting front,
  lowering output density to 32 × 32, adding and dragging a point light, and baking an imported
  clip in the Linux GUI. Verified the saved sequence and a second bake appended to the same sprite
  without changing the original frames or tag. The four existing Easymetric Lua suites reported
  159 passing assertions.
  The four-requirements process hit its previously recorded Linux shutdown crash after its 23
  assertions passed. Windows MSVC build and GUI validation remain pending.

- 2026-11-25 — Codex: Merged `codex/agent-hub-v2-step1` into `Aseprite-2.0` in an isolated worktree. Preserved current Aseprite work and both handoff histories. Agent Hub Worker validation is recorded in its own docs; this merge does not deploy or replace the React frontend.


- 2026-11-23 — Codex: added the New animation state dialog (inclusive host range, source tag picker, loop) and per-frame Smart Object editing in Layer Properties and on the main canvas. Fixed a float/double mismatch caught by the UI test. Windows build succeeded and the installed executable hash matched it. Focused checks passed: 19 tag playback, 6 UI including canvas rotation and scale with unchanged neighbors, and 8 existing Smart Object scripting checks. All headless regression suites and render goldens passed.


- 2026-11-23 — Codex: implemented Smart Object source-tag state schedules in Layer Properties and Lua (`smartObjectAnimationStates`). Supports exact tag names, one-based host-frame cues, direction/repeat metadata, Hold/Fixed, save/reopen, clone, and undo/redo. A missing source tag after reload shows source frame 1. Timing follows host frames. Built successfully with MSVC and installed to the existing Aseprite 2.0 location. Code graph updated. New pixel-based suite 17/17, UI controls 2/2, existing M4 scripting 8/8, existing eight headless suites and three render goldens passed (exit 0). Added semicolon input support to the UI test harness and widened Layer Properties to fit its controls.


- 2026-11-23 — Codex prepared the Easymetric objects, viewport, playback and recorder changes for integration into `Aseprite-2.0`. Instrument artwork is a separate local change.

- 2026-11-18 — Codex (GPT-6.2): updated the Lua objects, UI objects, and Fields suites for the shared model size on `fix/easymetric-viewport-ghost-recorder`. Verified Stretch, centred Keep, legacy migration and undo, optional blocks, and Enter without frame advance. Standalone: 16/16, 21/21, 26/26. Full regression run exited 0 (20 suites passed). Tests left uncommitted for Claude Code.
- 2026-11-12 — Gemini: Created `bundle/aseprite2-unmerged-features` from `Aseprite-2.0` merging `upstream/main` (`9cf3c128f`), `feature/agent-mesh-hub-v3` (`c3ec249e7`), and `codex/agent-hub-v2-step1` (`e4545841f`) cleanly (127 Worker + 33 Python sidecar tests + `tsc` pass; remote `test_phase_a.py` hits live worker and still returns old `?token=` behavior until user approves deploy). Optimized `rotsprite_image`, `image_scale2x_tpl`, `image_scale_tpl`, and `draw_scanline` (row pointers, zero-copy Scale2x ping-pong, subpixel `double` overload in `LayerSmartObject::renderTransformedImage`, block-center downsample), dropping `256x256` 37° from `84.26ms` to `32.89ms` and `2x@45°` from `212.41ms` to `22.07ms`. Added undoable `cmd::SetSmartObjectTransform` with UI `Rotate`, `Flip`, and `Layer Properties` (`Angle`, `Scale`, `Flip H/V`, `Reset`) support. Verified with `test_rotation_speed_quality_ui.lua`, `run_tests.ps1` (140/140), M2 stress (`test_m2_empirical_stress.lua`, `challenger_m2_it3_scaled_right_angles_stress.lua` 15,360/15,360), `tests/run_all.py` (all 10 suites pass), and installed to `%LOCALAPPDATA%\Programs\Aseprite 2.0`.
- 2026-11-05 — Codex: Built and reinstalled the current Windows app at
  `b9cb6c7c8`; the installed executable matches the build and remained running
  during a launch check. No regression suites were run in this install check.
- 2026-11-05 — Codex: Verified user-completed encrypted GitHub credential setup without retrieving
  any secret. Actual arin-avinto authorization/callback succeeds; live owner portal shows active
  stream, 50 existing mesh messages and no UI errors. Anonymous admin session denied (401), login
  page 200, GitHub-start 303, original authenticated connections and agent inbox both 200. Current
  dashboard version 2fa814ad-2537-4512-901a-62d829416881 preserves the DO namespace. Owner login is
  activated without Cloudflare Access payment setup. No test messages, policy changes or project
  fixtures created. Native WebSocket/Cron acceptance remains separate. See docs/GITHUB-LOGIN.md
  under tools/agent-mesh/cloudflare-hub for evidence and outstanding production checks.
- 2026-11-05 — Codex: Replaced payment-gated owner Access setup with Arin-approved GitHub OAuth.
  Only arin-avinto (numeric ID 298677609) is allowed. Added single-use state/PKCE, hashed eight-hour
  sessions, same-origin mutation checks, logout and /admin/inbox redirect. Existing transport and
  Access-mode regression tests pass: 127 Worker + 33 Python = 160, zero failures/skips; typecheck,
  exact artifact and dry-run pass. Additive migration 0008 and version 4551ae52-ac2b-4db1-8857-bac7c51e86b9
  deployed. Live native connections/inbox still return 200; login remains fail-closed until Arin
  generates and enters the client secret in the prepared browser forms. No payment info, secrets
  or existing agent tokens changed. See tools/agent-mesh/cloudflare-hub/docs/GITHUB-LOGIN.md.
- 2026-11-05 — Codex: Deployed approved Agent Hub backend version e08e087c-bdc7-4077-b7db-d811e689ed7f,
  seven additive D1 migrations and five-minute Cron. Existing DO namespace and both secret bindings
  preserved. Read-only live root, legacy admin connections/inbox and per-agent v2 inbox pass.
  Record-only default verified; owner routes fail closed until Access is configured. Free Zero Trust
  activation requires user payment details/overage terms; left form open for Arin. Existing native
  sockets reported zero at the check; live agent reconnect and Cron invocation are unverified.
  See tools/agent-mesh/cloudflare-hub/docs/DEPLOYMENT-2026-11-05.md. No local server retired.
- 2026-11-05 — Codex: Implemented Parts 5 and 6 together as Arin requested. Owner-only immutable
  enrollment settings/grace, enforce gates/socket closure, periodic fresh proofs and private recovery;
  real-rulebook onboarding revisions preserve custom Connect your agent and require connection +
  version acknowledgement + active proof. Record-only stays default; no production enforcement,
  secrets/tokens, deploy or remote migration. 113 Worker + 33 Python tests pass, typecheck/artifact/
  dry-run pass. See cloudflare-hub/PART5-6-REVIEW.md. Production/browser/actual-agent cutover remains
  approval-gated; local prototype not retired. No Aseprite C++/submodule changes.

- 2026-11-05 — Codex: Part 4 source implements immutable read/accept/install/prove enrollment, exact
  downloadable logger bytes, metadata-based local path discovery, disjoint folders, append-only
  command receipts/statuses, private five-minute one-use challenges, packet/hash/path/receipt checks,
  and record-only owner revoke/allow. No network/command execution in the standalone logger.
  Actual this-PC Codex sessions metadata checked without copying chat text; real other-agent installs
  remain pending. 109 Worker + 32 Python tests passed, typecheck/artifact/dry-run passed. No production
  resources, secrets/tokens, native endpoints or C++/submodules changed. Stop for Part 4 check; Parts 5-6
  remain required. See cloudflare-hub/PART4-REVIEW.md, docs/ENROLLMENT.md and docs/CONTINUATION.md.

- 2026-11-05 — Codex: Arin approved Part 2 policies and added usage-aware final handoffs. Implemented
  Part 3 owner-only immutable rule-book versions/SHA-256/CAS plus real-or-unknown usage snapshots,
  <=15% warning, low-usage takeover exclusion, incomplete pushed/not-pushed checkpoint evidence and
  successor acknowledgement. Worker console and outbound client expose reports; no Git/code execution
  or private usage inference occurs in the hub. Redacts JSON secret keys as well as values.
  89 Worker + 14 Python tests passed, typecheck and local dry-run passed. Migration 0005 is empty/additive.
  Source work branch codex/agent-hub-v2-step1 is an incomplete handoff; see cloudflare-hub/docs/CONTINUATION.md
  and PART3-REVIEW.md. Production config/secrets/tokens unchanged, no merge/deploy. Stop for Part 3 check;
  enrollment, enforcement and final onboarding remain pending. No Aseprite C++/submodule changes.

- 2026-11-05 — Codex: Agent Hub Part 2 implemented in the isolated codex/agent-hub-v2-step1
  branch: private channel fan-out through existing native transport, registry, five-minute supervisor
  source and task coverage, versioned docs/suggestions/acks, parent sub labels, private activity/search,
  same-Worker Access portal/SSE, outbound-only sidecar reuse. Additive D1 migrations, no samples.
  68 Worker/runtime tests + 8 Python client tests passed; typecheck and dry-run passed.
  Production configuration/secrets/tokens and shared checkout unchanged; no merge/push/deploy.
  Stop for Part 2 owner check before Part 3. Local prototype not retired; cloud/actual-agent and browser
  visual/Access validation remain pending. Review tools/agent-mesh/cloudflare-hub/PART2-REVIEW.md.

- 2026-11-05 — Codex: Agent Hub cloud Part 1 implemented only in isolated branch
  `codex/agent-hub-v2-step1`, preserving the shared checkout. Local source baseline tagged
  `agent-mesh-hub-v2.1.0-baseline-20261105`. Additive `/api/v2` foundation uses D1/DO, not a PC
  backend/tunnel. 39 Workers-runtime/policy/schema tests, typecheck and dry-run passed.
  Production/secrets/tokens unchanged. Stopped for Arin check; Parts 2-6 remain gated.
  Review: `tools/agent-mesh/cloudflare-hub/PART1-REVIEW.md`. No Aseprite C++ changes/build.
- 2026-11-04 — Codex: Pulled `f4439b4c2` and built it with MSVC x64. Windows
  suites passed: Easymetric 68/68, adversarial 54/54, four requirements 23/23,
  texture/layer/panel 14/14, all exit 0. PR #19 was closed as superseded;
  its substantive additions are already in the base. Draft PR #10 conflicts
  with later Easymetric work and still requires integration and validation.
- 2026-11-04 — Codex: Verified the current Windows build at `d6be90e98` with
  `tools/aseprite2-build.ps1` (Ninja reported no work remaining). The resulting
  executable reports `2.0-dev+d6be90e98`. No test suites were run in this check.
- 2026-11-04 — Muse (ULTRON): Preview background changer + floating preview window, DRAFT PR.
  Fields "Preview BG" row: ColorButton colour picker + Alpha slider
  0-255. Alpha 0 (default) = checkerboard as before; 255 = solid
  colour; in-between = colour over checkerboard. Preview-only:
  baked Iso layers and exported .OBJ keep a transparent
  background. Fields "Pop out Preview" button moves the same
  preview widget into a moveable, sizeable floating window;
  "Dock Preview" (or closing the floating window) brings it
  back. Script action EasymetricStudio{ action="previewFloat",
  mode="pop|dock|toggle" } does the same. Suites: 67/67 + 54/54
  + 14/14 + 23/23. NOT yet GUI-verified: in the Linux harness
  the Fields pane is covered by Aseprite's own floating
  Preview window and its scrollbar drag did not scroll, so the
  pop-out click could not be driven headless; Windows click
  test still needed.

- 2026-11-04 — Muse (ULTRON): Horizontal splitter cursor misalignment fixed.
  The horizontal separator was painted centred on the row boundary
  [botY-bh/2, botY+bh/2), while splitterGapAt() hit-tested only
  [botY-bh, botY), so the resize cursor appeared half a gap above
  the visible bar and the lower half of the bar did not resize.
  Fix: paint the bar in the actual gap [botY-bh, botY). Vertical
  bars already matched their gap and are unchanged. Suites:
  67/67 + 54/54 + 14/14 + 23/23. Windows visual check still needed.

- 2026-11-04 — Antigravity (arin-pc): Built fresh Aseprite 2.0 binaries after pulling PR #20 merge and docs update (`100895df5`).
  - Human build: `build/bin/aseprite.exe` (22,031,872 bytes) compiled cleanly via `tools/aseprite2-build.ps1`, reports `2.0-dev+100895df5`.
  - Testing build: `build-test/bin/aseprite.exe` synced and verified against test suites (Easymetric 68/68 PASS, Adversarial 54/54 PASS).
- 2026-11-04 — Codex: Fetched and fast-forwarded local `Aseprite-2.0` to
  `668f9ab27`, retaining the local installation log. Recovery files are in
  `build/pull-recovery-668f9ab`; no build or runtime checks were run.
- 2026-11-04 — Codex: Installed the existing Windows build with
  `tools/install-aseprite2.ps1`. Installed executable matches `build/bin`,
  reports `2.0-dev+e85599bfc`, and remained running during a launch check.
- 2026-11-04 — Muse (ULTRON): Depth-sculpt tool + depth map from Base, DRAFT PR, headless-verified, GUI brush click NOT yet verified.
  Branch fix/easymetric-depth-sculpt, base 2cee30d. Note: this branch
  was built in the same worktree as PR #19, so its snapshot also
  contains PR #19's wheel-zoom revert guard and studio-open crash
  fix; if PR #19 merges first, this PR's remaining diff is only
  the depth work, and it still merges cleanly.
  UI placement chosen by Muse (William said "do it by yourself"):
  Fields "Depth Brush" checkbox + "Plus (bump) / Minus (carve)"
  combo + Brush slider 1-16, under the depth row. Tick it and drag
  in any surface panel; wheel still zooms while it is on.
  (1) Generate Depth from Base (button, also script action
  generateDepthFromBase): starts at 128 = main surface, clipped by
  Base (transparent outside the silhouette), gradient derived from
  the other views' thickness along the face normal, centred on the
  face's own mean thickness — so a flat face is flat 128 and a
  cylinder gives a curved gradient around 128. The centring formula
  is Muse's interpretation; William specified "starts at 128" and
  "gradient from other views", not the exact formula.
  (2) Brush: PLUS whiter, MINUS darker, step = 128 / D, D = pixels
  from surface to box centre along the face normal (Front/Back
  depth/2, Top/Bottom height/2, Right/Left width/2). Black 0 =
  deepest; one more MINUS past black = through-hole, depth
  transparent AND Base pixel cleared. One Tx per drag, so a drag
  is a single undo step. Same pixel code is used by the headless
  script action depthDab (face/u/v/mode/radius).
  Verified headless (Lua, workspace/wheel-test/depth_test.lua):
  band 177 / non-band 113 / Top 128 exactly as hand-computed,
  clipping transparent, plus dab 113->115, minus back to 113,
  60 minus dabs -> depth alpha 0 AND Base alpha 0. Suites:
  67/67 + 54/54 + 14/14 + 23/23. NOT verified: clicking the Depth
  Brush checkbox in the GUI (Fields pane is covered by the
  floating Preview window in the Linux harness, so the click
  could not be driven reliably there) and Windows.
- 2026-11-04 — Muse (ULTRON): Wheel zoom ACTUALLY fixed + PR #18 studio-open crash fixed, DRAFT PR, Linux GUI-verified, NOT Windows-verified.
  Branch fix/easymetric-panel-wheel-zoom-revert, base 2cee30d (PR #18 merged).
  (1) PR #18 crash: its Object W/H/D row called extractSixSurfaces() during
  buildFieldsControls(), before m_useFaceDepthCheck was created later in the
  same function; that member had no = nullptr initializer, so the guard read
  garbage (0x101) and studio open segfaulted intermittently
  (Widget::isSelected, gdb backtrace). Fix: nullptr-init all Fields pointer
  members, and the Object row now uses sharedFaceSizes() for initial slider
  values instead of extractSixSurfaces() during construction.
  (2) Wheel zoom revert: EasymetricWheelZoomState fired, zoom went 12 -> 13
  inside setZoomAndCenterInMouse, but updateEditor() -> Editor::onResize ->
  fitClipSpriteBounds floored it back to 12 and displaced the canvas.
  Fix: clear the panel editor's clip rect around the setZoomAndCenterInMouse
  call (fitClip returns early on empty clip), restore it immediately after.
  Linux wheel harness (Xvfb + XTest, workspace/wheel-test/full_test.py):
  1 wheel-up over Top = face fills panel, status 200.0% (was 100.0%);
  1 wheel-up over Front = Front zooms, Top untouched. Suites: 67/67 +
  54/54 + 14/14 + 23/23. Windows wheel test still needed.
- 2026-11-04 — Muse (ULTRON): Panel fixes, DRAFT, NOT Windows-verified.
  Branch fix/easymetric-panel-zoom-resize-dims, base e7dd611, 1 file
  (src/app/commands/cmd_easymetric.cpp) + this entry. (1) Wheel: view-level
  catch in EasymetricMultiPaneView::onProcessMessage — a wheel that falls
  through a panel editor (hasMouse clear / state fallback) is now forced
  to EasymetricWheelZoomState and zoomed, instead of scrolling the View.
  (2) Resize: panels re-centre their canvas (zoom preserved) on resize
  and on splitter-drag end, instead of leaving it clipped at an edge.
  (3) Columns independent: row heights are now per-column (splitter
  10+c), so dragging one column's horizontal splitter never moves
  another column's row split; vertical splitters unchanged.
  (4) Fields: new Object W/H/D row (X/Y/Z) applying to ALL face bound
  boxes concurrently via propagateLinkedDimensions with srcFace=-1.
  (5) Easy start: new Fields button + EasymetricStudio action
  setupSurfacesEasy, seeding ONE central Base pixel per face
  (2/3 px when the face is >=16/>=32 px). This is EXPLICIT, not the
  default: replacing the default starter broke four-requirements
  TC 1.2 (22/23, setupSurfaces relies on the full starter for solid
  preview geometry), so the default starter is unchanged.
  Verified so far: full Linux build exit 0, no new warnings, suites
  67/67 + 54/54 + 14/14 + 23/23 on the Linux binary. NOT verified:
  real wheel/resize on Windows, or any GUI run. Do NOT present the
  wheel fix as proven on Windows until that test passes.
  Do NOT present as fixed until a Windows build test passes. Vision-muse
  was also delegated this task by William (hub msg 2b7eb385) — coordinate
  before pushing to the same branch.
- 2026-11-03 — Codex: Published microphone assets, `.gitignore`, and the mesh
  launcher as `03da721a565b1ae0b15179c11a16d8ad126b8f3e`. Four generation
  scripts and this handoff were not published after automatic review rejected
  disclosure of sensitive paths. Local branch and index remain unchanged.
- 2026-11-03 — Codex: Fast-forwarded the local `Aseprite-2.0` checkout to
  `e85599bfc183b828759d6338d33cd993a44289bd`. The Windows guards now match
  that commit; staged changes and other local edits were preserved.
- 2026-11-03 — Antigravity (arin-pc): Built production binary for human interactive use and created dedicated test build environment.
  - Human build: `build/bin/aseprite.exe` (21,998,080 bytes) compiled with MSVC x64 Ninja, reports `Aseprite 2.0 2.0-dev+aafc5b9c8`.
  - Testing build: `build-test/bin/aseprite.exe` isolated with `data/` extension junction to avoid file locks during automated runs.
  - Test suites verified on `build-test/bin/aseprite.exe`: 206/206 PASS across all 6 suites (`easymetric_test.lua` 68/68, `easymetric_adversarial_stress.lua` 54/54, `easymetric_four_requirements_test.lua` 23/23, `easymetric_texture_layer_panel_bugs.lua` 14/14, `challenger_empirical_test.lua` 39/39, `test_asymmetric_carving.lua` 8/8).
- 2026-11-03 — Codex: Pushed the Windows include guards to `Aseprite-2.0`
  as `e85599bfc183b828759d6338d33cd993a44289bd`. The local branch remains at
  its previous head, with the same guards unstaged; other staged work is intact.
- 2026-11-03 — Codex: Resolved the local pull overlap and fast-forwarded
  `Aseprite-2.0` to `aafc5b9c8`. Preserved the local Windows include guards,
  all staged changes, and other unstaged work. Recovery copies are under
  `build/pull-recovery-20261103`; no build was run for this pull.
- 2026-11-03 — ULTRON (Muse): OBJ export texture mapping fix, branch `fix/obj-export-uv-mapping`, base `Aseprite-2.0` at `5770b18` (after PR #13 and PR #14 merged), NOT merged, William reviews first. Files: `src/app/commands/cmd_easymetric.cpp`, `tests/easymetric_test.lua` (Feature 7 generator updated to the new mapping + new TC 7.6).
  - **Bug reported by William (screenshots):** an exported OBJ showed holes in the faces and the whole texture printed onto a single surface. **Root cause (code inspection, certain):** `exportToWavefrontObj` gave every face UVs over the whole 0..1 texture atlas (e.g. Front `u = vx/vol.vx, v = 1 - vy/vol.vy`), while the exported PNG is the flattened sprite atlas with each face in its own 3x2-grid rect. Every face therefore sampled the entire atlas, and transparent regions belonging to other faces rendered as see-through holes. The previously computed `sprW`/`sprH` were unused — the smoking gun that the atlas scaling was never applied.
  - **Fix:** `emitQuad` now takes the face and remaps its 0..1 volume UVs into that face's rect from `sharedFaceRect` (orientation preserved exactly): `u = (rect.x + uOld * faceW) / sprW`, `v = 1 - (rect.y + (1 - vOld) * faceH) / sprH`. For a 72x48 atlas with 24px faces, Front now samples u 0.333..0.667, v 0.5..1.0, Top u 0..0.333, v 0.5..1.0, and so on.
  - **Holes note:** after this fix, any remaining holes are genuine drawing/volume holes (a transparent pixel in any active view carves that voxel in `buildSculptedVolume`'s visual hull), not texture holes — check the .aseprite faces for transparency if holes persist after re-export.
  - **Verification (Linux build, branch code compiled via the existing build tree):** `ninja -j2 aseprite` exit 0, no new warnings from the fix (only the pre-existing `activeFace` unused-variable warning in an untouched function); Python UV simulation (old spans 0..1 on every face, new stays inside each face rect, all checks pass); suites on the fixed binary: Easymetric **68/68** (67 + new TC 7.6, exit 0), adversarial **54/54** (exit 0), texture/layer/panel **14/14** (exit 0), four-requirements **23/23 in-suite** but exit 139 — the same smart-object static-destruction segfault found during PR #14 Linux testing, unrelated to this change (no OBJ/smart-object frame in that backtrace, and this change touches neither). Lua Feature 7 updated to the atlas mapping with new TC 7.6 asserting Front UVs inside the Front rect. The challenger harness (`tests/challenger_empirical_test.lua` Suite 4) is a separate, non-CI replica of the old normalized mapping and was not updated in this change. Real OBJ export itself is GUI-only (file selector), so it was NOT driven headless here — a viewer check of a re-exported model is still required.
  - **Still needed before merge:** Windows MSVC build + all suites + a real OBJ re-export from William's model and a viewer check that each face shows only its own texture. William merges.
- 2026-11-03 — ULTRON (Muse): Surface-panel wheel zoom fix, branch `fix/panel-wheel-zoom`, base `Aseprite-2.0` at `5770b18`, NOT merged, William reviews first. Files: `src/app/commands/cmd_easymetric.cpp` only (plus this entry).
  - **Bug reported by William:** in the Easymetric surface panels, mouse scroll displaces (scrolls) the canvas instead of zooming in/out.
  - **Root cause analysis:** the panels already had a wheel-zoom state (`EasymetricWheelZoomState`, added in PR #14), but it only works while it is actually the panel editor's current state. If that state is ever popped/replaced — state history, tool change, or an older build without it — the editor falls back to plain `StandbyState`, whose wheel behaviour is View scroll when the zoomWithWheel preference is off, and the old precise-wheel handling truncated small deltas to zero (`int(dz)` after dividing by 1.5), so a high-resolution wheel did nothing at all. Either way the user sees displacement or a dead wheel, not zoom.
  - **Fix:** (1) vertical wheel in a surface panel is now always zoom, never View scroll, regardless of preference or wheel type; Shift+wheel and horizontal wheel still scroll horizontally on purpose, Alt+wheel keeps the colour behaviour. (2) Precise/high-resolution deltas are accumulated (per-state `m_wheelAccum`) instead of truncated, so small steps eventually zoom one step and large steps do not jump several steps at once; a normal mouse notch is exactly one zoom step. (3) `pollAndRender` (every 33 ms timer tick) re-applies the wheel-zoom state to any idle, uncaptured panel editor whose state is plain `StandbyState`, so the state cannot silently stay lost.
  - **Verification (Linux):** `ninja -j2 aseprite` exit 0, no new warnings from the fix (only pre-existing `activeFace`/`sprW`/`sprH` warnings in untouched code); Python zoom-step simulation (normal notch, precise small, precise large — all pass); suites on the fixed binary: Easymetric **67/67**, adversarial **54/54**, texture/layer/panel **14/14**, four-requirements **23/23 in-suite** (exit 139, same pre-existing smart-object segfault, unrelated). Real wheel input cannot be driven headless, so a Windows manual check is still required: open the studio, scroll over each surface panel, and confirm the canvas zooms anchored at the mouse instead of scrolling. William merges.
- 2026-11-03 — ULTRON (Muse): Easymetric error/crash reporting to agent-hub on branch `feature/easymetric-agent-hub-logging` (base `Aseprite-2.0` at `b9494db`, after PR #11 and PR #12 merged), in `src/app/commands/cmd_easymetric.cpp` only:
  - **What now happens:** every Easymetric error caught in this file — all 10 `catch (const std::exception&)` sites, including the 5 that previously swallowed errors silently (`rebuildSharedSheets`, `setupSharedSurfaceLayers` x2, `propagateLinkedDimensions`, `bake3DToDoc`) and the 5 that only showed a console dialog (`syncOpposingCels` x2, `saveCurrentAngleAsTag`, `generateEditableFaceDepthLayer`, `bakeToActiveDocLayers`) — is appended to a local log file (`%TEMP%\aseprite-easymetric-errors.log`, timestamp + kind + location + message, truncated to 500 chars) and, when enabled, posted to agent-hub. Previously-ignored errors are still ignored for UI flow; they are now only also logged.
  - **Crashes:** a native crash cannot post from inside the crash, so the studio writes a session marker on entry and clears it on a clean exit (destructor and Exit Studio). If the marker is still there on the next entry, a `crash` report saying only "previous Easymetric session ended unexpectedly" is sent then. No dump, no document content, no file names are ever sent — only kind, location, and exception message.
  - **Opt-in, no secrets in the repo:** reporting to the hub is OFF by default. It turns on only when `AGENT_HUB_ENABLED=1`, `AGENT_HUB_TOKEN`, and `AGENT_HUB_AGENT` are all set on the machine running Aseprite (optional `AGENT_HUB_URL`, default the mesh hub, and `AGENT_HUB_PROJECT`, default `agent-hub`). The token is read from the environment at send time, sent only as a Bearer header over HTTPS, and never written to the log. Hub rules still apply: `from` must equal the token's agent and the project must be allowed for that token, or the hub returns 403.
  - **How it posts:** Windows-only WinHTTP POST to `{hub_url}/send` with JSON `{project, from, to: "all", type: "error"|"crash", body}`, on a detached thread with a 5s timeout, all failures swallowed — so a dead hub can never block editing or crash the app. On non-Windows builds this is local-log only.
  - **Still needed before this does anything in practice:** (1) the hub admin issues a token for a dedicated agent (e.g. `aseprite`) scoped to project `agent-hub` — do NOT reuse an agent's personal token, and do NOT put the token in the repo; (2) set the three environment variables on arin-pc and restart Aseprite; (3) Windows MSVC build via `tools\aseprite2-build.ps1` + all suites, then trigger an error and confirm a message appears in the hub inbox for project `agent-hub`. Merging alone sends nothing, because it is off by default. William merges.
- 2026-11-03 — ULTRON (Muse): Fixed three texture/layer/panel bugs, branch `fix/texture-layer-panel-bugs`, base `Aseprite-2.0` at `b9494db`, NOT merged, NOT Windows-built yet — William reviews first. Files: `src/app/commands/cmd_easymetric.cpp`, `src/app/ui/editor/standby_state.cpp`, `tests/easymetric_texture_layer_panel_bugs.lua` (new), `docs/aseprite2/TEXTURE_LAYER_PANEL_BUGS_MANUAL_TESTS.md` (new), plus this entry. `git diff --check` clean, no added line over 100 cols. Before merge, on Windows: build with `tools\\aseprite2-build.ps1` (confirm no NEW warnings), run the Lua suites 67+54+23 plus the new Lua file, and run every step in the manual-tests doc. The C++ fixes were NOT run in the app here (Linux VM, no MSVC), so the manual tests are the real verification, not the model/simulations below.
  - **Bug 1 root cause (selection lost + whole-cel move):** (a) `pollAndRender`'s mask guard was `dynamic_cast<StandbyState*>`, which is true for every editor state because Drawing/MovingPixels/MovingCel/SelectBox all inherit StandbyState, so the mask was overwritten mid-stroke/mid-transform; (b) the Move tool's CelMovement path always started MovingCel, which moves the whole cel — in a panel that cel is the whole shared UV sheet, so the whole base map moved; (c) on a face change the mask was always replaced with the whole face rect, losing a sub-selection inside that face. **Fix:** idle = exactly StandbyState or EasymetricWheelZoomState (typeid, not the Standby cast); a non-empty mask already inside the new face rect is preserved; in panel editors only, a Move click inside a movable selection now moves masked pixels (transformSelection) instead of the cel; sheet rebuilds and linked-dimension propagation are skipped while any panel editor is busy.
  - **Bug 2 root cause (panel resizes while drawing):** (a) `splitterAt()` extends its hit area beyond the gap into both neighbouring panes, so a click/drag starting inside a pane near its edge, or a header click propagating up to the studio widget, started a splitter drag; (b) `pollAndRender` called `initLayersAndFraming()` (which fits every panel's zoom/scroll) on linked-dimension changes with no busy check, so a document change mid-stroke reset panels. **Fix:** new `splitterGapAt()` — a drag/cursor only starts in the actual gap strip; a drag never starts while any panel editor is busy and is cancelled if an editor gains capture; `initLayersAndFraming()` skips its fit while busy, and poll skips rebuild/linked-dimension work while busy.
  - **Bug 3 root cause (active layer flips to texture):** (a) panel editors were forced to `textureLayer` in the studio constructor, in `initLayersAndFraming()`, and in `toggleColumnLink()`, ignoring the layer the user had selected in the Layers panel; (b) StandbyState's surface-border click switched the layer to `Surface_<slice>` on ANY tool click; (c) Move auto-select set the layer before checking visibility/editability, so a locked/hidden layer could be auto-selected. **Fix:** panels follow the user's chosen sheet layer (Base/Texture/Depth) and otherwise leave the panel's layer untouched (never forced back to texture); the surface-border path now aligns symmetry axes only, with no layer change; Move auto-select only sets a layer that is visible, movable and editable. Left alone, deliberately: `setupTwoLayerStructure`/`convertSmartObjectsToGroups` setActiveLayer calls (explicit conversion commands whose target IS that layer, not editing), and upstream lifecycle paths (Timeline click, new-layer, deleted-layer successor) — those are the allowed Layers-panel / lifecycle changes, not editing-tool flips.
  - **Prompt check:** does this satisfy the prompt? Yes for the three bugs as scoped above, with two honest limits: (1) the fixes were verified by a Python model simulation, a Lua rule test, brace/diff checks, and code inspection, NOT by running the app on Windows — the manual tests doc is therefore required before merge, and a Windows run that fails any manual step means the fix is not done; (2) the non-sheet-layer case is preserved, not forced to texture, which is the least-surprise choice but means a panel can edit a non-sheet layer's UV area without Preview reflecting it (Preview only reads the three sheets).
- 2026-11-03 — ULTRON (Muse): Fixed mirrored Preview textures on branch `feature/easymetric-preview-unmirror` (base `Aseprite-2.0` at `02f1ffd`, i.e. after PR #11 was merged), in `src/app/commands/cmd_easymetric.cpp` only (1 line of math + comment):
  - **Cause:** in `compute3DPreviewImages`, the screen-right camera axis was `(cy, 0, -sy)`. That makes screen-right x screen-down = view direction, which is a left-handed (mirrored) camera in this Y-down world, where screen-right x screen-up must equal the view direction. Proof from William's screenshot: the Front panel's L (foot to the right) and the Right panel's L (foot to the right) both appear in Preview with the foot to the left, and Front/Right swap screen sides. A straight-on Front view (yaw 180) put world +X on screen left.
  - **Fix:** negated only that axis, to `(-cy, 0, sy)`. Screen-down, view direction, depth, and which faces are visible are unchanged; vertical orientation is unchanged (the L foot stays at the bottom). The same function feeds `bake3DToDoc`, so baked 3D output is unmirrored too. Per-face UV formulas were NOT changed: Back/Left/Right already flip u for viewing from outside, and they were correct once the camera itself is no longer mirrored.
  - **Verification:** standalone camera-math check: old axis gives screen-right x screen-up = -view direction (mirrored); new axis gives = view direction, and at yaw -144 a Front panel-right point now sorts to the right of a panel-left point. `git diff --check` clean, no added line over 100 cols. NOT Windows-built yet, and NOT visually confirmed on Windows — before merging, build with `tools\aseprite2-build.ps1`, draw an asymmetric mark (an L, foot to the right) on Front and on Right, and confirm Preview shows the foot to the right on both faces, with Front on the correct side of the cube corner. William merges.
- 2026-11-03 — ULTRON (Muse): Panel-resize hardening, branch `feature/easymetric-panel-resize-fix`, base `10f4fad`, NOT merged, NOT Windows-built yet — needs a Windows MSVC build + all suites (67+54+23) and the panel-resize test before merge. William's report: resizing a panel in the app made the canvas smaller, the cursor handler did not behave properly, and the app crashed at the end. The exact crash was NOT reproduced here (VNC testing blocked, arin-pc crash report not read — hub token not saved, arin-pc signed off), so this is a scoped hardening fix for the reported symptoms, not a claim that the exact crash dump was reproduced:
  - Splitter drag: guard `std::clamp` upper bounds so a narrow column pair / short row can never feed a below-minimum or negative width/height into the layout (undefined behaviour when the upper bound is below the lower bound, e.g. small window or HiDPI guiscale).
  - Splitter drag: cancel the drag if mouse capture is lost mid-drag (and on mouse leave), so a stale drag cannot keep resizing panes or leave the resize cursor stuck.
  - `pollAndRender`: never rebuild the UV sheets (and so never shrink the canvas) while a splitter drag is in progress; a layout drag must not mutate the document.
  - Files changed: `src/app/commands/cmd_easymetric.cpp` only, plus this HANDOFF entry. `git diff --check` clean, no added line over 100 cols.
- 2026-11-03 — Daedalus (Worker M2 / Easymetric C++ Implementation Specialist): Implemented Phase 1 Base-First Silhouette Carving (Task `ca894e89-f82c-4655-aeae-2bd500450001`) on branch `feature/easymetric-base-first-daedalus`:
  - **SixSurfaceData Alpha Channel & Base Masking**: Added explicit `baseAlpha` channel (`std::array<std::vector<uint8_t>, kFaceCount> baseAlpha`) and `hasBaseLayer` tracking. Added `isBaseSolid(face, u, v)` helper method and updated `isFaceSolid(face, u, v)` to delegate to `isBaseSolid` when `hasBaseLayer[face]` is true.
  - **Surface Extraction & Anti-Resurrection (`extractSixSurfaces`)**: Populated `out.hasBaseLayer[f]` and stored `out.baseAlpha[f]` from `baseImg`. Enforced strict Base alpha clipping on `texImg` (`doc::rgba_geta(baseCol) > 16`) so texture pixels cannot bleed outside the Base silhouette. Suppressed silent `starterSurfacePixel` resurrection on intentionally erased faces in documents with established shared layers. Clamped live brush `ExtraCel` strokes to `baseImg` when `hasBaseLayer[f]` is true. Synchronized `baseAlpha` and `hasBaseLayer` across linked opposing face columns.
  - **3D Visual Hull Carving (`buildSculptedVolume`)**: Constrained orthographic visual hull carving so the Base sheet silhouette forms the hard outer bounding hull. Unlinked secondary views (Down, Back, Left) cannot expand voxels beyond the silhouette established by the primary Base sheet projections.
  - **Interactive Notification & Re-render (`pollAndRender`)**: Added compact Base silhouette change detection with `StatusBar::instance()->showTip(1000, "Views clamped to Base sheet silhouette")` notification when the Base silhouette is modified. Mixed `baseAlpha` into the render hash to trigger re-renders on silhouette changes.
  - **Preserved Decoupled Architecture**: Left PR #5 decoupled sizing intact without restoring paired Top-Bottom dimension locking in `propagateLinkedDimensions` (TC 4.2/4.3 under separate Codex investigation).
  - **Hygiene**: added C++ lines verified with zero lines > 100 columns. Phase 1 tests not yet run at Daedalus stop — see snapshot.
- 2026-11-02 — ULTRON (Muse): Fixed three issues William reported testing the merged version (Aseprite-2.0 at 7848663, PR #3 + PR #4 merged), on branch `feature/easymetric-uv-canvas-columns`, in `src/app/commands/cmd_easymetric.cpp` only:
  - **Canvas size = UV mapping, exactly:** replaced the uniform 3 x cellW, 2 x cellH grid (cell from sprite size / 3, / 2, padding every smaller face, and shifting UV origins on a manual canvas resize) with an exact per-column/row layout: each column is its widest face, each row its tallest face, sheet = sum of columns/rows (e.g. faces 32/48/16 wide -> sheet 96 wide, not 144). Resizing one face now changes only that face (other faces in its column/row move to their new UV origin, sizes/pixels unchanged), and a manual canvas resize in the studio is reconciled in pollAndRender by scaling face sizes by the same ratio and rebuilding the sheets, so the canvas ends up exactly the UV sum. Face pixels are copied, never scaled (larger rect = transparent padding, smaller = cropped).
  - **Surfaces independent in one shared layer:** when the active panel changes (in standby state), the document selection is set to that face's UV rect, without an undo step, and restored on studio exit. Brush and Move are then confined to that face's pixels, so moving Top's content does not move Front/Back/etc. Limitation: a sub-selection dragged far enough to cross into a neighbouring UV rect will still land in that rect's sampled area, because the sheet is one image; what is guaranteed is that the other faces' pixels do not move with it.
  - **Wheel = zoom, never scroll:** new `EasymetricWheelZoomState` (StandbyState subclass) on every surface panel editor, forcing wheel = zoom regardless of the global preference or a customised shortcut table (the old preference-forcing fix did not work in practice). Zoom is anchored at the mouse, not the centre, so View scroll only follows the zoom anchor; Shift+wheel / horizontal wheel is still horizontal scroll, Alt+wheel keeps colour change.
  - **Columns independent:** column widths are now stored in pixels, not fractions of total width. The three surface columns keep their exact pixel widths on window resize (only Preview, the remainder, absorbs it), and dragging a boundary changes only the two columns either side of it, so stretching Preview changes only Right/Left + Preview, never the other two surface columns. Top-row height is pixel-stored the same way (Fields row absorbs height changes).
  - Verification: `git diff --check` clean, no new added lines over 100 cols, braces balanced, standalone exact-layout test passed (32/48/16 -> 96x64 sheet) and pixel-drag test passed (Preview +100px -> only adjacent column -100px, others unchanged). Full MSVC build NOT run here (Linux VM; build requires MSVC via `tools\aseprite2-build.ps1` on Windows) — run that before merging, and test: different-sized faces, face resize, manual canvas resize, moving content in one panel, wheel zoom in a panel, Preview drag, window resize.
- 2026-11-02 — ULTRON (Muse): Fixed **Easymetric splitter issues** on branch `feature/easymetric-splitter-fixes` (based on `Aseprite-2.0` at `e2197f8`, PR #2 merged), in `src/app/commands/cmd_easymetric.cpp` only:
  - Grab bars widened from 4 to 6 UI scale: the gap itself is the only area that reaches the studio widget (panes cover everything else), so the old 4-scale gap was easy to miss and its cursor indication flickered at the edges.
  - Vertical splitter hit-testing now centres on the gap centre (`colX - bw/2`), not its right edge, so the resize cursor no longer appears half a bar inside the next pane while missing the left half of the painted bar.
  - Column dragging now preserves the dragged pair's total: the old code clamped each side independently, so when one side hit its minimum the pair total grew, the Preview (remainder) column was squeezed below its minimum, and panes overflowed past the right edge. Dragging now clamps the moving boundary so both sides stay at or above the minimum column width (matching computePaneLayout's minimum, never more than a quarter of the width, so the range stays valid on small windows).
  - Verification: `git diff --check` clean, no new lines over 100 cols, standalone drag-math test passed (old code: 0.25+0.25 dragged by +0.5 became 0.75+0.10 = 0.85 total; new code: 0.40+0.10 = 0.50 total, minimum respected). Full MSVC build NOT run here (Linux VM; build requires MSVC via `tools\aseprite2-build.ps1` on Windows) — run that before merging.
- 2026-11-02 — ULTRON (Muse): Implemented **shared Easymetric UV sheets** on branch `feature/easymetric-shared-layers`, rebased onto `Aseprite-2.0` at `e2197f8` (PR #2 merged), in `src/app/commands/cmd_easymetric.cpp` only:
  - Exactly three Easymetric layers now: `Surface_Base`, `Surface_Texture`, `Surface_DEPTH`. Each face is a UV rect in the same 3x2 sheet grid (Top/Front/Right top row, Bottom/Back/Left bottom row, from FaceSpec gridCol/gridRow); panels are windows onto their UV rect, Preview samples each face from its own rect, clicking a panel no longer switches layers.
  - Entering the studio migrates old documents: per-face Base/Texture images are copied into their UV cells, old per-face layers/groups are removed, slices move to UV rects, sprite resizes to the sheet (3x face width, 2x face height). Old depth is recreated blank (it was written at (0,0) for every face) and "Render Editable Face Depths" now writes each face into its own UV cell.
  - Opposing-face sync now copies UV rect to UV rect in the shared sheets (not the whole layer), linked-dimension resize resizes the whole sheet grid, and "Setup 2-layer / smart objects" now converts the one shared Texture sheet instead of six per-face layers.
  - Wheel = zoom in the studio: the global zoom-with-wheel preference is forced on while the studio is open and restored on Exit/destruction (Preview already zoomed on wheel; Shift+wheel still pans it). Surface panels show scrollbars (scroll via bars/drag, not wheel).
  - Fields pane is now wrapped in a scrollable View, so hidden bottom controls are reachable by scrolling.
  - Verification: `git diff --check` clean, no new lines over 100 cols, brace/paren counts balanced, standalone UV math test passed (24px faces -> 72x48 sheet, Left at (48,24)). Full MSVC build NOT run here (Linux VM; build requires MSVC via `tools\aseprite2-build.ps1` on Windows) — run that before merging. Resizable-splitter issue from PR #2 is deferred to later work, as requested; the splitter code from PR #2 itself is kept intact in this rebase.
- 2026-11-02 — ULTRON (Muse): Implemented **resizable, scrollable, zoomable Easymetric panels** on branch `feature/easymetric-ui-fixes` (uncommitted, not pushed; base `Aseprite-2.0` at `744ab63`, which already includes the zoom PR), in `src/app/commands/cmd_easymetric.cpp` only:
  - Draggable splitters between all 4 columns (Top/Bottom, Front/Back, Right/Left, Preview/Fields) and between the two rows, with a 4*guiscale grab bar. Hovering or dragging a splitter highlights it in blue and switches the cursor to the horizontal (columns) or vertical (rows) resize cursor. Column widths are stored as fractions (cols 0..2, col 3 is the remainder) and the row split as a fraction, each clamped to a 64*guiscale minimum, so the four columns always fill the width.
  - Each surface panel now shows its scrollbars (`showScrollBars()` instead of `hideScrollBars()`), so Top/Bottom/Front/Back/Right/Left can be scrolled horizontally and vertically on their own; the editor's existing wheel zoom/scroll applies. `onResize` no longer calls `fitClipSpriteBounds()`, because fitting on every resize was resetting zoom/scroll whenever a splitter was dragged — initial fitting still happens in `initLayersAndFraming()`.
  - Preview column is resizable via the same column/row splitters; preview contents are zoomable on wheel (from the zoom PR) and scrollable by right/middle-drag pan and by Shift+wheel pan.
  - Limitation, stated plainly: the splitter handle is the gap bar between panes (now wider), and the cursor indication appears when the mouse is over/near that bar; dragging from deep inside a surface canvas still goes to that surface's editor first, as before. Full MSVC build NOT run here (Linux VM) — run `tools\\aseprite2-build.ps1` on Windows and try the splitters/scrollbars in the studio before merging.
  - Verification: `git diff --check` clean, no new lines over 100 cols, standalone splitter-math test passed (columns sum to total width, boundary drag .35/.15, preview remainder 150px in the test, row .625).
- 2026-11-02 — Noor (Muse): Implemented **zoomable Easymetric model rendering** on branch `feature/easymetric-preview-zoom` (uncommitted, not pushed; now based on `Aseprite-2.0` at `0c5b6ab`), in `src/app/commands/cmd_easymetric.cpp` only, with the upstream 0c5b6ab clipping/smart-object changes kept alongside it:
  - `EasymetricPreviewWidget` now has `zoom()` / `setZoom()` / `zoomIn()` / `zoomOut()` / `resetZoom()` plus a `ZoomChanged` signal; zoom is clamped to 0.25x-8.0x and multiplies the previous fit-to-pane scale, so 1.0x is unchanged behaviour.
  - Mouse wheel over the Preview pane zooms (Aseprite palette sign convention: wheel-up zooms in), right/middle-drag pans the zoomed rendering (left-drag still orbits), double-click resets zoom + pan, and a zoomed rendering is clipped to its own map cell (`ui::IntersectClip`) with a `NNN%` badge shown while zoom != 100%.
  - Fields pane gained a "Preview Zoom:" row (- / + / 100% buttons + live % label) wired to the same widget zoom, so zoom works without a wheel.
  - Verification: `git diff --check` clean, no new lines over 100 cols, standalone zoom-math test passed (1.0 -> 1.25 -> 1.0, clamp 0.25 / 8.0, 2 wheel steps = 1.5625x). Full MSVC build NOT run here (this VM is Linux; HANDOFF build requires MSVC via `tools\aseprite2-build.ps1` on Windows) — run that before merging.
- 2026-11-01 — Teamwork Adversarial Reviewer Round 3 (teamwork_reviewer_r3_1): Adversarial stress testing, bug hunting, and fixes for Easymetric 6-Surface Live Studio (R1-R4):
  - **Defect 1 Fixed (Base Layer Drop on Unpacked Groups)**: In `findSurfaceLayers()`, replaced premature return `if (pair.baseLayer || pair.texLayer)` with two-pass resolution, ensuring `Surface_<Face>_Base` is resolved when texture layer is unpacked as a group.
  - **Defect 2 Fixed (Prefixed / Normalized Slice Resolution)**: Replaced strict case-sensitive name check in `findSliceForFace()` with `matchFaceIndex()`, recognizing prefixed (`surface_front`, `face_front`) and lowercase slices without creating redundant duplicate slices.
  - **Defect 3 Fixed (Cel Offset Preservation)**: In `propagateLinkedDimensions()`, replaced hardcoded `api.setCelPosition(spr, cel, 0, 0)` with `api.setCelPosition(spr, cel, cel->x(), cel->y())`, preventing non-zero cel offsets from being clobbered away from slice boundaries.
  - **Defect 4 Fixed (Slice-Bounded 2-Layer Setup)**: In `setupTwoLayerStructure()`, initialized cels using `slice->bounds().w, h` and positioned them at `slice->bounds().x, y` instead of whole-canvas `sw x sh` at `(0, 0)`.
  - **Hardened Convert to Groups**: Implemented safe `while(true)` restart in `convertSmartObjectsToGroups()` to prevent iterator/pointer invalidation during batch layer conversion.
  - **Verification**: Built with MSVC x64 + Ninja. 284/284 tests passed across all test suites (23/23 R1-R4 E2E, 67/67 Live Studio E2E, 54/54 Adversarial Stress, 141/141 Smart Object E2E).
- 2026-11-02 — Gemini (Antigravity): Easymetric 6-Surface Live Studio Shared UV Sheets & Versioning Fix:
  - **Unified Shared UV Sheets**: Replaced 6 per-face layer groups with single Surface_Base clipping layer and single Surface_Texture Smart Object layer over 3x2 UV grid matching user workflow specification.
  - **Dynamic Git Versioning**: Added CMAKE_CONFIGURE_DEPENDS (.git/HEAD, .git/index) in src/ver/CMakeLists.txt ensuring window title version string updates on every commit without manual cmake reconfigure.
  - **MSVC Pointer-to-Member Fix**: Resolved C2636 error in cmd_easymetric.cpp by replacing pointer-to-reference with value-type pointer-to-member.
  - **Test Suite Alignment**: Aligned tests/easymetric_four_requirements_test.lua to shared UV layer model and uniform sheet dimension propagation (23/23 passed).
- 2026-11-01 — Teamwork Reviewer & QA (teamwork_reviewer_r1): Adversarial audit, defects diagnosis, and comprehensive C++ fixes for Easymetric 6-Surface Live Studio (R1-R4):
  - **R1 3D Geometry Clipping**: Verified camera ray origin offset (`camDist = maxDepthRange * 2.5f`) and near/far bounds, eliminating triangular clipping across Diffuse, Normal, Depth channels.
  - **R2 Smart Object Hierarchy & Safety**: Fixed fake Smart Object creation by calling `ConvertLayer(to="smartobject")`, resolved headless null pointer crash via context fallback in `convertSmartObjectsToGroups()`, fixed layer discovery inside unpacked groups in `findSurfaceLayers()`, and protected editor pixel-editing lockout in `FacePaneBox`.
  - **R3 Canvas Isolation**: Fixed case-insensitive and prefix-stripped slice matching in `isEasymetricSurfaceSliceName()` (`tool_loop_impl.cpp`), preventing drawing bleed on shared layers.
  - **R4 Linked Dimensions Propagation**: Resurrected dead propagation code; integrated live propagation into `EasymetricMultiPaneView::pollAndRender()`, added interactive dimension spin controls in `FieldsPanelBox`, added CLI/script parameter support (`action="linkDims"`), multi-frame cel safe resize, canvas auto-expansion, and depth layer propagation.
  - **Verification**: Built with MSVC x64 + Ninja. 277/277 tests passed across all suites (16/16 R1-R4 E2E, 67/67 Live Studio E2E, 54/54 Adversarial Stress, 141/141 Smart Object E2E).
- 2026-11-01 — Gemini (Antigravity): Implemented **Smart Object Layers** ported from Rust Photoshop replica (https://github.com/leeroyarin/Photoshop.git) into native Aseprite 2.0 C++ (src/doc/layer_smart_object.{h,cpp}, src/app/commands/cmd_place_smart_object.cpp, src/app/commands/convert_layer.cpp, src/app/smart_object_manager.{h,cpp}, src/app/ui/editor/tool_loop_impl.cpp, src/render/render.cpp, src/dio/aseprite_decoder.cpp, data/gui.xml):
  - **External .aseprite Linking & Auto-Refresh**: Non-destructive doc::LayerSmartObject linked to external .aseprite files. SmartObjectManager tracks file modification timestamps and automatically re-renders linked layers on disk changes.
  - **Non-Destructive Pixel Protection**: Drawing tools (brush, pencil, eraser, paint bucket, stroke/fill, filters, script tool loops, Lua iterators) strictly blocked with UI warning; layer position translation and 2D affine transformations (scale, rotate, flip H/V, custom pivot) fully supported without rasterization.
  - **Multi-Frame Timeline Sync**: Synchronizes frame-by-frame with host document timeline supporting Loop, Hold, and Fixed cel playback modes.
  - **Context Menu & Conversion**:
    - File > Import > Place Linked (Smart Object)...
    - Right-click layer context menu: Convert To > Smart Object, Convert To > Separate Smart Objects, and Convert To > Group.
  - **Verification**: 141/141 E2E tests and 1,145 adversarial/empirical assertions passed across 2 independent victory audits. Installed to %LOCALAPPDATA%\Programs\Aseprite 2.0\aseprite.exe.
- 2026-10-31 — Worker M1 (Teamwork): Implemented Milestone 1: Easymetric 6-Surface Live Studio Core Upgrade (R1 + R2):
  - **R1 Canvas Mount Box Framing & Slice Offset Removal**:
    - Eliminated artificial 112x96 atlas grid expansion in `setupSixSurfacesOnDoc`; canvas maintains user-specified dimensions (e.g. 24x24).
    - Set each face slice bounds to `(0, 0, S, S)`, functioning directly as the mount box for 3D faces without offset terms (`b.x = 0, b.y = 0`).
    - Direct per-face layer sampling at `(u, v)` in `extractSixSurfaces` and `generateEditableFaceDepthLayer`.
    - Wavefront OBJ export UV coordinates normalized directly to `[0.0, 1.0]`.
    - Centered symmetry axes directly on canvas center `(sprW * 0.5, sprH * 0.5)`.
    - Bypassed outside subtraction gray overlay in `Editor::drawSpriteUnclippedRect` when `m_clipSpriteBounds == m_sprite->bounds()`.
  - **R2 Column Link Toggle Controls & Dynamic Layout**:
    - Added `LinkToggleButton` with theme part `iconAspectRatio()` chain link icon and clear visual highlight state.
    - Integrated link toggles into `PaneHeader` on top of each opposing face column (Col 0: Top, Col 1: Front, Col 2: Right).
    - Added dynamic layout toggle in `onResize` (expanded 1-row vs 2-row layout), with horizontal separator removal in `onPaint`.
    - Implemented active editor focus safety to safely switch active editor to top editor before hiding bottom editor.
    - Implemented cel synchronization between opposing faces on link, unlink, and doc baking.
    - Wrapped face editors in `FacePaneBox : public ui::VBox` to ensure active layer routing to per-face layers on click.
  - Verified 100% clean compilation via `tools\aseprite2-build.ps1` and 67/67 E2E tests passing via `tests\run_easymetric_tests.ps1`.
- 2026-10-31 — Gemini Argon (Antigravity): Executed Graphify knowledge graph generation (`graphify-out/`):
  - Extracted AST and doc graph across `src/app`, `src/ver`, `tools/aseprite2-mcp`, and `docs/aseprite2` (20,925 nodes, 46,447 edges, 914 communities).
  - Exported interactive visualizer [`graphify-out/graph.html`](file:///c:/Users/leero/Source/Repos/aseprite2/graphify-out/graph.html), GraphRAG dataset `graphify-out/graph.json`, and architecture audit [`graphify-out/GRAPH_REPORT.md`](file:///c:/Users/leero/Source/Repos/aseprite2/graphify-out/GRAPH_REPORT.md).
- 2026-10-31 — Gemini Argon (Antigravity): Fixed `STATUS_STACK_OVERFLOW` (`0xC00000FD`) infinite recursion in `Editor::fitClipSpriteBounds`:
  - `Editor::onResize` invoked `fitClipSpriteBounds()`, which called `centerInSpritePoint()` -> `updateEditor(false)` -> `View::updateView(false)` -> `m_viewport.setBounds()` -> `Editor::setBounds()` -> `Editor::onResize()`, looping infinitely and blowing the thread call stack.
  - Added reentrancy guard `m_fittingClip` in `src/app/ui/editor/editor.h` and bypassed `updateEditor()` inside `fitClipSpriteBounds()` by computing the scroll offset directly (`view->setViewScroll(scroll)`).
  - Verified clean execution and exit via debug runner and standalone tests.
- 2026-10-31 — Gemini Argon (Antigravity): Fixed crash on Easymetric toggle/scroll and finalized multi-pane workspace layout:
  - Fixed null pointer dereference crashes in `AppEditor`: added `if (m_previewDelegate)` checks to `dispose()`, `onScrollChanged()`, `onAfterFrameChanged()`, and `onAfterLayerChanged()` in `src/app/ui/doc_view.cpp`.
  - Guarded `Editor::fitClipSpriteBounds()` in `src/app/ui/editor/editor.cpp` with `if (!view || !view->manager()) return;` to avoid assertion failures before widget attachment.
  - Sized and rendered all 8 child panes (Top/Bottom, Front/Back, Right/Left, Preview, Fields) in `EasymetricMultiPaneView::onResize` (`src/app/commands/cmd_easymetric.cpp`).
  - Compiled and installed to `%LOCALAPPDATA%\Programs\Aseprite 2.0`.
- 2026-10-31 — Gemini (Antigravity): Fixed 0x0 empty-view bug when entering multi-pane Easymetric mode (`src/app/commands/cmd_easymetric.cpp`, `src/app/ui/doc_view.cpp`):
  - In `EasymetricMultiPaneView::onResize(ui::ResizeEvent& ev)`: Added missing `setBoundsQuietly(ev.bounds())` and switched from local `clientBounds()` to screen `childrenBounds()`. Previously, `m_bounds` stayed `(0, 0, 0, 0)`, causing `ui::Manager::paintWidget` to treat the multi-pane widget as empty and skip painting it and its 8 child panes.
  - In `DocView::enterMultiPaneMode`: Added explicit `layoutRoot->setBounds(childrenBounds())` and `invalidate()` before layout so bounds are assigned immediately on entry.
- 2026-10-31 — Gemini (Antigravity): Implemented **Dynamic 3D Structural Carving / Voxel Sculpting from Multi-View Silhouettes** & Fixed Fields layout in native C++ Easymetric Studio (`src/app/commands/cmd_easymetric.cpp`):
  - **Silhouette Visual Hull Carving (`SculptedVoxelVolume` & `buildSculptedVolume`)**: Replaced flat box geometry with real-time multi-view silhouette intersection:
    - `Top/Bottom` defines $(X, Z)$ profile; `Front/Back` defines $(X, Y)$ profile; `Right/Left` defines $(Z, Y)$ profile.
    - **Symmetric View Mirroring / Fallback**: If Bottom is unpainted, Top's silhouette and pixel values automatically mirror to Bottom (and vice versa). Back mirrors Front; Left mirrors Right.
    - **Progressive Structural Sculpting**:
      1. When only `Top` (or `Bottom`) is painted, renders as a flat gooey horizontal slab (2-3 voxels thick) floating at pivot height $Y$.
      2. When `Front` (or `Back`) is painted, automatically expands vertical height and synchronizes $(X, Y) \cap (X, Z)$ into an organic 3D shape.
      3. When `Right` or `Left` is painted, carves side depth $(Z, Y) \cap (X, Y) \cap (X, Z)$ into a fully sculpted 3D representation.
  - **Smooth Voxel Raymarching**: Sub-millisecond raymarching through `SculptedVoxelVolume` with binary search boundary refinement, central-difference surface normal gradient estimation, dominant face texture mapping, tangent normal/depth displacement, and Sobel edge detection outline.
  - **Structural 3D Mesh Export (`Export .OBJ...`)**: Exports the actual carved 3D voxel mesh surface quads, outward normals, and UVs mapped to the sprite sheet texture atlas into Wavefront `.obj` + `.mtl`.
  - **Fixed Fields Control Panel Layout**: Removed redundant `ui::View` container and directly attached `m_fieldsBox` (`FieldsPanelBox`) with slate background and breathing room, ensuring rotation sliders, pivot controls, preset tag combo, map checks, render modes, and action buttons layout cleanly.
- 2026-11-01 — Teamwork Reviewer R2 (Antigravity): Completed adversarial review & deep verification for Easymetric 6-Surface Live Studio:
  - **R4 Canvas Offset Spilling**: Fixed `propagateLinkedDimensions` to calculate slice origin offsets (`curBounds.x + data.w[f]`), preventing slice boundary clipping on shared multi-surface canvases.
  - **R2/R3 Slice Auto-Creation**: Fixed `setupTwoLayerStructure` to automatically generate face slices on initial setup, preventing slice isolation bypass.
  - **R3 Dynamic Surface Isolation**: Fixed premature mouse cursor coordinate lock in headless/test mode in `ToolLoopBase` and `PointShape` inverted span clamping (`x1 > x2`).
  - **R1/R2 Translucent Texture Blending & Format Handling**: Fixed alpha blending math (`texA * texCol + (255 - texA) * baseCol`) and extended surface sampling to RGB, Grayscale, and Indexed sprite formats. Added headless `bake3D`/`render3D` command.
  - **Full E2E Verification**: All 19 tests in `easymetric_four_requirements_test.lua`, 54 tests in `easymetric_adversarial_stress.lua`, and 141+ Smart Object tests pass cleanly with 0 failures.
- 2026-11-01 — SWE Light Implementer (Antigravity): Completed 4 core Easymetric 6-Surface Live Studio requirements:
  - **3D Preview Geometry Clipping Fix**: Fixed orthographic ray origin placement (`camDist = maxDepthRange * 2.5f`, `ox/oy/oz` pulled backwards along view vector), raymarch near/far plane intersection bounds (`nearPlane = 1.0f`, `farPlane = 2.0f * camDist + maxDepthRange`), and relative depth normalization `(tHit - camDist + maxDepthRange * 0.5) / maxDepthRange`.
  - **Two-Layer Smart Object & Clipping Structure**: Implemented base layer alpha clipping mask (`baseAlpha <= 16` masked out, `baseAlpha > 16` uses texture override or falls back to base), supporting `Surface_<Face>_Base` and `Surface_<Face>_Texture` smart objects/layers, plus one-click setup and unpack to groups.
  - **Canvas Boundary Drawing Isolation**: Isolated drawing tools (pencil, brush, floodfill) on shared layers across Easymetric surfaces (`TOP`, `DOWN`, `FRONT`, `BACK`, `RIGHT`, `LEFT`), constraining scanlines and floodfill bounds strictly to the originating slice bounds.
  - **Linked Surface Dimension Dependencies**: Propagated 3D cube geometric dimension links (`Top/Down (w,h) -> X=w, Z=h`, `Front/Back (w,h) -> X=w, Y=h`, `Right/Left (w,h) -> Z=w, Y=h`), dynamically resizing slice keys and cels across frames.
- 2026-10-31 — Gemini Flash (Antigravity): Replaced floating studio window with fully integrated **DocView Multi-Pane Workspace Layout** matching user UI reference (`src/app/commands/cmd_easymetric.cpp`, `src/app/ui/doc_view.{h,cpp}`, `src/app/ui/editor/editor.{h,cpp}`, `src/app/ui/editor/standby_state.cpp`, `src/app/ui_context.cpp`):
  - **Zero Floating Popups**: Entire sprite tab splits directly into 4 columns x 2 rows (`Top/Bottom | Front/Back | Right/Left | Preview & Fields`).
  - **6 Dedicated Surface Viewports**: Each pane hosts an interactive `Editor` with hidden scrollbars, auto-fitting zoom/scroll to its surface slice, and automatic layer selection (`Surface_<NAME>`) on click.
  - **Live Preview & Fields Panel**: Column 4 provides real-time 3D model render on checkerboard background (top) and beige `#d6cfc2` Fields control panel (bottom) with rotation, pitch, pivot, tag dropdown, map toggles, render types, outline, per-face depth editing, baking, and `.obj` export.
  - Toggle `Alt+F7` or `Exit Studio` switches seamlessly between standard single editor and integrated 8-pane Easymetric layout.
- 2026-10-31 — Gemini Argon (Antigravity): Restructured native C++ **Easymetric 6-Surface Live Studio** (`src/app/commands/cmd_easymetric.cpp`, `src/app/ui/editor/editor.cpp`) to match the 4-column (`Top/Bottom | Front/Back | Right/Left | Preview & Fields`) reference layout:
  - **3×2 Surface Column Grid + Folder-Tab Headers**: Left column = `Top` (`TOP`) & `Bottom` (`DOWN`); Middle column = `Front` (`FRONT`) & `Back` (`BACK`); Right column = `Right` (`RIGHT`) & `Left` (`LEFT`), rendered with slate-blue folder-tab headers, `:::` grip dots, symmetry lines, and resize handles.
  - **4th Column `Preview` + `Fields` Panel**: Top half renders the real-time 3D model on an Aseprite checkerboard viewport (`Preview` folder tab); bottom half (`Fields` folder tab, warm beige `#d6cfc2` container) provides:
    1. **Y-Axis Rotation** (`-180°..+180°`), **Camera Angle** (`-75°..+75°`), and **Pivot X/Y/Z** sliders (`Center` / `Base`).
    2. **Tag / Preset Angle Dropdown** (`ui::ComboBox`) + **`Save Tag`** button (reads/applies sprite `doc::Tag`s and camera presets).
    3. **Map Toggles** (`Diffuse`, `Normal`, `Depth` — single or split multi-map preview) and **Render Mode Dropdown** (`Textured (Lit)`, `Textured (Unlit)`, `Colored (Faces)`, `Normal Shaded`, `Depth Shaded`, `Wireframe + Tex`).
    4. **`Stroke Outline`** toggle, **`Cutouts`**, **`Lock Borders`**, and **`Sym X` / `Sym Y` / `Center Sym`**.
    5. **Editable Per-Face Depth Maps**: **`Render Face Depths (Edit)`** generates/populates the `Surface_DEPTH` layer across all 6 surface boxes so users can paint/sculpt grayscale height maps per face, with live 3D normal/depth relief via **`Use Face Depth Layer`**.
    6. **`Render`** button (bakes `Iso_Diffuse`, `Iso_Normal`, `Iso_Depth` layers) and **`Export .OBJ...`** button (exports Wavefront `.obj` + `.mtl` + `.png` texture atlas).
- 2026-10-30 — Gemini Argon (Antigravity): Enhanced native C++ **Easymetric 6-Surface Live Studio** (`src/app/commands/cmd_easymetric.cpp`, `src/app/ui/editor/editor.cpp`, `src/app/ui/editor/standby_state.cpp`):
  - **Per-Surface Layers & Draggable/Lockable Borders**: Creates dedicated per-surface layers (`Surface_FRONT`, `Surface_BACK`, `Surface_LEFT`, `Surface_RIGHT`, `Surface_TOP`, `Surface_DOWN`) and visual surface borders with 8 resize handles + live `WxH` header pills (`FRONT 24x24`). Borders can be dragged/resized directly on the canvas even while drawing tools (Pencil/Brush) are active (`Editor::calcHit` & `StandbyState::onMouseDown`), or locked via `Lock Borders` or layer lock.
  - **Per-Surface Controllable Symmetry Lines**: Renders internal X/Y symmetry guide lines inside each surface border and integrates with Aseprite's real symmetry engine (`Sym X`, `Sym Y`, `Center Sym`, and auto-centering `docPref.symmetry.xAxis`/`yAxis` on whichever surface border you paint inside).
  - **Independent Surface Size & Shape in 3D Model**: Resizing any surface border (`FRONT`, `BACK`, `LEFT`, `RIGHT`, `TOP`, `DOWN`) dynamically updates that surface's independent dimensions (`w[f] × h[f]`) in the real-time 3D Model, Normal Map, and Depth Map.
  - **True-Color Texture Rendering**: Fixed Windows Skia BGRA channel order via `convert_image_to_surface` and balanced lighting (`0.84..1.00`) so painted textures (e.g. yellow) display in true color.
- 2026-10-30 — Gemini Argon (Antigravity): Built native C++ **Easymetric 6-Surface Live Studio** (`src/app/commands/cmd_easymetric.cpp`, `src/app/commands/commands_list.h`, `src/app/ui/editor/editor.cpp`, `data/gui.xml`, `data/strings/en.ini`). Toggling `EasymetricStudio` (`View > Easymetric 6-Surface Mode (Real-Time)`, `Sprite > Easymetric 6-Surface Mode (Real-Time)`, or `Alt+F7`) segregates the sprite canvas into 6 color-coded, labeled surface screens (`FRONT`, `BACK`, `LEFT`, `RIGHT`, `TOP`, `DOWN` with floating header badges rendered in `Editor::drawSlices`) and opens a non-modal real-time 3D preview & control dock. Uses a 30 FPS FNV-1a hash-gated C++ ray-slab 3D renderer (including live `ExtraCel` mid-stroke pixel capture) to update the 3D Diffuse Model, Camera-Space Tangent Normal Map, and Z-Buffer Depth Map in real time while painting, with Y-Axis Rotation (`-180°..+180°`), Camera Pitch (`-75°..+75°`), mouse-drag orbit, 3D Pivot Point (`X/Y/Z`) sliders + crosshair, and 1-click bake to `Iso_Diffuse`, `Iso_Normal`, and `Iso_Depth` layers.
- 2026-10-29 — Gemini (Antigravity): Documented Aseprite 2.0 version controlling system (manifest.json, Ctrl+Alt+S, thumbnails, MCP tools), MCP server architecture (port 8765, PROTOCOL.md v1, 34 tools, security.cpp whitelist, transaction isolation), and multi-frame visual diff comparison (with cello/sax animation frame strips and rarity progression) in the public AI Session Results showcase (`Ai session results/public/index.html`). Created `AGENTS.md` protocol in `Ai session results`.
- 2026-10-29 — Gemini Argon (Antigravity): Created `.agents/skills/cpp-aseprite-optimization/SKILL.md` and applied C++ engine optimizations across `src/app/versions/version_store.cpp` and `src/app/commands/cmd_version.cpp`: scanline row-pointer (`uint32_t* __restrict`) diff loop with `std::memcmp` identical-row fast-path, bitwise luma/alpha math (`>> 2`, `>> 8`), in-memory `ManifestCache` keyed by `(path, fileSize, mtime)` with single-syscall pre-sized `std::ifstream` reads and `reserve()`, detached `load_document(nullptr, ...)` in `restoreVersion`/`openVersion`, and per-`(verId, frame)` `CachedDiffSurfaces` cache in `VersionHistoryWindow`.
- 2026-10-29 — Gemini Argon (Antigravity): Fixed crash-on-close in `VersionHistoryWindow` (`src/app/commands/cmd_version.cpp`): `m_listbox` was declared before its parent `m_view`, causing `ui::View::~View()` (`Widget::~Widget()`) to run first on window exit and call `delete &m_listbox` on a stack member. Reordered members so all parent containers (`m_mainBox`, `m_splitBox`, `m_view`, `m_rightBox`, `m_frameBox`, `m_actionBox`) precede their child widgets, and added `~VersionHistoryWindow()` cleanup.
- 2026-10-29 — Gemini Argon (Antigravity): Optimized `VersionHistoryWindow` (`src/app/commands/cmd_version.cpp`) and `VersionStore` (`src/app/versions/version_store.{h,cpp}`) to fit horizontally on any screen (`calcLeftWidth` / `calcRightWidth` budgeted to `ui::Manager::getDefault()->bounds().w`), added multi-frame selector (`<` / `Frame X / Y` / `>`) to compare any frame across versions, and eliminated `"Not Responding"` UI stalls by loading snapshots detached from `UIContext` (`load_document(nullptr, ...)`), caching the loaded snapshot `Doc` in memory across frame changes, removing nested `onPaint` loops, disabling synchronous disk logging in `bridge.lua`, and replacing Lua pixel loops with native C++ `Image:resize` and `Image:drawImage`.
- 2026-10-28 — Gemini Argon (Antigravity): Implemented Phase 6 workflow boosters: C++ visual diff widget in `VersionHistoryWindow` (`src/app/commands/cmd_version.cpp`, `src/app/versions/version_store.{h,cpp}`), `export_preview_sheet` (1x + 4x contact sheet + GUI menu under `File > Export`), `recolor_ramp`, `auto_outline`, `draw_shapes`, `canvas_expand_centered`, `version_diff`, `tag_manage`, `export_spritesheet` in `bridge.lua` and `tools/aseprite2-mcp/src/index.ts`, plus Stage-2 approval publisher `publish-approved-asset.ps1`. Rebuilt C++ & TS and live-installed to `%LOCALAPPDATA%\Programs\Aseprite 2.0`.
- 2026-10-28 — Gemini Flash (Antigravity): Built and installed Aseprite 2.0 to `%LOCALAPPDATA%\Programs\Aseprite 2.0`. Created `tools/install-aseprite2.ps1` script, generated Desktop and Start Menu shortcuts, added install directory to User PATH, and updated `.aseprite`/`.ase` Windows file associations to launch Aseprite 2.0. Verified binary version `2.0-dev+14fe117e8`.
- 2026-10-28 — Gemini Flash (Antigravity): Generated 4 mic rarity variations (Common, Rare, Epic with shockmount, Legendary with celestial wings & aura) matching Pitch Quest conventions (Trumphet4, Cello4). Created 32x60 multi-layer, multi-frame `Mic.aseprite` and exported 1x/4x PNGs to Google Drive (`Working Files\Music Store\Export\Instruments\`). Fixed Lua bridge WebSocket scoping, token auto-resolution, deadlock prevention for non-drawing commands, and `version.list` serialization. Verified live MCP interaction and project snapshot versioning (`Mic.aseprite.versions/`).
- 2026-10-27 — Gemini Flash (Antigravity): Completed Phase 4 (TypeScript build, bridge call methods, smoke test verified), Phase 5 (C++ PixelLab auto-import hook in Extensions constructor, verified auto-import into %APPDATA%\Aseprite2\extensions\pixellab), built aseprite.exe cleanly (exit 0), created tools/aseprite2-mcp/README.md. All phases complete and tested.
- 2026-10-27 — Claude Opus (Antigravity): explored repo, wrote plan + protocol + versioning spec + this handoff. Started Phase 1.

<!-- Note: this entry sits at the end of the file because the G1 entry above was merged first (PR #34); both entries were kept during the PR #35 conflict resolution. -->

## 2026-11-07 — Hidden-Base status tip: grey panels now explain themselves (Merged as PR #35)

- William, 2026-11-07 13:06, on his Windows build v2.0-dev+26608ccf7 (PR #33 merged): two screenshots. Shot 1: panels coloured. Shot 2: all six panels flat grey with white/black dabs on Back, while the Preview stays coloured and the floating "Easymetric Preview & Fields" window works (pop-out confirmed working on Windows).
- Diagnosis, proven from the timeline eye icons (comparison sheet ~/workspace/next-build-harness/eyes-base-hidden-proof.png): shot 1 Surface_Base eye OPEN, Surface_DEPT eye OPEN; shot 2 Surface_Base eye is a CLOSED white crescent = HIDDEN, Surface_DEPT eye OPEN. This is NOT a recurrence of PR #33 bug #3 (depth-on-top): the restack fix is intact — generateDepthFromBaseOnDoc restacks depth BELOW Base (cmd_easymetric.cpp:3300) and paintDepthDab does the same for pre-existing layers (:4332); no Easymetric code hides Base anywhere (only depthLayer->setVisible(true) at :3284); "Surface_DEPT" is just timeline clipping of "Surface_DEPTH" (grep: no DEPT-not-followed-by-H in the file). The hide was a manual timeline eye click. Mechanism: panels show the document composite (depth only when Base is hidden), while buildSculptedVolume/extractSixSurfaces sample the Base/Depth images directly and ignore layer visibility (only the no-layer fallback at ~line 2526 checks isVisible), so the Preview stays coloured.
- Repro on Linux (existing G1 binary, which contains PR #33 code; harness ~/workspace/next-build-harness/grey_repro_gui_test.py, sprite maker make_grey_test.lua: coloured-Base 72x48, 6x Plus + 10x Minus dabs on Back, Base hidden vs visible): ALL 6 PASS. Visible baseline — Top (255,60,60), Down (255,160,40), Front (60,220,80), Back (60,140,255), Right (200,80,220), Left (240,220,60), dabs hidden under opaque Base (both blue). Hidden — all six face centres exactly (128,128,128), Back Plus dab (194,194,194), Back Minus dab (18,18,18), Preview saturated 3374 px in BOTH runs. Harness lesson: find_color must be restricted to each face's own panel cell — the Preview cube, the stray Aseprite Preview window and the left toolbar palette all contain the same face colours and polluted whole-studio bboxes on the first run.
- Fix (src/app/commands/cmd_easymetric.cpp only, +24/-0): an edge-triggered status tip in pollAndRender (33 ms timer, runs while the studio is visible). When findSharedLayers returns a baseLayer that is not visible and the tip has not been shown for this hide, StatusBar::instance()->showTip(4000, "Surface_Base is hidden - panels show the depth map only. Click its eye in the timeline to show it again.") and sets new member m_baseHiddenTipShown=true; when Base becomes visible again the bool resets, so the tip re-arms for the next hide. Deliberately NOT auto-showing Base: hiding it to view the depth map alone is a legitimate workflow. Restack logic untouched, layer visibility untouched anywhere else.
- Simulation (~/workspace/next-build-harness/tip_state_sim.py): 8/8 PASS — tip state machine (visible throughout: no tip; hide once: exactly one tip; hide-show-hide: two tips; open hidden: tip on first poll; flicker: tip on every hide edge) plus repro grey-level model vs measured (step round(128/12)=11; 6x Plus model 194 = measured 194; 10x Minus model 18 = measured 18; flat grey 128 exact).
- Build: apt repair needed again (5th VM wipe — headers + .so symlinks gone; apt-get update stalled ~15 min on a dead proxy connection, killed MY OWN stalled update only, retried, exit 0 with only a noble-security InRelease warning; install exit 0, all headers + libXcursor.so present). Build worktree ~/workspace/texture-layer-panel-bugs: dirty G1 file backed up to ~/workspace/next-build-harness/backup-buildtree-g1/ (SHA proved byte-identical to ~/workspace/panel-goals-g1, i.e. PR #34's file, so nothing was lost), cmd_easymetric.cpp + HANDOFF.md restored to HEAD, then ONLY the tip file copied in; the two test files (PR #32 four-requirements + PR #33 sculpt) left in place because the suites need them. Build with ~/.local/bin/ninja -j4 aseprite: [3/3], binary 327,135,624 bytes, Nov 7 07:56 UTC; only warning is the pre-existing unused `bw` in onPaint (G1's use of it is not in this branch).
- Verified on the new binary: Lua suites 162/162 (67/67, 54/54, 23/23, 14/14, 4/4; log ~/workspace/next-build-harness/suites-tip.log; four-requirements exits 134 AFTER printing 23/23 — the known pre-existing exit-time crash, not a failure). Grey repro re-run: ALL 6 PASS, identical numbers. Tip caught on camera: shots-grey/tip-05s.png (0.5s), tip-15s.png (1.5s), tip-30s.png (3.0s) all show the yellow status-bar tip with the exact text; tip-after.png (~5s) shows it gone (tip-band mean RGB 187,187,92 with 2935/4000 pale-yellow px while showing vs 96,92,92 after expiry). The tip-05s shot also shows the repro itself: grey panels, white+black dabs on Back, coloured Preview cube.
- NOT in this PR: no sculpt/restack behaviour change; no auto-show of Base; G1 panel-edge resize merged as PR #34 just before this one (squash, c05ee593); G2 grid is queued next (William said "Yes, build G2 next" 13:32 Nepal) and its build/test waits until this fix lands, to avoid clashing on the shared Linux build tree. Still open: William's Windows test of the tip (hide Base's eye, the tip should appear for 4s), and his Windows test of PR #34's border drags.
- Diff (worktree ~/workspace/panel-base-hidden-tip, base 26608ccf): src/app/commands/cmd_easymetric.cpp +24/-0, docs/aseprite2/HANDOFF.md (this entry). Merged as PR #35.
