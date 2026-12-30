"""Tries a package, as `build.py package` does after making it."""

from __future__ import annotations

import os
import subprocess
import tempfile
from pathlib import Path

from tools.common import CACHE, fail
from tools.publish_steam import unpack_package


def check_package(archive: Path) -> None:
    """Unpack a package as players get it, and run its game for a moment. In the repository,
    the game would find files that a package may lack."""
    if os.environ.get("ERSATSZ_SKIP_RENDER_CHECK"):
        print("the package was not started: ERSATSZ_SKIP_RENDER_CHECK is set")
        return
    environment = dict(os.environ)
    if CACHE is not None:
        # The game downloads its large files, which should happen once and not in every run.
        environment["XDG_CACHE_HOME"] = str(CACHE)
    with tempfile.TemporaryDirectory(prefix="ersatsz-package-") as folder:
        content = unpack_package(archive, Path(folder) / "unpacked")
        app = content / "ersatsz.app" / "Contents" / "MacOS"
        program = (app if app.exists() else content) / "ersatsz"
        command = [str(program), "--headless", "--scene", "made", "--frames", "10", "--keep", "-"]
        result = subprocess.run(command, cwd=folder, env=environment)
        if result.returncode != 0:
            fail(f"the packaged game does not run (exit code {result.returncode})")
    print("the packaged game runs")
