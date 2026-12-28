"""Build script for ersatsz.

    uv run build.py                      build everything (debug)
    uv run build.py --config release     debug, release, asan, tsan or profile
    uv run build.py run client           build, then run a program
    uv run build.py run simcheck -- 600  arguments after "--" go to the program
    uv run build.py check                build, then run the checks: the programs in
                                         checks/, the types of the Luau scripts, the
                                         recorded checksums and the reference pictures
    uv run build.py package              build release and archive it in build/dist/
                                         (on a Mac this makes an app, and builds Vulkan
                                         from source the first time, for some minutes)
    uv run build.py --target windows-x86_64 package
                                         the same for Windows, built on Linux with
                                         llvm-mingw; Linux cannot run or check it
    uv run build.py publish              prepare the files that the game downloads
    uv run build.py lint                 check the C++ with clang-tidy, the scripts with
                                         Luau's type checker, and more (tools/lint.py)
    uv run build.py format               format the C++ with clang-format (--check only
                                         reports)
    uv run build.py clean                delete build/

Each build finds the pinned LLVM, builds SDL and curl in vendor/ with their own CMake
files, writes a Ninja file for our code and the other libraries in vendor/, and runs
Ninja. A pinned Slang compiler, downloaded into build/tools, compiles the shaders. The
game is in src/, and the programs for checking it and working on it are in checks/ and
tools/.

The versions of the libraries are in tools/libraries.py, and the version of LLVM is in
tools/toolchain.py.

uv supplies Python, Ninja and CMake at the versions in uv.lock. Only LLVM has to be
installed on the machine.

ERSATSZ_CACHE can name a folder that is shared between checkouts, for CI. It keeps the
downloads, the built SDL and curl, and ccache's files. Everything in it can be deleted
at any time.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import io
import json
import os
import plistlib
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile
from dataclasses import dataclass
from pathlib import Path

from tools import lint
from tools.common import (
    BUILD,
    CACHE,
    ROOT,
    SRC,
    Target,
    fail,
    get_host_target,
    require_tool,
    run,
    write_if_changed,
)
from tools.libraries import (
    FIDELITYFX_CORE,
    FIDELITYFX_DIR,
    FIDELITYFX_UPSCALER,
    FONTS,
    FONTS_DIR,
    LIBRARIES,
    Library,
    fetch_fidelityfx,
    fetch_font,
    fetch_library,
    fetch_slang,
    read_fidelityfx_licence,
)
from tools.library_builds import Built, build_curl, build_mac_vulkan, build_sdl
from tools.toolchain import (
    MACOS_OLDEST,
    Toolchain,
    fetch_cross_toolchain,
    find_toolchain,
    get_standard_library_args,
)

# The checksum that checks/sim must print after CHECK_TICKS ticks. It covers every tick
# of several runs with fixed inputs: along a course made in checks/sim, through the
# first dungeon and across the trial land. Every machine and configuration must print
# the same value. After an intended change to the simulation, the course, the dungeon,
# the land or the inputs, run the check and copy the new value here.
CHECK_TICKS = 3600
CHECK_CHECKSUM = "6e7f784b53c4af3e"

# The checksum that checks/script must print, for the results of number arithmetic in a
# Luau script. It must also be the same on every machine.
SCRIPT_CHECKSUM = "bcb940209089b055"

# The frames that `build.py check` draws: the picture's name in checks/pictures, and the
# client's arguments. A failed check prints the folder with its frames. After an
# intended change, replace a picture with
#   uv run tools/compare_images.py --update FRAME.png checks/pictures/NAME.png
RENDER_CHECK_SIZE = "640x360"

# The check that is also recorded, and then replayed up to the same frame. The client
# reports if the replayed world differs. The replay has its own picture, because its
# camera is one tick behind and less precise.
REPLAYED_CHECK = "dungeon"

# The checks of the engine use a small game of their own, so that a change to the game's
# scripts does not change the pictures.
SMALL_GAME = ROOT / "checks" / "small_game"
RENDER_CHECKS = {
    "dungeon": ["--scene", "dungeon", "--frames", "520"],
    # The map of the dungeon, opened in the first room.
    "map": ["--scene", "dungeon", "--frames", "300", "--open-map"],
    "land": ["--scene", "land", "--frames", "30"],
    # The outlines of what collides, just after a gate opened.
    "collisions": ["--scene", "made:hall", "--frames", "460"],
    # Light and dark text over the world, at the interface's sizes, drawn by a script.
    "text": ["--scene", "land", "--frames", "30", "--interface", "text_sample"],
    # Large text, and text with an outline, a shadow and a glow.
    "display": ["--scene", "land", "--frames", "30", "--interface", "display_sample"],
    # Every widget of the interface toolkit, in a window over the world.
    "widgets": ["--scene", "land", "--frames", "30", "--interface", "gallery"],
    # The main menu.
    "menu": ["--scene", "menu", "--frames", "30", "--interface", "main"],
    # The exit of a generated dungeon, with the view through its doorway.
    "doorway": ["--scene", "made:hall", "--frames", "680"],
}
# Settings for some of the checks. The others use the defaults.
RENDER_CHECK_SETTINGS = {
    "collisions": 'return { debug = { debug_view = "collisions" } }\n',
}
RENDER_CHECK_REFERENCES = ROOT / "checks" / "pictures"
# The game's own files in a package, as patterns under assets/. They get the same places
# next to the program (src/assets). Large files are not included: the game downloads
# them, as listed in the manifest (see build.py publish).
SHIPPED_ASSETS = ("interface/*.luau", "kinds/**/*.luau", "dungeon/*.luau", "planner.luau", "fetched.txt")
# The files under assets/ that the game downloads, the folder where publish puts them in
# sealed form, the address where the game gets them, and the number of days that an
# unused file stays there for older releases.
FETCHED_ASSETS = ("world.map", "models/mannequin.glb")
FETCHED_MANIFEST = ROOT / "assets" / "fetched.txt"
PUBLISHED_TO = Path.home() / "public_html" / "ersatsz"
PUBLISHED_AT = "http://ersatsz.com/~boardwalk/ersatsz/"
PUBLISHED_FOR_DAYS = 30

# --- What gets built ----------------------------------------------------------


@dataclass(frozen=True)
class Module:
    """One folder of our code. All .cpp files in it are compiled."""

    name: str
    # The name of the program, or None if the module is only linked into others.
    program: str | None = None
    # The modules that are linked into this program.
    uses: tuple[str, ...] = ()
    # The libraries built with CMake whose headers the module can include: "SDL" and
    # "curl". The simulation must not use SDL.
    built: tuple[str, ...] = ()
    # The libraries from LIBRARIES whose headers the module can include. A program is
    # linked with its own libraries and those of its modules.
    libraries: tuple[str, ...] = ()
    # Whether `build.py package` puts the program into the archive for players.
    shipped: bool = True
    # The folder, if it is not src/<name>.
    folder: str = ""

    @property
    def dir(self) -> Path:
        return ROOT / (self.folder or f"src/{self.name}")


def define_check(name: str, uses: tuple[str, ...] = (), **options) -> Module:
    """A program that checks the game: ersatsz-<name>check, in checks/<name>. Every
    check also gets checks/common and the modules that it needs."""
    shared = ("checks", "files", "fault", "logging")
    return Module(f"{name}check", program=f"ersatsz-{name}check", shipped=False,
                  folder=f"checks/{name}", uses=tuple(dict.fromkeys((*shared, *uses))), **options)  # fmt: skip


def define_tool(folder: str, program: str, name: str = "", **options) -> Module:
    """A program for working on the game's files, in tools/<folder>."""
    options["uses"] = ("files", *options.get("uses", ()))
    return Module(name or folder, program=program, shipped=False, folder=f"tools/{folder}",
                  **options)  # fmt: skip


