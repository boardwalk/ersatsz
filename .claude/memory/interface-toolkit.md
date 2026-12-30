---
name: interface-toolkit
description: "2026-12-17 GUI decision: own toolkit in Luau shaped like bzr's ui.lua, bzr's distance-field text ported, linear blending with coverage adjusted by text brightness; all 5 steps built, reviewed and merged to main"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-17T06:22:33.201Z
---

Decided 2026-12-17, after the window title got too crowded: build our own
interface toolkit, for debugging and for polished game interfaces alike.

- Written in Luau, in the shape of bzr's `ui.lua`: retained and refreshed.
  A Luau state of its own, separate from the settings' state.
- Text: bzr's distance fields ported (`runtime/portable/renderer/d3d9/ui_text.cpp`,
  `overlay.slang`). No FreeType or HarfBuzz. Font is Noto Sans; stb_truetype reads it.
- Fixes over bzr: stem darkening by size, baseline snapping, glyphs made
  ahead on a worker thread, atlas pages, and an explicit sRGB swapchain.
- Colour: the user asked whether sRGB-space blending would hinder compositing
  the interface with the world. Agreed to keep everything linear, and adjust
  glyph coverage by the text colour's brightness (Skia-like) to look like
  gamma-space blending.
- stb carries a no-AI-contributions notice: use the library, never contact
  or contribute upstream.

**The plan, 5 steps:**
1. C++ text and drawing. **Built and committed 2026-12-17; the user approved
   how it looks.**
   - `src/text` and the field check `textcheck`.
   - Overlay quads in `Scene::overlay`, drawn by `overlay.slang`.
   - `--text-sample` and the `text` picture check.
2. A Luau interface host, live reload. **Built and committed 2026-12-17.** (Since 2026-12-29 it reloads only with `reload_scripts`, see [[live-scripts]].)
   - `src/interface/host.*`: scripts in `assets/interface`, entry `main.luau`,
     `require("host")`.
   - The readout that was in the window title is now `main.luau`'s panel.
   - `--interface NAME` picks the entry. The `text` check uses `text_sample`.
   - `ersatsz-interfacecheck` checks the host.
3. Toolkit core in Luau: row, column, stack, text, space, layout, keyed
   refresh, windows. **Built and committed 2026-12-17.**
   - `assets/interface/ui.luau`; trees are kept and drawn every frame.
   - `ui.get_state(node)` carries across refreshes by key or by place.
   - Windows are anchored or placed, and have levels. No chrome or
     clipping yet.
   - Tests are in `checks/interface/ui_check.luau`, run by interfacecheck.
4. Input: the interface takes events first; hover, click, capture, focus,
   keyboard, gamepad. **Built and committed 2026-12-17.**
   - Recordings hold only what reaches the stage (`client::stage_share`):
     releases always pass, and a taken stick reaches the stage at rest.
   - Windows can be `input = false` or `modal`. The readout follows the live setting `debug.readout`, off by default (user's choice; F2 removed 2026-12-18); main.luau reads it through `@settings` when `settings.count_changes()` moves.
   - The interface is scaled by pixel density × the `interface.scale`
     setting.
   - No `sim::Input` route yet: nothing acts on the game (see `issues.md`).
5. Widgets and polish. **Built and committed 2026-12-17, in three commits.**
   - Widgets: button, checkbox, slider, menu, field, list. Window titles,
     dragging, a close ×. `host.clip`, and `host.set_text_input` for typing.
     `gallery.luau` and the `widgets` picture check.
   - F1 or start opens a menu (`game_menu.luau`, 2026-12-22, the user: a
     traditional vertical list, not things hung off the settings panel):
     Resume, Add a player, Controls, Settings, Main menu (leaves the game,
     only where it began at the menu: `Facts::may_leave`), Quit. The menu the game
     begins with has Controls and Settings too. New windows go in the menu.
   - The settings panel (`settings_panel.luau`) is fed by
     `require("settings")` (`src/interface/settings_script.*`), which sets
     values and writes the file.
   - Text effects (outline, shadow, glow) are drawn as extra glyph quads,
     with a softness. Display fields at 96 texels per em are used from
     40 px. `display_sample.luau` and the `display` picture check.

**Why:** the user picks a solution once one is needed, and wants it
integrated properly. bzr's approach worked well for them.

**State:** all five steps are done. The review of the branch found five
bugs, which were fixed in `654c7ff`. The branch was fast-forwarded into
main on 2026-12-17. The user hasn't yet said whether they tried the widgets
or the settings panel by hand. Open issues are under "Interface" and
"Interface text" in `issues.md`.

**How to apply:** the toolkit is now ordinary code on main. Build interface
work on `ui.luau` and the host, not beside them. Open issues are under "Interface text" in `issues.md`. See
[[cpu-decides-gpu-draws]] and [[no-unused-support]].

2026-12-27, the user: hard to find sections when only one shows at a time, and the settings for debugging deserved a section. Chosen from four layouts: sections listed on the left (`ui.picker`), help for one setting at a time under the list, a star on sections with changes; on a controller, back goes from the settings to the sections. `debug` holds `debug_view`, `game_speed`, `markers` and `readout`. The Controls window has the same layout since the same day, at the user's wish, for consistency; both use `sections.luau`. The toolkit's types are in `ui_types.luau` since then.

The same day, exact values: the user could not get exact numbers with a slider ("drives me nuts"). Sliders go in round steps chosen from the range, the number beside one is a field to type in (`select_all`), and a setting can be declared whole (`settings::Digits::Whole`, for the tick rate and the land levels). A controller only gets the coarser steps.

2026-12-28, gamepads in menus, from the user's list of quirks: a widget with neighbours must not keep left and right for itself just because the focus moved there (`click_only` for a menu); going back must never lose typed text; the D-pad repeats everywhere and the left stick moves the focus (`bindings::MenuPad`). The keyboard on the screen (`assets/interface/keyboard.luau`) was agreed as a design first: QWERTY with digits, dot and colon on the first page, PlayStation habits for its buttons, which are fixed and not in the list of controls. Selecting a field opens it only from a gamepad. Steam's own keyboard is turned off (`open_window`). Left out: word prediction and other languages; suggested character names may follow.
