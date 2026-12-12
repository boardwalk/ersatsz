---
name: verifying-builds
description: How to build, run and check ersatsz without a human, what has been verified on which machine, and how CI results reach me
metadata:
  type: reference
---

As of 2026-12-11.

**Commands** (the docstring at the top of `build.py` is the reference)
- `uv run build.py` builds everything; `--config debug|release|asan|tsan` picks a configuration.
- `uv run build.py check` first runs `ersatsz-worldcheck` (src/worldcheck: exact-answer tests of world coordinates, cells, pieces, spaces and the first dungeon; 52 checks since the doorway finder was removed on 2026-12-12; pass or fail, no checksum).
- It then runs the headless program and compares its checksum with `CHECK_CHECKSUM` in `build.py`. Every machine and configuration must agree. Update the constant whenever the simulation, the first dungeon or the bot changes on purpose. Since 2026-12-11 `ersatsz-headless` is a bot walking the first dungeon for 3600 ticks; it also replays the run in a dungeon placed 700,000 sectors away, with rollbacks, and from snapshots loaded into new partitions, and fails if any tick's hash differs or the bot cannot complete a lap. The value was recorded on x86-64 Linux only. Planting a fault (restore skipping the controller or the character, or the far dungeon off by one cell) made it fail, as it should.
- `check` also runs `ersatsz-scriptcheck` (src/scriptcheck: a Luau script doing double and vector arithmetic) against `SCRIPT_CHECKSUM`. `ersatsz-scriptcheck --dump` prints every value, for diffing two machines. The value was recorded on x86-64 Linux on 2026-12-11 and matched debug, release and asan there; I also checked every value once against exact rational arithmetic with a throwaway Python script (not in the repository). It has not been run on ARM or Windows.
- `check` also runs `ersatsz-physicscheck` (src/physicscheck: a Jolt scene stepped as a reference run, with rollback and restore-into-a-new-world runs compared against it tick by tick) against `PHYSICS_CHECKSUM`. Recorded on x86-64 Linux on 2026-12-11; matched debug, release, asan and tsan there. Not run on ARM or Windows.
- `LIBRARIES` in `build.py` lists the third-party code our Ninja file compiles itself (Luau, Jolt). A library is only compiled when a program uses it.
- `uv run build.py lint`, `uv run build.py format --check`, `uv run build.py package`. `--config` goes before the command. Until 2026-12-11 lint silently skipped every header under `src/` (the header filter in `.clang-tidy` did not match relative paths); I fixed the filter in the working tree that day, so "lint clean" before then covered `.cpp` files only.
- There is no permanent check of how the character controller behaves (slopes, gaps, head bumps, step height). On 2026-12-11 I checked those with a throwaway program swapped in for `src/headless/main.cpp` and restored afterwards; do the same or propose a real check if the controller changes.