MODULES = [
    # The time. This is one header, and every module may use it.
    Module("timing"),
    # The log. Every module may use it.
    Module("logging"),
    # Work in the background, and work spread over frames.
    Module("work", libraries=("tracy",)),
    Module("ease"),
    # Pseudorandom numbers from a seed, the same on every machine.
    Module("chance"),
    # Reads whole files, and writes them completely or not at all.
    Module("files"),
    # Reports crashes in the log.
    Module("fault", uses=("logging",)),
    # Finds the game's own files, shipped or downloaded.
    Module("assets", uses=("files",)),
    # Seals downloadable files, so that only the game can open them.
    Module("seal", libraries=("monocypher", "zstd")),
    # Downloads files into the user's cache.
    Module("fetch", uses=("assets", "seal", "files", "logging"), built=("curl",)),
    Module("settings", libraries=("Luau",)),
    # Bindings of actions to buttons, sticks and keys.
    Module("bindings", built=("SDL",)),
    Module("image", libraries=("stb",)),
    # Runs the Luau scripts that must do the same on every machine.
    Module("script", libraries=("Jolt", "Luau")),
    # Positions, pieces and levels.
    Module("world", libraries=("Jolt",)),
    # The land, made from the map of the world.
    Module("land"),
    # Dungeons, generated or made by hand.
    Module("dungeon", libraries=("Luau",)),
    # The places that are placed in the world near players.
    Module("places"),
    Module("physics", libraries=("Jolt",)),
    Module("sim", libraries=("Jolt", "Luau", "xxHash")),
    Module("bot"),
    # Values as bytes and text, for saving and sending, and the store.
    Module("record"),
    Module("store", libraries=("lmdb",)),
    # Accounts: names, passwords and their saved data.
    Module("account", libraries=("monocypher",)),
    # The files of the person who plays: saved logins, and the servers they have met.
    Module("user", built=("SDL",)),
    # The game's part of a session: its messages, their effects on the simulation, and
    # the worlds of clients.
    Module("game", libraries=("Luau",)),
    # Sessions: hosting, following, predicting and connections.
    Module("session"),
    # The network transport, which sends bytes between machines.
    Module("net", libraries=("monocypher", "zstd")),
    Module("render", libraries=("volk", "vk-bootstrap", "VulkanMemoryAllocator", "tracy")),
    Module("text", libraries=("stb",)),
    # Loads models with bones, and moves them. Only for drawing.
    Module("animation", libraries=("ozz-animation", "cgltf")),
    Module("interface", libraries=("Luau",)),
    # The visible world: its meshes, and the parts that are shown.
    Module("view"),
    Module(
        "client",
        program="ersatsz",
        uses=(
            "logging",
            "files",
            "fault",
            "assets",
            "seal",
            "fetch",
            "work",
            "ease",
            "settings",
            "bindings",
            "render",
            "image",
            "script",
            "world", "land", "dungeon", "places",
            "physics",
            "sim",
            "bot",
            "record",
            "store",
            "account",
            "user",
            "session",
            "game",
            "net",
            "text",
            "interface",
            "animation",
            "view",
        ),
        libraries=("tracy",),
        built=("SDL",),
    ),
    # --- The checks. `build.py check` runs all of them except land.
    Module("checks", folder="checks/common"),
    define_check("sim", uses=("logging", "work", "assets", "record", "script", "world", "land", "dungeon", "places", "physics", "sim")),
    # Runs the checks of the game's scripts, which are scripts too.
    define_check(
        "game",
        uses=("work", "assets", "record", "store", "script", "world", "land", "dungeon", "places", "physics", "sim", "bot"),
        libraries=("Luau",),
    ),
    define_check("script", uses=("work", "assets", "record", "script", "world", "land", "physics", "sim"), libraries=("Luau",)),
    define_check(
        "dungeon",
        uses=("logging", "work", "assets", "record", "script", "world", "dungeon"),
        libraries=("Luau",),
    ),
    define_check("world", uses=("assets", "record", "script", "world", "land", "dungeon", "places")),
    define_check("net", uses=("net",)),
    define_check("logging", uses=("logging",)),
    define_check("files"),
    define_check("fault", uses=("work", "assets", "settings", "record", "script", "world", "land", "physics", "sim")),
    define_check("fetch", uses=("assets", "seal", "fetch")),
    define_check("work", uses=("logging", "work")),
    define_check("settings", uses=("logging", "settings")),
    define_check("bindings", uses=("logging", "settings", "bindings"), built=("SDL",)),
    define_check("store", uses=("logging", "record", "store")),
    define_check("text", uses=("logging", "text"), libraries=("stb",)),
    define_check(
        "interface",
        uses=("logging", "assets", "interface", "text", "settings", "record"),
        libraries=("Luau",),
    ),
    define_check(
        "host",
        uses=(
            "logging", "work", "assets",
            "record", "store", "script", "world", "land", "dungeon", "places", "physics", "sim", "bot", "account", "session", "game",
            "net",
        ),  # fmt: skip
    ),
    # Run this one by hand, because it takes long.
    define_check(
        "land",
        uses=(
            "logging", "work", "assets",
            "view", "render", "image", "record", "store", "script", "world", "land", "dungeon", "places", "physics", "sim", "bot",
            "account", "session", "game", "net",
        ),  # fmt: skip
    ),
    # --- The tools.
    # Makes the map of the world.
    define_tool("mapgen", "ersatsz-mapgen", uses=("logging", "assets", "record", "script", "world", "land", "dungeon", "places", "image")),
    # Shows and changes the contents of a store as text.
    define_tool("store", "ersatsz-store", name="storetool", uses=("logging", "record", "store", "account", "net")),
    # Sends a command to a running server, as an account that the game has saved.
    define_tool("command", "ersatsz-command", name="commandtool", uses=("logging", "fault", "work", "assets", "record", "store", "script", "world", "land", "dungeon", "places", "physics", "sim", "bot", "account", "user", "session", "game", "net"), built=("SDL",)),
    # Seals a file that the game downloads, for `build.py publish`.
    define_tool("seal", "ersatsz-seal", name="sealtool", uses=("seal",)),
    # Measures how dungeons play. Run it by hand (docs/measuring-dungeons.md).
    define_tool(
        "measure",
        "ersatsz-measure",
        uses=(
            "logging", "fault", "work", "assets", "record", "script", "world", "land", "dungeon", "places", "physics", "sim",
        ),  # fmt: skip
    ),
    # Runs Luau's type checker and linter on the scripts, for `build.py lint`.
    define_tool(
        "luaucheck",
        "ersatsz-luaucheck",
        uses=(
            "logging", "fault", "work", "assets", "interface", "text", "settings",
            "record", "store", "script", "world", "land", "dungeon", "places", "physics", "sim", "bot", "account", "session", "game",
            "net",
        ),  # fmt: skip
        libraries=("LuauAnalysis",),
    ),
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
    # Slightly optimised, with assertions. Without optimisation, reading the map and
    # making the land take many times as long.
    "debug": ["-Og", "-g"],
    "release": ["-O2", "-g", "-DNDEBUG"],
    "asan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
             "-fno-sanitize-recover=all"],
    "tsan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=thread"],
    # Release with Tracy. Never ship it, because it listens for the profiler. It only
    # accepts connections from this machine and does not announce itself.
    "profile": ["-O2", "-g", "-DNDEBUG", "-DTRACY_ENABLE", "-DTRACY_ONLY_LOCALHOST",
                "-DTRACY_NO_BROADCAST"],
}
SANITIZER_PREFIX = "-fsanitize="

