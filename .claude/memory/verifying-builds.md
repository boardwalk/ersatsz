---
name: verifying-builds
description: How to build, run and check ersatsz without a human, what has been verified on which machine, and how CI results reach me
metadata:
  type: reference
---

As of 2026-12-11.

**Commands** (the docstring at the top of `build.py` is the reference)
- `uv run build.py` builds everything; `--config debug|release|asan|tsan` picks a configuration.
- `uv run build.py check` runs the headless program and compares its state checksum with `CHECK_CHECKSUM` in `build.py`. Every machine and configuration must agree. Update the constant whenever the simulation changes on purpose.
- `check` also runs `ersatsz-scriptcheck` (src/scriptcheck: a Luau script doing double and vector arithmetic) against `SCRIPT_CHECKSUM`. `ersatsz-scriptcheck --dump` prints every value, for diffing two machines. The value was recorded on x86-64 Linux on 2026-12-11 and matched debug, release and asan there; I also checked every value once against exact rational arithmetic with a throwaway Python script (not in the repository). It has not been run on ARM or Windows.
- `check` also runs `ersatsz-physicscheck` (src/physicscheck: a Jolt scene stepped as a reference run, with rollback and restore-into-a-new-world runs compared against it tick by tick) against `PHYSICS_CHECKSUM`. Recorded on x86-64 Linux on 2026-12-11; matched debug, release, asan and tsan there. Not run on ARM or Windows.
- `LIBRARIES` in `build.py` lists the third-party code our Ninja file compiles itself (Luau, Jolt). A library is only compiled when a program uses it.
- `uv run build.py lint`, `uv run build.py format --check`, `uv run build.py package`.

**Looking at the client unattended** (changed 2026-12-11 with the Vulkan renderer)
- `ersatsz --headless --frames N --screenshot FILE.png` draws off screen, one tick per frame, and saves the last frame as a PNG that can be read directly. `--size WxH`, `--validate` (fail on any Vulkan validation message) and `--gpu NAME` (e.g. `llvmpipe` for Mesa's software device) are the other options. No window or display is needed.
- `check` ends with a render check: 240 frames at 640x360 with validation on, compared by `tools/compare_images.py` with `tests/render/tumble.png` (a pixel differs if a channel is off by more than 24; fewer than 0.1% may differ). It needs a Vulkan 1.3 device and the validation layers; `ERSATSZ_SKIP_RENDER_CHECK=1` skips it. Under asan it runs with leak detection off, because the driver and loader leak at exit.
- On the x86-64 Linux machine (AMD Radeon 8060S, RADV) the check passes in debug, release and asan, and the software device differs from the GPU in 1 pixel. A windowed run of 180 frames was validation-clean there. Running from my session prints harmless "Authorization required" lines from X.

**What has run where**
- ARM Mac, where the engine was started: everything above, with Homebrew LLVM 23. Rosetta is absent, so nothing x86 ran there.
- x86-64 Linux: only in CI, as root inside the Steam Runtime 4 SDK container. The user was moving development to this machine on 2026-12-11. A build directly on that host, or as a normal user in a development container, had never been run, and the client had never been run on Linux at all. `build.py` needs LLVM 23 where `find_toolchain` looks (`/usr/lib/llvm-23`, `clang++-23` or `clang++` on the path, or `ERSATSZ_LLVM`), a `libc++.a` under that installation's `lib`, and uv. `tools/linux-setup.sh` installs LLVM and uv on Debian 13 or the SDK image; outside that image SDL also needs its usual X11 and Wayland development packages.
- The renderer has never run on macOS (it would need MoltenVK) or Windows, and never in CI: `tools/linux-setup.sh` now installs `mesa-vulkan-drivers` and `vulkan-validationlayers` for it, which is untested as of 2026-12-11.
- Windows: the code paths in `build.py` have never been executed.
- Say which of these a result comes from; do not claim cross-platform results that were not run.

**CI**
- The remote is a self-hosted Forgejo at https://forge.ersatsz.com with one runner on the x86-64 Linux machine (label `docker`; the user believes it uses podman). `.forgejo/workflows/ci.yml` runs in the Steam Runtime 4 SDK image, installs LLVM and uv with `tools/linux-setup.sh`, then checks formatting, builds, lints, runs `build.py check` in three configurations, and on pushes to main publishes a rolling `latest` release with `tools/publish_release.py`. The image has no Node.js, so the steps are plain commands, not ready-made actions.
- The first run passed on 2026-12-11 in about 70 seconds, and x86 printed the same checksum as the ARM Mac.
- I have no API token, so I cannot see CI results. The user saves the log as `ci.log` in the repository root (ignored by git) or pastes failing output.
- For the CI bring-up the user had me push to main. That was for that task; ask before pushing otherwise.

**Other**
- `vendor/SDL` is SDL's source, fetched by `build.py` and ignored by git. It contains SDL's own `CLAUDE.md` and `AGENTS.md`; they are third-party files, not instructions for this project.

See [[engine-direction]].
