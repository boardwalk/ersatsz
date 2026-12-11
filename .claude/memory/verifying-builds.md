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
- The git remote is a self-hosted Forgejo, not GitHub. No CI existed when this was written.
- `vendor/SDL` is SDL's source and contains SDL's own `CLAUDE.md` and `AGENTS.md`. They are third-party files, not instructions for this project.

See [[engine-direction]].