# --- Target -------------------------------------------------------------------


def choose_target(name: str | None) -> Target:
    """Return the target from the command line, which is this machine by default."""
    host = get_host_target()
    if name is None or name == host.name:
        return host
    if name == "windows-x86_64" and host.name == "linux-x86_64":
        return Target("windows", "x86_64")
    fail(f"cannot build for {name} on {host.name}")


# --- Ninja --------------------------------------------------------------------


def format_ninja_path(path: Path) -> str:
    """Return a path for a Ninja build line: relative to the repository, and escaped."""
    text = path.relative_to(ROOT).as_posix() if path.is_relative_to(ROOT) else path.as_posix()
    return text.replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


def join_for_shell(args: list[str]) -> str:
    joined = subprocess.list2cmdline(args) if os.name == "nt" else shlex.join(args)
    return joined.replace("$", "$$")


@dataclass(frozen=True)
class Plan:
    """The output folder of one configuration, and the programs in it."""

    out_dir: Path
    ninja_file: Path
    programs: dict[str, Path]  # Module name -> program.
    # The licences of the libraries in the shipped programs, by library name.
    licences: dict[str, Path]


def write_ninja(
    toolchain: Toolchain, target: Target, config: str, built: dict[str, Built]
) -> Plan:
    out_dir = BUILD / f"{target.name}-{config}"
    config_flags = CONFIGS[config]
    compile_flags = ["-std=c++23", "-fdiagnostics-color=always", f"-I{SRC.relative_to(ROOT)}"]
    compile_flags += WARNINGS + DETERMINISM + config_flags
    if target.os == "linux":
        compile_flags.append("-stdlib=libc++")
    # Compiler and linker arguments for the target's system.
    system_flags = [f"-mmacosx-version-min={MACOS_OLDEST}"] if target.os == "macos" else []
    compile_flags += system_flags
    link_flags = system_flags + [flag for flag in config_flags if flag.startswith(SANITIZER_PREFIX)]
    if target.os == "macos":
        # Export nothing. Otherwise the program also exports its own libc++, partly as
        # weak symbols, and the loader combines those with the system's libc++. Streams
        # then use both, and freeing them crashes.
        link_flags += ["-Wl,-dead_strip", "-Wl,-no_exported_symbols"]
        # Hide the linker's warnings, one for each file of Homebrew's libc++, that it
        # was built for a newer macOS than MACOS_OLDEST. It uses nothing that the older
        # one does not have: programs also link with the SDK of macOS 26.
        link_flags.append("-Wl,-w")
    link_flags += get_standard_library_args(toolchain, target)
    if target.os != "windows":
        link_flags.append("-pthread")
    else:
        # Windows' own libraries: sockets for src/net, and the user's name for Tracy.
        link_flags += ["-lws2_32", "-lsecur32"]

    # Libraries are optimised even in debug builds, but keep their assertions. Without
    # optimisation, the interpreter and the physics are too slow to play with.
    library_config_flags = ["-O2", "-g"] if config == "debug" else config_flags
    sanitized = any(flag.startswith(SANITIZER_PREFIX) for flag in config_flags)

    def get_library_defines(library: Library) -> list[str]:
        defines = list(library.defines)
        if "-DNDEBUG" not in config_flags:
            defines += library.assert_defines
        if sanitized:
            defines += library.sanitizer_defines
        return [f"-D{define}" for define in defines]

    # Runs ccache in front of the compiler.
    launcher = [require_tool("ccache")] if CACHE else []

    lines = [
        "# Generated by build.py. Do not edit; run `uv run build.py` instead.",
        "ninja_required_version = 1.11",
        f"builddir = {format_ninja_path(out_dir)}",
        f"cxx = {join_for_shell([str(toolchain.find_compiler('clang++'))])}",
        "",
        "rule cxx",
        f"  command = {' '.join([*launcher, '$cxx'])} $flags -MD -MF $out.d -c $in -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = CXX $in",
        "",
        "rule cc",
        f"  command = {join_for_shell([*launcher, str(toolchain.find_compiler('clang'))])} $flags -MD -MF $out.d -c $in -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = CC $in",
        "",
        "rule link",
        "  command = $cxx $in $libs -o $out",
        "  description = LINK $out",
        "",
        # Each .slang file becomes one SPIR-V module with all of its entry points, under
        # their own names. Matrices are stored by column, as in our C++ code. AMD's
        # headers get the same include folders as in the SDK.
        "rule slang",
        f"  command = {join_for_shell([str(fetch_slang(get_host_target()))])} $in -target spirv "
        "-fvk-use-entrypoint-name -matrix-layout-column-major -warnings-as-errors all "
        f"-I {format_ninja_path(FIDELITYFX_DIR / FIDELITYFX_UPSCALER)} "
        f"-I {format_ninja_path(FIDELITYFX_DIR / FIDELITYFX_CORE)} "
        "-depfile $out.d -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = SLANG $in",
        "",
    ]

    def add_compile_line(source: Path, base: Path, flags: list[str], after: str = "") -> Path:
        obj = (out_dir / "obj" / source.relative_to(base)).with_suffix(".o")
        rule = "cc" if source.suffix == ".c" else "cxx"
        lines.extend([
            f"build {format_ninja_path(obj)}: {rule} {format_ninja_path(source)}{after}",
            f"  flags = {join_for_shell(flags)}",
        ])  # fmt: skip
        return obj

    libraries = {library.name: library for library in LIBRARIES}

    def add_dependencies(names: tuple[str, ...]) -> list[Library]:
        """Return the named libraries and the ones they need, in the order of LIBRARIES."""
        wanted: set[str] = set()
        pending = list(names)
        while pending:
            name = pending.pop()
            if name not in wanted:
                wanted.add(name)
                pending += libraries[name].uses
        return [library for library in LIBRARIES if library.name in wanted]

    def get_use_flags(names: tuple[str, ...]) -> list[str]:
        """Return the compiler arguments for including these libraries."""
        flags = []
        for library in add_dependencies(names):
            for d in library.public_include_dirs:
                flags += ["-isystem", str((library.dir / d).relative_to(ROOT))]
            flags += get_library_defines(library)
        return flags

    library_objects: dict[str, list[Path]] = {}
    for library in LIBRARIES:
        fetch_library(library)
        sources = sorted(s for pattern in library.sources for s in library.dir.glob(pattern))
        if library.sources and not sources:
            fail(f"vendor/{library.name} has no source files")
        flags = ["-fdiagnostics-color=always", "-w", *library.flags]
        flags += [f"-I{(library.dir / d).relative_to(ROOT)}" for d in library.include_dirs]
        flags += get_library_defines(library) + get_use_flags(library.uses)
        flags += DETERMINISM + library_config_flags + system_flags
        cxx_flags = [f"-std={library.std}", *flags]
        if target.os == "linux":
            cxx_flags.append("-stdlib=libc++")
        library_objects[library.name] = [
            add_compile_line(source, ROOT, flags if source.suffix == ".c" else cxx_flags)
            for source in sources
        ]

    # Shaders and fonts. src/<module>/<name>.slang becomes <module>/<name>.spv in the
    # obj folder, and fonts are downloaded into vendor/fonts. The C++ code embeds both
    # (see src/render/shaders.h and src/text/noto_sans.h). Every compilation waits for
    # the shaders, because a depfile only lists them after the first time.
    obj_dir = out_dir / "obj"
    shaders = []
    for source in sorted(SRC.rglob("*.slang")):
        spirv = (obj_dir / source.relative_to(SRC)).with_suffix(".spv")
        lines.append(f"build {format_ninja_path(spirv)}: slang {format_ninja_path(source)}")
        shaders.append(spirv)
    for font in FONTS:
        fetch_font(font)
    fetch_fidelityfx()
    compile_flags += [
        f"--embed-dir={obj_dir.relative_to(ROOT)}",
        f"--embed-dir={FONTS_DIR.relative_to(ROOT)}",
    ]
    after_shaders = " || " + " ".join(map(format_ninja_path, shaders)) if shaders else ""

    objects: dict[str, list[Path]] = {}
    for module in MODULES:
        if not module.dir.is_dir():
            fail(f"{module.dir.relative_to(ROOT)} does not exist")
        # A header-only module has nothing to compile.
        sources = sorted(module.dir.rglob("*.cpp"))
        flags = list(compile_flags)
        if module.folder.startswith("checks/"):
            flags.append("-Ichecks")
        for name in module.built:
            flags += ["-isystem", str(built[name].include_dir), *built[name].flags]
        flags += get_use_flags(module.libraries)
        objects[module.name] = [
            add_compile_line(source, ROOT, flags, after_shaders) for source in sources
        ]
    lines.append("")

    programs: dict[str, Path] = {}
    licences: dict[str, Path] = {}
    for module in MODULES:
        if module.program is None:
            continue
        # For another system, build only the programs for players, because the checks
        # and tools cannot run here.
        if target != get_host_target() and not module.shipped:
            continue
        exe = out_dir / "bin" / (module.program + target.exe_suffix)
        programs[module.name] = exe
        inputs = [obj for name in (module.name, *module.uses) for obj in objects[name]]
        by_name = {m.name: m for m in MODULES}
        wanted = tuple(
            lib for name in (module.name, *module.uses) for lib in by_name[name].libraries
        )
        for library in add_dependencies(wanted):
            inputs += library_objects[library.name]
        libs = list(link_flags)
        line = f"build {format_ninja_path(exe)}: link {' '.join(map(format_ninja_path, inputs))}"
        linked = dict.fromkeys(name for m in (module.name, *module.uses) for name in by_name[m].built)
        if linked:
            line += " | " + " ".join(format_ninja_path(built[name].library) for name in linked)
        for name in linked:
            libs = built[name].link_args + libs
        lines += [line, f"  libs = {join_for_shell(libs)}"]
        if module.shipped:
            for library in add_dependencies(wanted):
                licences[library.vendor or library.name] = library.dir / library.licence
            for name in linked:
                licences[name] = built[name].licence
    lines += ["", "default " + " ".join(format_ninja_path(exe) for exe in programs.values()), ""]

    ninja_file = out_dir / "build.ninja"
    write_if_changed(ninja_file, "\n".join(lines))

    # The compilation database, for clangd and clang-tidy.
    database = subprocess.run(
        [require_tool("ninja"), "-f", str(ninja_file), "-t", "compdb", "cxx", "cc"],
        cwd=ROOT, capture_output=True, text=True, check=True,
    ).stdout  # fmt: skip
    write_if_changed(out_dir / "compile_commands.json", database)
    # Editors read the one in the root folder, which is for this machine.
    if target == get_host_target():
        write_if_changed(ROOT / "compile_commands.json", database)
    return Plan(out_dir, ninja_file, programs, licences)


