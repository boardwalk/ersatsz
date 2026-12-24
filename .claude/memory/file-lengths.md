---
name: file-lengths
description: "2026-12-23: the length lint in build.py (1,000 lines, ceilings for longer files that only come down), how level_stage.cpp was split, and the renderer split still to do"
metadata:
  type: project
---

The user wanted "some sort of pressure to not just keep appending" to long files. `check_lengths` in `build.py lint` allows 1,000 lines. Files that were longer have their own ceiling in `LINE_CEILINGS`; the lint asks to lower a ceiling once a file is over 100 lines below it, and to drop it at 1,000 or fewer. It counts lines only and takes about 15 ms.

`src/client/level_stage.cpp` (2,592 lines) was split into `seat`, `joining`, `shown_sites` and `stage_state.h` (what they share, once called `Shared`). `Seat` is one class of about 1,200 lines and was left whole, because its camera and drawing parts share too many members.

Proposed for `src/render/renderer.cpp`, one piece at a time and only on the user's word: view maths, overlay, meshes and instances, culling, device and images; the screen and HDR part last, if at all.

**How to apply:** when a file reaches its limit, look for a part that owns its members and split that off. Raising a ceiling is a decision to tell the user about, not a routine fix. See [[no-development-gates-as-checks]] and [[reading-the-time]] on keeping lints cheap.
