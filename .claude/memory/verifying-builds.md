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

**Looking at the client unattended**
- `ersatsz --frames N --screenshot FILE.bmp` exits after N frames and saves the last one.
- With no display: `SDL_VIDEODRIVER=dummy SDL_RENDER_DRIVER=software` in the environment. Verified on the Mac only.
- Convert to PNG on any machine: `uv run --no-project --with pillow python -c "from PIL import Image; Image.open('FILE.bmp').save('FILE.png')"`, then read the PNG.

**What has run where**
- ARM Mac, where the engine was started: everything above, with Homebrew LLVM 23. Rosetta is absent, so nothing x86 ran there.
- x86-64 Linux: only in CI, as root inside the Steam Runtime 4 SDK container. The user was moving development to this machine on 2026-12-11. A build directly on that host, or as a normal user in a development container, had never been run, and the client had never been run on Linux at all. `build.py` needs LLVM 23 where `find_toolchain` looks (`/usr/lib/llvm-23`, `clang++-23` or `clang++` on the path, or `ERSATSZ_LLVM`), a `libc++.a` under that installation's `lib`, and uv. `tools/linux-setup.sh` installs LLVM and uv on Debian 13 or the SDK image; outside that image SDL also needs its usual X11 and Wayland development packages.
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