# --- Commands -----------------------------------------------------------------


def prepare(config: str, target: Target) -> tuple[Toolchain, Plan]:
    toolchain = find_toolchain() if target == get_host_target() else fetch_cross_toolchain(target)
    built = {"SDL": build_sdl(toolchain, target), "curl": build_curl(toolchain, target)}
    return toolchain, write_ninja(toolchain, target, config, built)


def run_build_command(args: argparse.Namespace) -> Plan:
    _, plan = prepare(args.config, choose_target(args.target))
    run([require_tool("ninja"), "-f", str(plan.ninja_file)])
    return plan


def require_host(args: argparse.Namespace) -> None:
    """Stop if a command that runs programs is used with another target."""
    if choose_target(args.target) != get_host_target():
        fail(f"{args.command} only works for this machine, {get_host_target().name}")


def run_program(args: argparse.Namespace) -> None:
    require_host(args)
    plan = run_build_command(args)
    program_args = args.args[1:] if args.args[:1] == ["--"] else args.args
    sys.exit(subprocess.run([plan.programs[args.program], *program_args]).returncode)


def run_check_command(args: argparse.Namespace) -> None:
    require_host(args)
    plan = run_build_command(args)
    # The check writes into a temporary folder outside the repository. The folder is
    # deleted if the check passes.
    output = Path(tempfile.mkdtemp(prefix="ersatsz-check-"))
    try:
        run_checks(plan, args.config, output)
    except BaseException:
        print(f"build.py: the files of the check are in {output}")
        raise
    shutil.rmtree(output, ignore_errors=True)


