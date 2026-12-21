---
name: python-dependencies
description: Python libraries for tools/ are declared once in pyproject.toml, never per script (user's decision 2026-12-21)
metadata:
  type: feedback
---

Every library a Python script under `tools/` uses is a dependency in `pyproject.toml` (with `uv.lock`), added with `uv add`; scripts carry no `# /// script` block of their own, and `build.py` runs them with its own interpreter (`sys.executable`). Since 2026-12-21: numpy, pillow and scipy, beside cmake and ninja.

**Why:** the user, 2026-12-21: "I foresee generating a lot of assets with python and we ought to just declare what we'll need globally." I had proposed per-script declarations, following `seed_sheet.py`; they chose one place instead.

**How to apply:** a new Python tool or a new library for one goes into `pyproject.toml`; prefer a library over hand-written file-format code in Python (see [[project-overview]]).