**Looking at the client unattended** (changed 2026-12-11 with the Vulkan renderer)
- `ersatsz --headless --frames N --screenshot FILE.png` draws off screen, one tick per frame, and saves the last frame as a PNG that can be read directly. `--size WxH`, `--validate` (fail on any Vulkan validation message) and `--gpu NAME` (e.g. `llvmpipe` for Mesa's software device) are the other options. No window or display is needed.
- The client's default scene is the dungeon; `--scene tumble` is the physics test scene. `--headless` makes the bot play the dungeon; `--bot` does the same in a window. In the enclosed dungeon (2026-12-11) the bot starts on the field, reaches the gold after 970 ticks and finishes a lap after about 2150, so one lap fits in the 3600-tick check. Its circuit does not use the shaft or the steps passage; I checked those once with the throwaway program.
- `check` ends with a render check for each scene in `RENDER_CHECKS` (dungeon at 520 frames, which is the pit room opened up against the dark; tumble at 240), 640x360 with validation on, compared by `tools/compare_images.py` with `tests/render/<scene>.png` (a pixel differs if a channel is off by more than 24; fewer than 0.1% may differ). The frame is left in the build directory as `render-check-<scene>.png`. It needs a Vulkan 1.3 device and the validation layers; `ERSATSZ_SKIP_RENDER_CHECK=1` skips it. Under asan it runs with leak detection off, because the driver and loader leak at exit.
- Since 2026-12-11 F12 in the windowed client saves the frame on screen as the next unused `screenshots/ersatsz-NNNN.png` under the folder it was started from (ignored by git) and prints the path. That is how the user can show me their own view: ask them to press it and tell me the file, then Read it. I cannot press keys; I tested it once by pushing the key event from temporary code.
- To reproduce a camera-dependent glitch from the user's screenshots: temporarily, in `DungeonStage::tick`, stop feeding the bot's input after a chosen tick (step the partition with an empty input), set `camera_.yaw/pitch/distance` by tick, and slow `kChangeStep`; render a run of frames; restore. Worked on 2026-12-12 for a transition pop.
- `ersatsz --viewcheck N [--size WxH] [--gpu NAME]` checks how dungeons are shown against the written rule, N random cameras per dungeon; exit 0 if all pictures are right; wrong pictures are saved under `screenshots/` with the wrong pixels marked. Use the release build: 1000 per dungeon at 480x270 takes about three minutes. It is not yet part of `build.py check`. Under asan run it with `ASAN_OPTIONS=detect_leaks=0`, as the render check does: the Vulkan loader's own allocations are reported as leaks otherwise. Temporary scripts that drive the character or set the camera for a repro (`repro2.py`, `repro4.py`) lived in the session scratchpad and are gone; the technique is the next item.
- The headless client always uses the stage's default camera. To look from another angle I temporarily edited `camera_.yaw` and `camera_.pitch` in `src/client/dungeon_stage.cpp` and restored them; a steep camera from the west and a low one that ends up inside the rock were the views that exposed cutaway bugs.
- On the x86-64 Linux machine (AMD Radeon 8060S, RADV) the check passes in debug, release and asan, and the software device stays within the comparison's tolerance (for the dungeon, no pixel over it; largest channel difference 18 of the 24 allowed). A windowed run of 180 frames was validation-clean there. Running from my session prints harmless "Authorization required" lines from X.

**What has run where**
- ARM Mac, where the engine was started: everything above, with Homebrew LLVM 23. Rosetta is absent, so nothing x86 ran there.
- x86-64 Linux: only in CI, as root inside the Steam Runtime 4 SDK container. The user was moving development to this machine on 2026-12-11. A build directly on that host, or as a normal user in a development container, had never been run, and the client had never been run on Linux at all. `build.py` needs LLVM 23 where `find_toolchain` looks (`/usr/lib/llvm-23`, `clang++-23` or `clang++` on the path, or `ERSATSZ_LLVM`), a `libc++.a` under that installation's `lib`, and uv. `tools/linux-setup.sh` installs LLVM and uv on Debian 13 or the SDK image; outside that image SDL also needs its usual X11 and Wayland development packages.
- The renderer has never run on macOS (it would need MoltenVK) or Windows, but the user reported that CI passed with the render check on 2026-12-11 (`tools/linux-setup.sh` installs `mesa-vulkan-drivers` and `vulkan-validationlayers` for it).
- Windows: the code paths in `build.py` have never been executed.
- Keyboard and gamepad control of the dungeon has never been exercised: I cannot press keys, and no gamepad was attached. Only the bot's inputs and the no-input path have run.
- Say which of these a result comes from; do not claim cross-platform results that were not run.

**CI**
- The remote is a self-hosted Forgejo at https://forge.ersatsz.com with one runner on the x86-64 Linux machine (label `docker`; the user believes it uses podman). `.forgejo/workflows/ci.yml` runs in the Steam Runtime 4 SDK image, installs LLVM and uv with `tools/linux-setup.sh`, then checks formatting, builds, lints, runs `build.py check` in three configurations, and on pushes to main publishes a rolling `latest` release with `tools/publish_release.py`. The image has no Node.js, so the steps are plain commands, not ready-made actions.
- The first run passed on 2026-12-11 in about 70 seconds, and x86 printed the same checksum as the ARM Mac.
- I have no API token, so I cannot see CI results. The user saves the log as `ci.log` in the repository root (ignored by git) or pastes failing output.
- For the CI bring-up the user had me push to main. That was for that task; ask before pushing otherwise.

**Other**
- `vendor/SDL` is SDL's source, fetched by `build.py` and ignored by git. It contains SDL's own `CLAUDE.md` and `AGENTS.md`; they are third-party files, not instructions for this project.

See [[engine-direction]].