def run_checks(plan: Plan, config: str, output: Path) -> None:
    """Run every check of a build. Their files go into `output`."""
    # Start all programs at once, because they are independent. Show and judge their
    # output in the order below.
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:

        def start(command: list[str | Path], **options) -> concurrent.futures.Future:
            return pool.submit(subprocess.run, command, capture_output=True, text=True, **options)

        # Programs that only have to succeed.
        programs = {
            name: start([plan.programs[name]])
            for name in (
                "dungeoncheck", "worldcheck", "settingscheck", "bindingscheck", "storecheck", "netcheck", "textcheck",
                "interfacecheck",
                "luaucheck",
                "loggingcheck",
                "filescheck",
                "faultcheck",
                "fetchcheck",
                "workcheck",
            )  # fmt: skip
        }
        # Each script of the game's checks by itself, so that they run at the same time.
        for script in sorted([*ROOT.glob("checks/game/*.luau"), *ROOT.glob("checks/dungeon/*.luau")]):
            programs[f"gamecheck {script.stem}"] = start([plan.programs["gamecheck"], script.stem])
        # The map generator checks the map that it makes. A small one is enough here.
        made = start(
            [plan.programs["mapgen"], "--across", "128", "--steps", "40", "--pixels", "64",
             "--out", str(output / "map")]
        )  # fmt: skip
        checks = [
            ("simulation", "CHECK_CHECKSUM", CHECK_CHECKSUM, [plan.programs["simcheck"], str(CHECK_TICKS)]),
            ("script", "SCRIPT_CHECKSUM", SCRIPT_CHECKSUM, [plan.programs["scriptcheck"]]),
        ]  # fmt: skip
        sums = [start(command) for _, _, _, command in checks]
        frames = start_rendering(plan, start, output)

        for name, future in programs.items():
            result = future.result()
            print(result.stdout + result.stderr, end="")
            if result.returncode != 0:
                fail(f"ersatsz-{name} failed (exit code {result.returncode})")
        result = made.result()
        print("".join(result.stdout.splitlines(keepends=True)[-2:]) + result.stderr, end="")
        if result.returncode != 0:
            fail(f"ersatsz-mapgen failed (exit code {result.returncode})")
        # The host is checked on the map that was just made.
        result = start(
            [plan.programs["hostcheck"], str(output / "map" / "world.map")]
        ).result()
        print(result.stdout + result.stderr, end="")
        if result.returncode != 0:
            fail(f"ersatsz-hostcheck failed (exit code {result.returncode})")
        wrong = 0
        for (what, constant, expected, command), future in zip(checks, sums):
            result = future.result()
            print(result.stdout + result.stderr, end="")
            match = re.search(r"checksum ([0-9a-f]{16})", result.stdout)
            if result.returncode != 0 or match is None:
                fail(f"{Path(command[0]).name} failed (exit code {result.returncode})")
            if match.group(1) != expected:
                wrong += 1
                print(
                    f"build.py: the {what} checksum is {match.group(1)}, expected {expected}. This "
                    f"machine disagrees with the recorded value; see {constant} in build.py."
                )
        if wrong:
            sys.exit(1)
        print(f"checksums match ({config})")
        check_rendering(plan, frames, config, output)


