---
name: interface-toolkit
description: "2026-12-17 GUI decision: own toolkit in Luau shaped like bzr's ui.lua, bzr's distance-field text ported, linear blending with coverage adjusted by text brightness; 5-step plan, step 1 built"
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
2. A Luau interface host, live reload. **Built and committed 2026-12-17.**
   - `src/interface/host.*`: scripts in `assets/interface`, entry `main.luau`,
     `require("host")`.
   - The readout that was in the window title is now `main.luau`'s panel.
   - `--interface NAME` picks the entry. The `text` check uses `text_sample`.
   - `ersatsz-interfacecheck` checks the host.
3. Toolkit core in Luau: row, column, stack, text, space, layout, keyed
   refresh, windows. **Built and committed 2026-12-17.**
   - `assets/interface/ui.luau`; trees are kept and drawn every frame.
   - `ui.state(node)` carries across refreshes by key or by place.
   - Windows are anchored or placed, and have levels. No chrome or
     clipping yet.
   - Tests are in `tests/interface/ui_check.luau`, run by interfacecheck.
4. Input: the interface takes events first; hover, click, capture, focus,
   keyboard, gamepad. **Built and committed 2026-12-17.**
   - Recordings hold only what reaches the stage (`client::stage_share`):
     releases always pass, and a taken stick reaches the stage at rest.
   - Windows can be `input = false` or `modal`. F2 toggles the readout.
   - The interface is scaled by pixel density × the `interface.scale`
     setting.
   - No `sim::Input` route yet: nothing acts on the game (see `issues.md`).
5. Widgets and polish: themes, field effects, display text at 96 texels per
   em, a live settings panel.

**Why:** the user picks a solution once one is needed, and wants it
integrated properly. bzr's approach worked well for them.

**How to apply:** on 2026-12-17 the user asked for all five steps to be worked
through on the `interface` branch, committing at natural points, with one
big review of the branch before it merges to main. Go on from step to step
without waiting. Stop for the user only for what needs their eye or hands
(widget looks, gamepad feel), or for a design-shaping surprise. Record other
calls in commit messages and `issues.md` for that review. Open issues are under "Interface text" in `issues.md`. See
[[cpu-decides-gpu-draws]] and [[no-unused-support]].
