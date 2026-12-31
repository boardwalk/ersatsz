"""The compiler: LLVM at a pinned version, for this machine and for Windows."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
from dataclasses import dataclass
from pathlib import Path

from tools.common import BUILD, Target, fail
from tools.libraries import fetch

# Every machine builds with this major version of Clang, so that warnings and generated
# code are the same everywhere.
LLVM_MAJOR = 23

# Windows programs are built on Linux with llvm-mingw. One release has Clang at
# LLVM_MAJOR for x86_64-w64-mingw32, mingw-w64's headers and import libraries, the UCRT
# and libc++. It is downloaded into build/tools.
LLVM_MINGW_VERSION = "20261215"
LLVM_MINGW_BUILD = "ucrt-ubuntu-22.04-x86_64"
LLVM_MINGW_SHA256 = "7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be"

# The oldest macOS that the game runs on. Its Vulkan driver, KosmicKrisp, needs Metal 4.
MACOS_OLDEST = "26.0"


@dataclass(frozen=True)
class Toolchain:
    root: Path  # The LLVM installation, with its tools in root/bin.
    # The prefix of the compiler's name when building for another system, as in
    # x86_64-w64-mingw32-clang++.
    triple: str = ""

    def find_tool(self, name: str) -> Path:
        return self.root / "bin" / (name)

    def find_compiler(self, name: str) -> Path:
        return self.find_tool(f"{self.triple}-{name}" if self.triple else name)


def read_clang_major(clangxx: Path) -> int | None:
    try:
        out = subprocess.run([clangxx, "--version"], capture_output=True, text=True).stdout
    except OSError:
        return None
    match = re.search(r"clang version (\d+)\.", out)
    return int(match.group(1)) if match else None


def read_compiler_version(toolchain: Toolchain) -> str:
    """Return the compiler's full version, with the commit it was built from."""
    return subprocess.run(
        [toolchain.find_compiler("clang++"), "--version"], capture_output=True, text=True, check=True
    ).stdout


def find_toolchain() -> Toolchain:
    """Find LLVM at the pinned major version, or stop with instructions."""
    candidates: list[Path] = []
    if override := os.environ.get("ERSATSZ_LLVM"):
        candidates.append(Path(override))
    candidates += [
        Path(f"/opt/homebrew/opt/llvm@{LLVM_MAJOR}"),
        Path(f"/usr/lib/llvm-{LLVM_MAJOR}"),
    ]
    for name in (f"clang++-{LLVM_MAJOR}", "clang++"):
        if found := shutil.which(name):
            candidates.append(Path(found).resolve().parent.parent)

    seen = []
    for root in candidates:
        toolchain = Toolchain(root)
        major = read_clang_major(toolchain.find_tool("clang++"))
        if major == LLVM_MAJOR:
            return toolchain
        if major is not None:
            seen.append(f"  {root} has Clang {major}")
    fail(
        f"LLVM {LLVM_MAJOR} not found. Install it (macOS: brew install llvm@{LLVM_MAJOR}; "
        f"Linux: apt.llvm.org), or set ERSATSZ_LLVM to its install directory.\n" + "\n".join(seen)
    )


def fetch_cross_toolchain(target: Target) -> Toolchain:
    """Download llvm-mingw, which builds Windows programs on Linux."""
    name = f"llvm-mingw-{LLVM_MINGW_VERSION}-{LLVM_MINGW_BUILD}"
    url = f"https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_MINGW_VERSION}/{name}.tar.xz"
    dest = BUILD / "tools" / name
    triple = f"{target.arch}-w64-mingw32"
    fetch(name, url, LLVM_MINGW_SHA256, dest, f"bin/{triple}-clang++")
    toolchain = Toolchain(dest, triple)
    major = read_clang_major(toolchain.find_compiler("clang++"))
    if major != LLVM_MAJOR:
        fail(f"{name} has Clang {major}, not {LLVM_MAJOR}; see LLVM_MINGW_VERSION in tools/toolchain.py")
    return toolchain


def get_standard_library_args(toolchain: Toolchain, target: Target) -> list[str]:
    """Return the arguments that link the C++ standard library."""
    if target.os == "windows":
        # Link libc++, its unwinder and the threads library statically, so that a
        # program needs only what Windows has.
        return ["-static"]
    # Link LLVM's own libc++ statically, so that a program only depends on the system's
    # C library. By default, Clang on macOS combines LLVM's headers with the system's
    # older libc++, and on Linux its programs need a libc++ that players do not have.
    for lib_dir in (toolchain.root / "lib" / "c++", toolchain.root / "lib"):
        if (lib_dir / "libc++.a").exists():
            args = ["-nostdlib++", str(lib_dir / "libc++.a"), str(lib_dir / "libc++abi.a")]
            if target.os == "linux":
                # -nostdlib++ also removes the maths library, which libc++ needs.
                args += ["-lm", "-fuse-ld=lld"]
            if target.os == "macos":
                # Export nothing. Otherwise the program also exports its own libc++, partly
                # as weak symbols, and the loader combines those with the system's libc++.
                # Streams then use both, and freeing them crashes.
                args.append("-Wl,-no_exported_symbols")
            return args
    fail(f"libc++.a not found under {toolchain.root / 'lib'}")