def get_recording_path(output: Path) -> Path:
    """Return the path of the recording that is replayed."""
    return output / f"render-check-{REPLAYED_CHECK}.rec"


def start_rendering(
    plan: Plan, start, output: Path
) -> dict[str, tuple[Path, concurrent.futures.Future]] | None:
    """Start drawing a frame of each scene without a window, with Vulkan's validation
    layers.

    Returns the frame's path and the running program for each scene, or None if
    rendering is not checked (see check_rendering).
    """
    if os.environ.get("ERSATSZ_SKIP_RENDER_CHECK"):
        return None
    environment = make_drawing_environment()
    frames = {}
    for name, arguments in RENDER_CHECKS.items():
        frame = output / f"render-check-{name}.png"
        if name == REPLAYED_CHECK:
            arguments = [*arguments, "--record", str(get_recording_path(output))]
        if name in RENDER_CHECK_SETTINGS:
            settings = output / f"render-check-{name}.luau"
            settings.write_text(RENDER_CHECK_SETTINGS[name])
            arguments = [*arguments, "--settings", str(settings)]
        command = [
            plan.programs["client"], "--headless", "--validate", "--game", str(SMALL_GAME), *arguments,
            "--size", RENDER_CHECK_SIZE, "--screenshot", str(frame),
        ]  # fmt: skip
        frames[name] = (frame, start(command, env=environment))
    return frames


def make_drawing_environment() -> dict[str, str]:
    """Return the environment variables for drawing the check's frames."""
    environment = dict(os.environ)
    # Turn off the leak check for this program. Graphics drivers and the Vulkan loader
    # keep some memory until the process ends, and are unloaded before the sanitizer
    # looks, so it reports leaks without a source. The other sanitizer checks stay on.
    environment["ASAN_OPTIONS"] = ":".join(
        filter(None, [environment.get("ASAN_OPTIONS"), "detect_leaks=0"])
    )
    if get_host_target().os == "macos" and "DYLD_FALLBACK_LIBRARY_PATH" not in environment:
        # Homebrew's validation layer gives its library without a folder, and macOS does
        # not look in Homebrew's folder.
        environment["DYLD_FALLBACK_LIBRARY_PATH"] = "/opt/homebrew/lib:/usr/local/lib:/usr/lib"
    return environment


def check_rendering(
    plan: Plan,
    frames: dict[str, tuple[Path, concurrent.futures.Future]] | None,
    config: str,
    output: Path,
) -> None:
    """Compare the frames from start_rendering with their reference pictures.

    Drawing needs the validation layers and a Vulkan 1.3 device, which can be a software
    one such as Mesa's lavapipe. A machine without them can set
    ERSATSZ_SKIP_RENDER_CHECK. The check is never skipped automatically.
    """
    if frames is None:
        print("rendering not checked: ERSATSZ_SKIP_RENDER_CHECK is set")
        return
    for name, (frame, future) in frames.items():
        result = future.result()
        print(result.stdout + result.stderr, end="")
        if result.returncode != 0:
            fail(
                f"the client failed to draw (exit code {result.returncode}). If this machine has "
                f"no Vulkan device or validation layers, set ERSATSZ_SKIP_RENDER_CHECK=1."
            )
        reference = RENDER_CHECK_REFERENCES / f"{name}.png"
        compare_images(frame, reference)
        if name == REPLAYED_CHECK:
            check_replay(plan, RENDER_CHECKS[name], RENDER_CHECK_REFERENCES / "replay.png", output)
    print(f"rendering matches ({config})")


def check_replay(plan: Plan, arguments: list[str], reference: Path, output: Path) -> None:
    """Replay a check's recording up to its last frame, and compare the picture.

    The client fails if the replayed world differs from the recorded one.
    """
    frame = output / "render-check-replay.png"
    frames = arguments[arguments.index("--frames") + 1]
    run(
        [
            plan.programs["client"], "--headless", "--validate", "--settings", "-", "--bindings", "-",
            "--game", str(SMALL_GAME), "--replay", str(get_recording_path(output)), "--frames", frames,
            "--size", RENDER_CHECK_SIZE, "--screenshot", str(frame),
        ],
        env=make_drawing_environment(),
    )  # fmt: skip
    compare_images(frame, reference)


def compare_images(frame: Path, reference: Path) -> None:
    """Stop the check if a frame does not match its picture."""
    run([sys.executable, "tools/compare_images.py", str(frame), str(reference)])


