---
name: file-lengths
description: "2026-12-23: the length lint in tools/lint.py (1,000 lines, ceilings for longer files that only come down), how level_stage.cpp was split, and the renderer split under way"
metadata:
  type: project
---

The user wanted "some sort of pressure to not just keep appending" to long files. `check_lengths` in `tools/lint.py` allows 1,000 lines. Files that were longer have their own ceiling in `LINE_CEILINGS`; the lint asks to lower a ceiling once a file is over 100 lines below it, and to drop it at 1,000 or fewer. It counts lines only and takes about 15 ms.

`src/client/level_stage.cpp` (2,592 lines) was split into `seat`, `joining`, `shown_sites` and `stage_state.h` (what they share, once called `Shared`). `Seat` is one class of about 1,200 lines and was left whole, because its camera and drawing parts share too many members.

`src/client/main.cpp` (1,513 lines) was split into `startup` (the options, and the worlds and hosts made from them), `window` (events, full screen, text input) and `client_settings`. The settings stay in one file, because their order in settings.luau is the order in which they are declared.

`src/render/renderer.cpp` (3,705 lines) is being split one piece at a time, each on the user's word. Moved out so far: `resources` (buffers, images and layouts, as free functions that take a `Gpu`), `views` (the maths of a view) and `Overlay` (the interface, the same shape as `Fsr3`, with its own descriptor pool). Proposed next: meshes and instances, then culling; the screen and HDR part last, if at all. To compare pictures: the world draws byte for byte the same each run, but interface text varies by up to 17 pixels and 2 levels in the same build.

`tools/lint.py` has the checks of `build.py lint`, which imports it. New lints go there, not in `build.py`. The rest of the old `build.py` (2,181 lines) went to `tools/libraries.py` (versions and downloads), `tools/library_builds.py` (SDL, curl, the Mac's Vulkan), `tools/toolchain.py` (LLVM) and `tools/common.py`; `build.py` keeps the modules, the flags, the Ninja file and the commands.

**How to apply:** when a file reaches its limit, look for a part that owns its members and split that off. Raising a ceiling is a decision to tell the user about, not a routine fix. See [[no-development-gates-as-checks]] and [[reading-the-time]] on keeping lints cheap.
