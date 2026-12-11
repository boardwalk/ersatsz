---
name: verifying-builds
description: How to build, run and check ersatsz on the user's Mac without a human, and what cannot be verified there
metadata:
  type: reference
---

As of 2026-12-11 (the engine skeleton):

- Build and run through uv: `uv run build.py` (configs: `--config debug|release|asan|tsan`), `uv run build.py run headless -- <ticks>`, `uv run build.py lint`, `uv run build.py format --check`. The docstring at the top of `build.py` is the reference.
- The headless program prints a state checksum. The same tick count must give the same checksum in every config; that is the determinism check available today.
- The client takes `--frames N --screenshot FILE.bmp`, so it can be run and inspected unattended: convert with `sips -s format png FILE.bmp --out FILE.png`, then read the PNG.
- This machine is an ARM Mac with Homebrew LLVM 23 at `/opt/homebrew/opt/llvm@23`. Rosetta is not installed, so nothing x86 can be run here, and the Linux and Windows paths in `build.py` had never been executed when this was written. Say so when reporting; do not claim cross-platform results.
- The git remote is a self-hosted Forgejo with one runner on an x86-64 Linux machine (the user believes it uses podman). CI is `.forgejo/workflows/ci.yml`, written 2026-12-11: it runs in the Steam Runtime 4 SDK image (Debian 13 based; no Node.js or jq, so no ready-made actions), installs LLVM and uv with `tools/linux-setup.sh`, then formats, builds, lints, runs `build.py check` in three configs, and publishes a rolling `latest` release with `tools/publish_release.py`.
- I cannot see CI results: there is no API token and the Forgejo web address is unknown (it is not https://ersatsz.com). The user chose to paste failing output back. For that CI bring-up they had me push to main; that was for that task, so ask before pushing in other contexts.
- `build.py check` compares the headless checksum with `CHECK_CHECKSUM` in `build.py`. Update that constant whenever the simulation changes on purpose.
- `vendor/SDL` is SDL's source and contains SDL's own `CLAUDE.md` and `AGENTS.md`. They are third-party files, not instructions for this project.

See [[engine-direction]].