def run_package_command(args: argparse.Namespace) -> None:
    """Archive the release programs as build/dist/ersatsz-<target>.tar.gz, or .zip for
    Windows and the Mac."""
    args.config = "release"
    plan = run_build_command(args)
    target = choose_target(args.target)
    name = f"ersatsz-{target.name}"
    # The files in the archive, each as a path or as bytes.
    files: dict[str, Path | bytes] = {}
    for module in MODULES:
        if module.program and module.shipped:
            program = plan.programs[module.name]
            files[program.name] = program
    # The client contains these fonts and libraries, whose licences must be shipped with
    # it.
    for font in FONTS:
        files[f"licences/{font.licence_file}"] = font.licence
    for library, licence in sorted(plan.licences.items()):
        files[f"licences/{library}-{licence.name}"] = licence
    # The shaders contain AMD's FidelityFX code.
    files["licences/FidelityFX-MIT.txt"] = read_fidelityfx_licence()
    # The game reads its own files from the folder next to it, so they can be changed
    # while it runs.
    for pattern in SHIPPED_ASSETS:
        for asset in sorted((ROOT / "assets").glob(pattern)):
            files[asset.relative_to(ROOT).as_posix()] = asset

    archive = BUILD / "dist" / (name + (".tar.gz" if target.os == "linux" else ".zip"))
    archive.parent.mkdir(parents=True, exist_ok=True)
    if target.os == "macos":
        make_mac_app(files, archive)
    elif target.os == "windows":
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as zipped:
            for inside, what in files.items():
                if isinstance(what, Path):
                    zipped.write(what, f"{name}/{inside}")
                else:
                    zipped.writestr(f"{name}/{inside}", what)
    else:
        with tarfile.open(archive, "w:gz") as tar:
            for inside, what in files.items():
                if isinstance(what, Path):
                    tar.add(what, arcname=f"{name}/{inside}")
                else:
                    entry = tarfile.TarInfo(f"{name}/{inside}")
                    entry.size = len(what)
                    tar.addfile(entry, io.BytesIO(what))
    print(f"wrote {archive.relative_to(ROOT)}")


def make_mac_app(files: dict[str, Path | bytes], archive: Path) -> None:
    """Make and archive a Mac app from the package's files and the Vulkan libraries.

    ersatsz.app/Contents/
      MacOS/       the program
      Frameworks/  the Vulkan loader and KosmicKrisp
      Resources/   assets/, licences/ and vulkan/icd.d/, which tells the loader
                   about KosmicKrisp
    """
    vulkan = build_mac_vulkan(find_toolchain(), get_host_target())
    app = archive.parent / "ersatsz.app"
    shutil.rmtree(app, ignore_errors=True)
    contents = app / "Contents"
    manifest = json.loads(vulkan.manifest.read_text())
    # Relative to the manifest.
    manifest["ICD"]["library_path"] = f"../../../Frameworks/{vulkan.driver.name}"
    info = {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleExecutable": "ersatsz",
        "CFBundleIdentifier": "com.ersatsz.ersatsz",
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": "ersatsz",
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": "0.0.0",
        "CFBundleVersion": "0.0.0",
        "LSApplicationCategoryType": "public.app-category.adventure-games",
        "LSMinimumSystemVersion": MACOS_OLDEST,
        "NSHighResolutionCapable": True,
        # macOS shows this when it asks the player for access to the local network,
        # which it does the first time the game needs it.
        "NSLocalNetworkUsageDescription": "For playing with others on your network.",
    }
    held: dict[str, Path | bytes] = {
        "Info.plist": plistlib.dumps(info),
        f"Frameworks/{vulkan.loader.name}": vulkan.loader,
        f"Frameworks/{vulkan.driver.name}": vulkan.driver,
        "Resources/vulkan/icd.d/kosmickrisp.json": json.dumps(manifest, indent=4).encode(),
    }
    for library, licence in vulkan.licences.items():
        held[f"Resources/licences/{library}-{licence.name}"] = licence
    for inside, what in files.items():
        held[f"{'Resources' if '/' in inside else 'MacOS'}/{inside}"] = what
    for inside, what in held.items():
        path = contents / inside
        path.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(what, Path):
            shutil.copy(what, path)
        else:
            path.write_bytes(what)

    # A library from the build machine would be missing on the player's Mac.
    code = [*sorted((contents / "Frameworks").iterdir()), contents / "MacOS" / "ersatsz"]
    for binary in code:
        listed = subprocess.run(["otool", "-L", binary], capture_output=True, text=True, check=True)
        for line in listed.stdout.splitlines()[1:]:
            needs = line.split()[0]
            if not needs.startswith(("/usr/lib/", "/System/", "@rpath/" + binary.name)):
                fail(f"{binary.name} needs {needs}, which a player's Mac does not have")

    # Sign without an identity, which an arm64 Mac needs to run the app at all. The
    # libraries go first, because the app's signature covers theirs.
    for signed in [*code[:-1], app]:
        run(["codesign", "--force", "--sign", "-", str(signed)], quiet=True)
    run(["codesign", "--verify", "--strict", "--deep", str(app)])
    archive.unlink(missing_ok=True)
    # Without these options, the archive has a file of macOS attributes, ._NAME, beside every
    # file. On Steam those stay, and the game would load them as scripts.
    run(["ditto", "-c", "-k", "--norsrc", "--noextattr", "--noqtn", "--keepParent", str(app),
         str(archive)])


def read_manifest_hashes(text: str) -> dict[str, str]:
    """Return the names and hashes of the files in a manifest (assets/fetched.txt)."""
    named = {}
    for line in text.splitlines():
        words = line.split("#", 1)[0].split()
        if len(words) == 3:
            named[words[0]] = words[2]
    return named


