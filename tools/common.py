"""Used by build.py and by the parts of it in this folder: the repository's folders, the
machine that the programs run on, and running commands."""

from __future__ import annotations

import os
import platform
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "src"
BUILD = ROOT / "build"
CACHE = Path(os.environ["ERSATSZ_CACHE"]) if os.environ.get("ERSATSZ_CACHE") else None


def fail(message: str) -> None:
    sys.exit(f"build.py: {message}")


def require_tool(name: str) -> str:
    if found := shutil.which(name):
        return found
    fail(f"{name} not found. Run this script through uv: uv run build.py")


def run(command: list[str], quiet: bool = False, env: dict[str, str] | None = None) -> None:
    """Run a command in the repository's root folder, and stop if it fails."""
    result = subprocess.run(command, cwd=ROOT, capture_output=quiet, text=True, env=env)
    if result.returncode != 0:
        if quiet:
            print(result.stdout + result.stderr, end="")
        # A crashed program may not have said anything.
        print(f"{Path(command[0]).name} failed with exit code {result.returncode}", file=sys.stderr)
        sys.exit(result.returncode)


def write_if_changed(path: Path, text: str) -> None:
    if path.exists() and path.read_text() == text:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


@dataclass(frozen=True)
class Target:
    """The machine that the programs run on: this one, or Windows when building on
    Linux. The build uses this instead of checking the current machine."""

    os: str  # "macos", "linux" or "windows"
    arch: str  # "arm64" or "x86_64"

    @property
    def name(self) -> str:
        return f"{self.os}-{self.arch}"

    @property
    def exe_suffix(self) -> str:
        return ".exe" if self.os == "windows" else ""


def get_host_target() -> Target:
    systems = {"Darwin": "macos", "Linux": "linux"}
    machines = {"arm64": "arm64", "aarch64": "arm64", "x86_64": "x86_64"}
    try:
        return Target(systems[platform.system()], machines[platform.machine()])
    except KeyError:
        fail(
            f"cannot build on {platform.system()} {platform.machine()}; programs for Windows are "
            "built on Linux, with --target windows-x86_64"
        )
