"""Build glue for ersatsz.

    uv run build.py                      build everything (debug)
    uv run build.py --config release     debug, release, asan or tsan
    uv run build.py run client           build, then run a program
    uv run build.py run headless -- 600  arguments after "--" go to the program
    uv run build.py check                build, then verify the simulation's checksum
    uv run build.py package              build release and archive it into build/dist/
    uv run build.py lint                 clang-tidy over src/
    uv run build.py format               clang-format src/ in place (--check only reports)
    uv run build.py clean                delete build/

Each build finds the pinned LLVM, builds SDL from vendor/SDL through SDL's own
CMake build, writes a Ninja file covering everything under src/, and runs Ninja.
uv supplies Python, Ninja and CMake at the versions in uv.lock; LLVM is the one
tool that has to be installed on the machine.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SRC = ROOT / "src"
BUILD = ROOT / "build"

# --- Pins ---------------------------------------------------------------------

# Every machine builds with this major version of Clang, so that warnings,
# code generation and anything else that could make two builds disagree match.
LLVM_MAJOR = 23

# Fetched into vendor/SDL when that directory is missing. Once it exists it is
# used as it is, so it can be patched in place. To move to another release,
# delete vendor/SDL and change these two lines.
SDL_VERSION = "3.4.22"
SDL_SHA256 = "60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427"
SDL_DIR = ROOT / "vendor" / "SDL"

# The simulation's checksum after CHECK_TICKS ticks, as `build.py check` expects
# it. Every machine and every configuration has to print this value: it was
# recorded on an ARM Mac, and CI checks it on x86 Linux. When the simulation is
# changed on purpose, run the check and copy the new value here.
CHECK_TICKS = 100_000
CHECK_CHECKSUM = "3989e5e298947377"

# --- What gets built ----------------------------------------------------------


@dataclass(frozen=True)
class Module:
    """One directory under src/. Its .cpp files are found by globbing."""

    name: str
    # Name of the executable to link, or None if the module is only linked into others.
    program: str | None = None
    # Modules whose object files are linked into this program.
    uses: tuple[str, ...] = ()
    # Only modules that ask for SDL can see its headers. The simulation must never ask.
    sdl: bool = False


MODULES = [
    Module("sim"),
    Module("headless", program="ersatsz-headless", uses=("sim",)),
    Module("client", program="ersatsz", uses=("sim",), sdl=True),
]

# --- Flags --------------------------------------------------------------------

WARNINGS = [
    "-Wall",
    "-Wextra",
    "-Wpedantic",
    "-Wconversion",
    "-Wsign-conversion",
    "-Wdouble-promotion",
    "-Wshadow",
    "-Wold-style-cast",
    "-Wcast-qual",
    "-Wundef",
    "-Wimplicit-fallthrough",
    "-Werror",
]

# The simulation has to produce the same bits on every machine. These apply to
# all of our code, not only src/sim, because an inline function from a sim
# header is compiled with the flags of whichever file includes it.
#   -ffp-contract=off  never fuse a*b+c into one instruction. ARM would, x86
#                      usually would not, and the two round differently.
#   -fno-fast-math     never reorder or approximate floating-point arithmetic.
DETERMINISM = ["-ffp-contract=off", "-fno-fast-math"]

CONFIGS = {
    "debug": ["-O0", "-g"],
    "release": ["-O2", "-g", "-DNDEBUG"],
    "asan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
             "-fno-sanitize-recover=all"],
    "tsan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=thread"],
}
SANITIZER_PREFIX = "-fsanitize="

# --- Target and toolchain -----------------------------------------------------


@dataclass(frozen=True)
class Target:
    """The machine the output runs on. Everything below takes one of these
    instead of asking what it is running on, so that cross-compiling can be
    added later. Today the only target offered is the host."""

    os: str  # "macos", "linux" or "windows"
    arch: str  # "arm64" or "x86_64"

    @property
    def name(self) -> str:
        return f"{self.os}-{self.arch}"

    @property
    def exe_suffix(self) -> str:
        return ".exe" if self.os == "windows" else ""


def host_target() -> Target:
    systems = {"Darwin": "macos", "Linux": "linux", "Windows": "windows"}
    machines = {"arm64": "arm64", "aarch64": "arm64", "x86_64": "x86_64", "AMD64": "x86_64"}
    try:
        return Target(systems[platform.system()], machines[platform.machine()])
    except KeyError:
        fail(f"unsupported host: {platform.system()} {platform.machine()}")


@dataclass(frozen=True)
class Toolchain:
    root: Path  # the LLVM installation; tools are in root/bin

    def tool(self, name: str) -> Path:
        return self.root / "bin" / (name + (".exe" if os.name == "nt" else ""))


def clang_major(clangxx: Path) -> int | None:
    try:
        out = subprocess.run([clangxx, "--version"], capture_output=True, text=True).stdout
    except OSError:
        return None
    match = re.search(r"clang version (\d+)\.", out)
    return int(match.group(1)) if match else None


def find_toolchain() -> Toolchain:
    """Locate LLVM at the pinned major version, or stop with instructions."""
    candidates: list[Path] = []
    if override := os.environ.get("ERSATSZ_LLVM"):
        candidates.append(Path(override))
    candidates += [
        Path(f"/opt/homebrew/opt/llvm@{LLVM_MAJOR}"),
        Path(f"/usr/local/opt/llvm@{LLVM_MAJOR}"),
        Path(f"/usr/lib/llvm-{LLVM_MAJOR}"),
        Path("C:/Program Files/LLVM"),
    ]
    for name in (f"clang++-{LLVM_MAJOR}", "clang++"):
        if found := shutil.which(name):
            candidates.append(Path(found).resolve().parent.parent)

    seen = []
    for root in candidates:
        toolchain = Toolchain(root)
        major = clang_major(toolchain.tool("clang++"))
        if major == LLVM_MAJOR:
            return toolchain
        if major is not None:
            seen.append(f"  {root} has Clang {major}")
    fail(
        f"LLVM {LLVM_MAJOR} not found. Install it (macOS: brew install llvm@{LLVM_MAJOR}; "
        f"Linux: apt.llvm.org; Windows: the LLVM {LLVM_MAJOR} installer), or set ERSATSZ_LLVM "
        f"to its install directory.\n" + "\n".join(seen)
    )


def standard_library_link_args(toolchain: Toolchain, target: Target) -> list[str]:
    """How programs get the C++ standard library."""
    if target.os == "windows":
        return ["-fuse-ld=lld"]
    # Link LLVM's own libc++ statically. Left alone, Clang on macOS pairs LLVM's
    # headers with the system's older libc++, and on Linux it produces programs
    # that need a libc++ players do not have. This way a program depends only
    # on the system's C library.
    for lib_dir in (toolchain.root / "lib" / "c++", toolchain.root / "lib"):
        if (lib_dir / "libc++.a").exists():
            args = ["-nostdlib++", str(lib_dir / "libc++.a"), str(lib_dir / "libc++abi.a")]
            if target.os == "linux":
                # -nostdlib++ also drops the maths library, which libc++ needs.
                args += ["-lm", "-fuse-ld=lld"]
            return args
    fail(f"libc++.a not found under {toolchain.root / 'lib'}")


# --- SDL ----------------------------------------------------------------------


@dataclass(frozen=True)
class Sdl:
    include_dir: Path
    library: Path
    link_args: list[str]


def fetch_sdl() -> None:
    if (SDL_DIR / "CMakeLists.txt").exists():
        return
    name = f"SDL3-{SDL_VERSION}"
    url = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/{name}.tar.gz"
    downloads = BUILD / "downloads"
    downloads.mkdir(parents=True, exist_ok=True)
    archive = downloads / f"{name}.tar.gz"
    if not archive.exists():
        print(f"Fetching {url}")
        urllib.request.urlretrieve(url, archive)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if digest != SDL_SHA256:
        archive.unlink()
        fail(f"{name}.tar.gz has SHA-256 {digest}, expected {SDL_SHA256}")
    unpacked = downloads / "unpacked"
    shutil.rmtree(unpacked, ignore_errors=True)
    with tarfile.open(archive) as tar:
        tar.extractall(unpacked, filter="data")
    SDL_DIR.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(unpacked / name, SDL_DIR)
    shutil.rmtree(unpacked)


def build_sdl(toolchain: Toolchain, target: Target) -> Sdl:
    """Build SDL as a static library and install it under build/deps.

    SDL's own Ninja build decides what is out of date, so an edit anywhere in
    vendor/SDL is picked up by the next build."""
    fetch_sdl()
    work = BUILD / "deps" / target.name / "sdl"
    build_dir = work / "build"
    prefix = work / "install"
    ninja = require_tool("ninja")
    cmake = require_tool("cmake")

    configure = [
        cmake, "-S", str(SDL_DIR), "-B", str(build_dir), "-G", "Ninja",
        f"-DCMAKE_MAKE_PROGRAM={ninja}",
        f"-DCMAKE_C_COMPILER={toolchain.tool('clang')}",
        f"-DCMAKE_CXX_COMPILER={toolchain.tool('clang++')}",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        f"-DCMAKE_INSTALL_PREFIX={prefix}",
        "-DSDL_SHARED=OFF", "-DSDL_STATIC=ON",
        "-DSDL_TEST_LIBRARY=OFF", "-DSDL_TESTS=OFF", "-DSDL_EXAMPLES=OFF",
    ]  # fmt: skip
    if target.os == "macos":
        configure.append(f"-DCMAKE_OBJC_COMPILER={toolchain.tool('clang')}")
    configured_with = work / "configure-args.txt"
    wanted = "\n".join(configure)
    if (
        not (build_dir / "build.ninja").exists()
        or not configured_with.exists()
        or configured_with.read_text() != wanted
    ):
        print("Configuring SDL")
        run(configure, quiet=True)
        configured_with.write_text(wanted)

    def built_libraries() -> list[Path]:
        return [p for p in build_dir.iterdir() if p.suffix in (".a", ".lib") and "SDL3" in p.name]

    if not built_libraries():
        print("Building SDL (the first build takes about a minute)")
        run([ninja, "-C", str(build_dir)])
    else:
        # Usually there is nothing to do, so stay quiet unless SDL really compiled something.
        result = subprocess.run([ninja, "-C", str(build_dir)], capture_output=True, text=True)
        steps = [line for line in result.stdout.splitlines()
                 if line.startswith("[") and "Re-checking globbed directories" not in line]
        if result.returncode != 0 or steps:
            print("Building SDL\n" + result.stdout + result.stderr, end="")
        if result.returncode != 0:
            sys.exit(result.returncode)

    installed = work / "installed.stamp"
    built = built_libraries()
    if not built:
        fail(f"SDL built no static library in {build_dir}")
    if not installed.exists() or installed.stat().st_mtime < built[0].stat().st_mtime:
        run([cmake, "--install", str(build_dir)], quiet=True)
        installed.touch()

    # SDL is static, so the system libraries and frameworks it needs are ours to
    # link. Its pkg-config file lists them; SDL itself is linked by path instead.
    pc = read_pkgconfig(prefix / "lib" / "pkgconfig" / "sdl3.pc")
    library = prefix / "lib" / built[0].name
    listed = shlex.split(pc.get("Libs", "") + " " + pc.get("Libs.private", ""))
    system_libs = [arg for arg in listed if arg != "-lSDL3" and not arg.startswith("-L")]
    return Sdl(
        include_dir=prefix / "include",
        library=library,
        link_args=[str(library), *system_libs],
    )


def read_pkgconfig(path: Path) -> dict[str, str]:
    """The fields of a pkg-config file, with its ${variables} expanded."""
    variables = {"pcfiledir": str(path.parent)}
    fields: dict[str, str] = {}

    def expand(value: str) -> str:
        return re.sub(r"\$\{(\w+)\}", lambda m: variables.get(m.group(1), ""), value)

    for line in path.read_text().splitlines():
        if match := re.match(r"^(\w+)=(.*)$", line):
            variables[match.group(1)] = expand(match.group(2).strip())
        elif match := re.match(r"^([\w.]+):(.*)$", line):
            fields[match.group(1)] = expand(match.group(2).strip())
    return fields


# --- Ninja --------------------------------------------------------------------


def ninja_path(path: Path) -> str:
    """A path as Ninja wants it in a build line: relative to the repository, escaped."""
    text = path.relative_to(ROOT).as_posix() if path.is_relative_to(ROOT) else path.as_posix()
    return text.replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


def shell_join(args: list[str]) -> str:
    joined = subprocess.list2cmdline(args) if os.name == "nt" else shlex.join(args)
    return joined.replace("$", "$$")


@dataclass(frozen=True)
class Plan:
    """Where one configuration is built and what it produces."""

    out_dir: Path
    ninja_file: Path
    programs: dict[str, Path]  # module name -> executable


def write_ninja(toolchain: Toolchain, target: Target, config: str, sdl: Sdl) -> Plan:
    out_dir = BUILD / f"{target.name}-{config}"
    config_flags = CONFIGS[config]
    compile_flags = ["-std=c++20", "-fdiagnostics-color=always", f"-I{SRC.relative_to(ROOT)}"]
    compile_flags += WARNINGS + DETERMINISM + config_flags
    if target.os == "linux":
        compile_flags.append("-stdlib=libc++")
    link_flags = [flag for flag in config_flags if flag.startswith(SANITIZER_PREFIX)]
    if target.os == "macos":
        link_flags.append("-Wl,-dead_strip")
    link_flags += standard_library_link_args(toolchain, target)

    lines = [
        "# Generated by build.py. Do not edit; run `uv run build.py` instead.",
        "ninja_required_version = 1.11",
        f"builddir = {ninja_path(out_dir)}",
        f"cxx = {shell_join([str(toolchain.tool('clang++'))])}",
        "",
        "rule cxx",
        "  command = $cxx $flags -MD -MF $out.d -c $in -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = CXX $in",
        "",
        "rule link",
        "  command = $cxx $in $libs -o $out",
        "  description = LINK $out",
        "",
    ]

    objects: dict[str, list[Path]] = {}
    for module in MODULES:
        sources = sorted((SRC / module.name).rglob("*.cpp"))
        if not sources:
            fail(f"src/{module.name} has no .cpp files")
        flags = list(compile_flags)
        if module.sdl:
            flags += ["-isystem", str(sdl.include_dir)]
        objects[module.name] = []
        for source in sources:
            obj = (out_dir / "obj" / source.relative_to(SRC)).with_suffix(".o")
            objects[module.name].append(obj)
            lines += [
                f"build {ninja_path(obj)}: cxx {ninja_path(source)}",
                f"  flags = {shell_join(flags)}",
            ]
    lines.append("")

    programs: dict[str, Path] = {}
    for module in MODULES:
        if module.program is None:
            continue
        exe = out_dir / "bin" / (module.program + target.exe_suffix)
        programs[module.name] = exe
        inputs = [obj for name in (module.name, *module.uses) for obj in objects[name]]
        libs = list(link_flags)
        line = f"build {ninja_path(exe)}: link {' '.join(map(ninja_path, inputs))}"
        if module.sdl:
            line += f" | {ninja_path(sdl.library)}"
            libs = sdl.link_args + libs
        lines += [line, f"  libs = {shell_join(libs)}"]
    lines += ["", "default " + " ".join(ninja_path(exe) for exe in programs.values()), ""]

    ninja_file = out_dir / "build.ninja"
    write_if_changed(ninja_file, "\n".join(lines))

    # The compilation database is what clangd and clang-tidy read.
    database = subprocess.run(
        [require_tool("ninja"), "-f", str(ninja_file), "-t", "compdb", "cxx"],
        cwd=ROOT, capture_output=True, text=True, check=True,
    ).stdout  # fmt: skip
    write_if_changed(out_dir / "compile_commands.json", database)
    write_if_changed(ROOT / "compile_commands.json", database)
    return Plan(out_dir, ninja_file, programs)


# --- Commands -----------------------------------------------------------------


def prepare(config: str) -> tuple[Toolchain, Plan]:
    target = host_target()
    toolchain = find_toolchain()
    sdl = build_sdl(toolchain, target)
    return toolchain, write_ninja(toolchain, target, config, sdl)


def command_build(args: argparse.Namespace) -> Plan:
    _, plan = prepare(args.config)
    run([require_tool("ninja"), "-f", str(plan.ninja_file)])
    return plan


def command_run(args: argparse.Namespace) -> None:
    plan = command_build(args)
    program_args = args.args[1:] if args.args[:1] == ["--"] else args.args
    sys.exit(subprocess.run([plan.programs[args.program], *program_args]).returncode)


def command_check(args: argparse.Namespace) -> None:
    plan = command_build(args)
    result = subprocess.run(
        [plan.programs["headless"], str(CHECK_TICKS)], capture_output=True, text=True
    )
    print(result.stdout + result.stderr, end="")
    match = re.search(r"checksum ([0-9a-f]{16})", result.stdout)
    if result.returncode != 0 or match is None:
        fail(f"the headless program failed (exit code {result.returncode})")
    if match.group(1) != CHECK_CHECKSUM:
        fail(
            f"checksum is {match.group(1)}, expected {CHECK_CHECKSUM}. This machine's "
            f"simulation disagrees with the recorded one; see CHECK_CHECKSUM in build.py."
        )
    print(f"checksum matches ({args.config})")


def command_package(args: argparse.Namespace) -> None:
    """Archive the release programs as build/dist/ersatsz-<target>.tar.gz."""
    args.config = "release"
    plan = command_build(args)
    name = f"ersatsz-{host_target().name}"
    archive = BUILD / "dist" / f"{name}.tar.gz"
    archive.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive, "w:gz") as tar:
        for program in plan.programs.values():
            tar.add(program, arcname=f"{name}/{program.name}")
    print(f"wrote {archive.relative_to(ROOT)}")


def source_files(*suffixes: str) -> list[Path]:
    return sorted(p for p in SRC.rglob("*") if p.suffix in suffixes)


def command_lint(args: argparse.Namespace) -> None:
    toolchain, plan = prepare(args.config)
    tidy = str(toolchain.tool("clang-tidy"))

    def check(source: Path) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [tidy, "--quiet", "-p", str(plan.out_dir), str(source)],
            cwd=ROOT, capture_output=True, text=True,
        )  # fmt: skip

    failed = 0
    with concurrent.futures.ThreadPoolExecutor() as pool:
        for source, result in zip(sources := source_files(".cpp"), pool.map(check, sources)):
            if result.returncode != 0 or result.stdout.strip():
                failed += 1
                print(result.stdout + result.stderr, end="")
    if failed:
        fail(f"clang-tidy: problems in {failed} of {len(sources)} files")
    print(f"clang-tidy: {len(sources)} files clean")


def command_format(args: argparse.Namespace) -> None:
    toolchain = find_toolchain()
    mode = ["--dry-run", "--Werror"] if args.check else ["-i"]
    files = [str(path) for path in source_files(".cpp", ".h")]
    run([str(toolchain.tool("clang-format")), *mode, *files])


def command_clean(_: argparse.Namespace) -> None:
    shutil.rmtree(BUILD, ignore_errors=True)
    (ROOT / "compile_commands.json").unlink(missing_ok=True)


# --- Helpers ------------------------------------------------------------------


def fail(message: str) -> None:
    sys.exit(f"build.py: {message}")


def require_tool(name: str) -> str:
    if found := shutil.which(name):
        return found
    fail(f"{name} not found. Run this script through uv: uv run build.py")


def run(command: list[str], quiet: bool = False) -> None:
    """Run a command from the repository root; stop the build if it fails."""
    result = subprocess.run(command, cwd=ROOT, capture_output=quiet, text=True)
    if result.returncode != 0:
        if quiet:
            print(result.stdout + result.stderr, end="")
        sys.exit(result.returncode)


def write_if_changed(path: Path, text: str) -> None:
    if path.exists() and path.read_text() == text:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def main() -> None:
    # When output goes to a file or a CI log, keep our messages in order with
    # those of the tools we run instead of holding them back until exit.
    sys.stdout.reconfigure(line_buffering=True)
    parser = argparse.ArgumentParser(description="Build ersatsz.")
    parser.add_argument("--config", choices=list(CONFIGS), default="debug")
    commands = parser.add_subparsers(dest="command")
    commands.add_parser("build", help="build everything (the default)")
    run_parser = commands.add_parser("run", help="build, then run a program")
    run_parser.add_argument("program", choices=[m.name for m in MODULES if m.program])
    run_parser.add_argument("args", nargs=argparse.REMAINDER)
    commands.add_parser("check", help="build, then verify the simulation's checksum")
    commands.add_parser("package", help="build release and archive it into build/dist/")
    commands.add_parser("lint", help="run clang-tidy over src/")
    format_parser = commands.add_parser("format", help="run clang-format over src/")
    format_parser.add_argument("--check", action="store_true", help="report, do not rewrite")
    commands.add_parser("clean", help="delete build/")
    args = parser.parse_args()

    handlers = {
        None: command_build,
        "build": command_build,
        "run": command_run,
        "check": command_check,
        "package": command_package,
        "lint": command_lint,
        "format": command_format,
        "clean": command_clean,
    }
    handlers[args.command](args)


if __name__ == "__main__":
    main()