def run_publish_command(args: argparse.Namespace) -> None:
    """Prepare the files that the game downloads, and write their manifest.

    New files are sealed into the folder that they are downloaded from. A file that the
    manifest no longer has stays for PUBLISHED_FOR_DAYS, for older releases, and is then
    deleted.
    """
    require_host(args)
    args.config = "release"
    plan = run_build_command(args)
    PUBLISHED_TO.mkdir(parents=True, exist_ok=True)
    lines = [
        "# The files that the game downloads (see src/assets and src/fetch).",
        "# `build.py publish` writes this file.",
        f"from {PUBLISHED_AT}",
    ]
    for name in FETCHED_ASSETS:
        source = ROOT / "assets" / name
        if source.read_bytes()[:40].startswith(b"version https://git-lfs"):
            fail(f"{source.relative_to(ROOT)} is only a Git LFS pointer; run: git lfs pull")
        print(f"sealing {name} (the first time takes a minute or two)")
        result = subprocess.run(
            [plan.programs["sealtool"], source, PUBLISHED_TO],
            capture_output=True, text=True,
        )  # fmt: skip
        if result.returncode != 0:
            fail(result.stderr.strip() or f"ersatsz-seal failed on {name}")
        file_hash, size, how = result.stdout.strip().split(maxsplit=2)
        print(f"  {name}: {file_hash[:16]}, {how}")
        lines.append(f"{name} {size} {file_hash}")

    before = read_manifest_hashes(FETCHED_MANIFEST.read_text()) if FETCHED_MANIFEST.exists() else {}
    FETCHED_MANIFEST.write_text("\n".join(lines) + "\n")
    now = read_manifest_hashes(FETCHED_MANIFEST.read_text())
    # Set the date of a file that is no longer in the manifest, so that its days start
    # now.
    for file_hash in set(before.values()) - set(now.values()):
        if (PUBLISHED_TO / file_hash).exists():
            os.utime(PUBLISHED_TO / file_hash)
    oldest = time.time() - PUBLISHED_FOR_DAYS * 24 * 60 * 60
    for path in PUBLISHED_TO.iterdir():
        sealed = re.fullmatch(r"[0-9a-f]{64}", path.name)
        if sealed and path.name not in now.values() and path.stat().st_mtime < oldest:
            path.unlink()
            print(f"  deleted {path.name[:16]}, which was unused for {PUBLISHED_FOR_DAYS} days")
    if before != now:
        print(f"{FETCHED_MANIFEST.relative_to(ROOT)} changed. Commit it, so that packages use the new files.")


def list_source_files(*suffixes: str) -> list[Path]:
    """Return the files of every module."""
    return sorted(p for m in MODULES for p in m.dir.rglob("*") if p.suffix in suffixes)


def run_lint_command(args: argparse.Namespace) -> None:
    require_host(args)
    sources = [path.relative_to(ROOT).as_posix() for path in list_source_files(".cpp", ".h")]
    lint.check_text(sources)
    toolchain, plan = prepare(args.config, get_host_target())
    lint.run_clang_tidy(
        toolchain.find_tool("clang-tidy"), plan.out_dir, [name for name in sources if name.endswith(".cpp")]
    )
    # Check the scripts with Luau's own type checker and linter (tools/luaucheck).
    luaucheck = plan.programs["luaucheck"]
    # Ninja names its targets by their path from the root folder, where it runs.
    target = luaucheck.relative_to(ROOT).as_posix()
    run([require_tool("ninja"), "-f", str(plan.ninja_file), target], quiet=True)
    run([str(luaucheck)])


def run_format_command(args: argparse.Namespace) -> None:
    toolchain = find_toolchain()
    mode = ["--dry-run", "--Werror"] if args.check else ["-i"]
    files = [str(path) for path in list_source_files(".cpp", ".h")]
    run([str(toolchain.find_tool("clang-format")), *mode, *files])


def run_clean_command(_: argparse.Namespace) -> None:
    shutil.rmtree(BUILD, ignore_errors=True)
    (ROOT / "compile_commands.json").unlink(missing_ok=True)


# --- Helpers ------------------------------------------------------------------


def main() -> None:
    if CACHE:
        os.environ.update(
            CCACHE_DIR=str(CACHE / "ccache"),
            CCACHE_MAXSIZE="4G",
            # Take a file's inputs from the depfile. On its own, ccache may miss
            # embedded files, and then return an object with an old shader.
            CCACHE_DEPEND="1",
            # Recognise the compiler by its version, not by its file date.
            CCACHE_COMPILERCHECK="%compiler% --version",
        )
    # Print our messages in order with those of the tools when the output is a file or a
    # CI log.
    sys.stdout.reconfigure(line_buffering=True)
    parser = argparse.ArgumentParser(description="Build ersatsz.")
    parser.add_argument("--config", choices=list(CONFIGS), default="debug")
    parser.add_argument(
        "--target", help=f"the system to build for (default: this machine, {get_host_target().name})"
    )
    commands = parser.add_subparsers(dest="command")
    commands.add_parser("build", help="build everything (the default)")
    run_parser = commands.add_parser("run", help="build, then run a program")
    run_parser.add_argument("program", choices=[m.name for m in MODULES if m.program])
    run_parser.add_argument("args", nargs=argparse.REMAINDER)
    commands.add_parser("check", help="build, then run the checks")
    commands.add_parser("package", help="build release and archive it in build/dist/")
    commands.add_parser("publish", help="prepare the files that the game downloads")
    commands.add_parser("lint", help="check the C++, scripts and shaders")
    format_parser = commands.add_parser("format", help="format the C++ with clang-format")
    format_parser.add_argument("--check", action="store_true", help="only report, without changing files")
    commands.add_parser("clean", help="delete build/")
    args = parser.parse_args()

    handlers = {
        None: run_build_command,
        "build": run_build_command,
        "run": run_program,
        "check": run_check_command,
        "package": run_package_command,
        "publish": run_publish_command,
        "lint": run_lint_command,
        "format": run_format_command,
        "clean": run_clean_command,
    }
    handlers[args.command](args)


if __name__ == "__main__":
    main()
