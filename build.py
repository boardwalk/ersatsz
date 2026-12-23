"""Build glue for ersatsz.

    uv run build.py                      build everything (debug)
    uv run build.py --config release     debug, release, asan or tsan
    uv run build.py run client           build, then run a program
    uv run build.py run simcheck -- 600  arguments after "--" go to the program
    uv run build.py check                build, then run the self-checks, check the Luau
                                         scripts' types, verify the recorded checksums
                                         and compare rendered frames with their references
    uv run build.py package              build release and archive it into build/dist/
    uv run build.py --target windows-x86_64 package
                                         the same for Windows, built on Linux with
                                         llvm-mingw: build and package only, as nothing
                                         here can run it
    uv run build.py package              on a Mac, an app bundle with its own Vulkan,
                                         built from source the first time: some minutes
    uv run build.py lint                 clang-tidy over our C++, then Luau's type checker
                                         and linter over assets/interface
    uv run build.py format               clang-format our C++ in place (--check only reports)
    uv run build.py clean                delete build/

Each build finds the pinned LLVM, builds SDL and curl from vendor/SDL and
vendor/curl through their own CMake builds, writes a Ninja file covering our code (src/ for the game,
checks/ and tools/ for the programs that check it and work on it) and the
libraries we compile ourselves (under vendor/; see LIBRARIES), and runs Ninja.
Shaders under src/ are compiled by a pinned Slang compiler that the build
downloads into build/tools.
uv supplies Python, Ninja and CMake at the versions in uv.lock; LLVM is the one
tool that has to be installed on the machine.

With ERSATSZ_CACHE naming a folder, what is slow to make and seldom changes is
kept there from one checkout to the next, for CI: what is downloaded, SDL and
curl as built, and what ccache keeps of every compile. Any of it can be
deleted at any time.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import io
import json
import os
import platform
import plistlib
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.request
import zipfile
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SRC = ROOT / "src"
BUILD = ROOT / "build"
CACHE = Path(os.environ["ERSATSZ_CACHE"]) if os.environ.get("ERSATSZ_CACHE") else None

# --- Pins ---------------------------------------------------------------------

# Every machine builds with this major version of Clang, so that warnings,
# code generation and anything else that could make two builds disagree match.
LLVM_MAJOR = 23

# Windows programs are built on Linux with llvm-mingw: Clang at LLVM_MAJOR for
# x86_64-w64-mingw32, with mingw-w64's headers and import libraries, the
# UCRT and libc++, in one release. Downloaded into build/tools.
LLVM_MINGW_VERSION = "20261215"
LLVM_MINGW_BUILD = "ucrt-ubuntu-22.04-x86_64"
LLVM_MINGW_SHA256 = "7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be"

# Fetched into vendor/SDL when that directory is missing. Once it exists it is
# used as it is, so it can be patched in place. To move to another release,
# delete vendor/SDL and change these two lines.
SDL_VERSION = "3.4.22"
SDL_SHA256 = "60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427"
SDL_DIR = ROOT / "vendor" / "SDL"

# Fetched into vendor/curl under the same rules as SDL.
CURL_VERSION = "8.24.0"
CURL_SHA256 = "879678355aba249bff88332d297dae28c606dbd435720faa52d166c2abf15ef4"
CURL_DIR = ROOT / "vendor" / "curl"

# The oldest macOS the game runs on: KosmicKrisp, the Vulkan it carries there,
# needs Metal 4.
MACOS_OLDEST = "26.0"

# The Vulkan the Mac package carries (build_mac_vulkan): the loader, of the
# same release as the Vulkan-Headers in LIBRARIES, and Mesa for KosmicKrisp.
# Move Mesa along with Homebrew's, which is what the checks draw with.
VULKAN_LOADER_VERSION = "1.4.363.0"
VULKAN_LOADER_SHA256 = "941eff558fc74f248745fb7df367640cf89a8457f216dae498a74ae14b6ba6f7"
MESA_VERSION = "26.3.2"
MESA_SHA256 = "a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d"

# The shader compiler. The Slang project's own builds are downloaded into
# build/tools; one entry for each machine we can build on.
SLANG_VERSION = "2026.24"
SLANG_BUILDS = {
    "linux-x86_64": (
        "linux-x86_64-glibc-2.28",
        "8b3c87074254079f532c71e27fe3d1af5d085e790560f1e64b7cc609cdc2dc30",
    ),
    "linux-arm64": (
        "linux-aarch64-glibc-2.28",
        "a729cded86d5583a7a3d946078e6cc8f10d8dbdaca1c7b88f0b607fb781a8a1c",
    ),
    "macos-arm64": (
        "macos-aarch64",
        "6cff7c443e2e670bf166d300501c9061ce7627685046be6951aecd22098c284b",
    ),
    "windows-x86_64": (
        "windows-x86_64",
        "27d35e9fab8dff0c78b09c7f05fb43fa2351fb2232c0cefb6c48100c651d750d",
    ),
}


@dataclass(frozen=True)
class Library:
    """Third-party source that our own Ninja file compiles, instead of the
    library's build system, so that it gets the same determinism flags as our
    code. Fetched into vendor/<name> under the same rules as SDL."""

    name: str
    version: str
    sha256: str
    url: str
    # The archive's top-level directory, and a file that shows vendor/<name> is populated.
    archive_dir: str
    marker: str
    # Its licence, relative to vendor/<name>, which goes with the programs it
    # is compiled into.
    licence: str
    # Which files to compile (none, if the library is only headers) and where
    # the library finds its own headers, relative to vendor/<name>.
    sources: tuple[str, ...]
    include_dirs: tuple[str, ...]
    # Where a module that uses the library finds its headers.
    public_include_dirs: tuple[str, ...]
    # Defined both for the library and for every module that uses it, because
    # they change what its headers declare.
    defines: tuple[str, ...] = ()
    # The same, in configurations that keep assertions on (no NDEBUG), and in
    # configurations with a sanitizer.
    assert_defines: tuple[str, ...] = ()
    sanitizer_defines: tuple[str, ...] = ()
    # Only for compiling the library itself.
    flags: tuple[str, ...] = ()
    std: str = "c++17"
    # Other libraries whose headers this one needs. A module that uses this
    # library gets those too.
    uses: tuple[str, ...] = ()
    # The folder under vendor it is fetched into, if not its name: another
    # part of a library fetched once.
    vendor: str = ""

    @property
    def dir(self) -> Path:
        return ROOT / "vendor" / (self.vendor or self.name)


LUAU_PARTS = ("Common", "Ast", "Bytecode", "Compiler", "VM")

LIBRARIES = [
    # The scripting language. Only the parts that compile and run scripts: its
    # type checker, native code generator and command-line tools are left out.
    Library(
        name="Luau",
        version="0.749",
        sha256="ba0305786382ea428a79cf6db3a89fef7ae56e129e188cd7d0d791949c21f031",
        # GitHub makes this archive from the tag on request; Luau publishes no other.
        url="https://github.com/luau-lang/luau/archive/refs/tags/{version}.tar.gz",
        archive_dir="luau-{version}",
        marker="Sources.cmake",
        licence="LICENSE.txt",
        sources=tuple(f"{part}/src/*.cpp" for part in LUAU_PARTS),
        include_dirs=tuple(f"{part}/include" for part in LUAU_PARTS),
        public_include_dirs=("VM/include", "Compiler/include"),
        flags=("-fno-math-errno",),
    ),
    # Luau's type checker and linter, from the same sources, for
    # ersatsz-luaucheck alone: the game never checks its scripts' types.
    Library(
        name="LuauAnalysis",
        version="0.749",
        sha256="ba0305786382ea428a79cf6db3a89fef7ae56e129e188cd7d0d791949c21f031",
        url="https://github.com/luau-lang/luau/archive/refs/tags/{version}.tar.gz",
        archive_dir="luau-{version}",
        marker="Sources.cmake",
        licence="LICENSE.txt",
        sources=("Analysis/src/*.cpp", "Config/src/*.cpp"),
        include_dirs=tuple(f"{part}/include" for part in ("Analysis", "Config", *LUAU_PARTS)),
        public_include_dirs=("Analysis/include", "Config/include", "Ast/include", "Common/include"),
        flags=("-fno-math-errno",),
        uses=("Luau",),
        vendor="Luau",
    ),
    # Physics. JPH_CROSS_PLATFORM_DETERMINISTIC makes it give the same results
    # on every compiler and processor, at a small cost in speed. No processor
    # extensions are switched on, so it runs on any x86-64 or ARM64 machine.
    Library(
        name="Jolt",
        version="5.7.0",
        sha256="9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc",
        url="https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v{version}.tar.gz",
        archive_dir="JoltPhysics-{version}",
        marker="Jolt/Jolt.h",
        licence="LICENSE",
        sources=("Jolt/**/*.cpp",),
        include_dirs=(".",),
        public_include_dirs=(".",),
        defines=("JPH_CROSS_PLATFORM_DETERMINISTIC",),
        assert_defines=("JPH_ENABLE_ASSERTS",),
        # Jolt's own allocators would hide its memory from the sanitizers.
        sanitizer_defines=("JPH_DISABLE_TEMP_ALLOCATOR", "JPH_DISABLE_CUSTOM_ALLOCATOR"),
    ),
    # What the store keeps its keys and values in: a file mapped into memory,
    # in which nothing that a reader or a stopped machine could still need is
    # ever written over. Two C files; its tools, tests and the encryption it
    # can be given are left out.
    Library(
        name="lmdb",
        version="1.0.2",
        sha256="17e4cb8e80874fccc1ff6f7d5fdb62f029624967d001ff40c47c0fb7a5b42d7d",
        url="https://github.com/LMDB/lmdb/archive/refs/tags/LMDB_{version}.tar.gz",
        archive_dir="lmdb-LMDB_{version}",
        marker="libraries/liblmdb/lmdb.h",
        licence="libraries/liblmdb/LICENSE",
        sources=("libraries/liblmdb/mdb.c", "libraries/liblmdb/midl.c"),
        include_dirs=("libraries/liblmdb",),
        public_include_dirs=("libraries/liblmdb",),
    ),
    # What the transport is sealed with: one C file of X25519, ChaCha20,
    # Poly1305 and BLAKE2b, in the public domain. Its tests and the parts
    # kept apart from the one file are left out.
    Library(
        name="monocypher",
        version="4.0.3",
        sha256="8cc9bc341a66249016db9bd70e9142d8d0aef9945973744b1ac05dbc55d8ee66",
        url="https://monocypher.org/download/monocypher-{version}.tar.gz",
        archive_dir="monocypher-{version}",
        marker="src/monocypher.h",
        licence="LICENCE.md",
        sources=("src/monocypher.c",),
        include_dirs=("src",),
        public_include_dirs=("src",),
    ),
    # What the transport makes its packets smaller with: Zstandard, which
    # can be given a dictionary of what is likely to be said, so that even a
    # packet of a hundred bytes is worth compressing. The parts that write
    # and read it; its old formats, its dictionary maker, its tools and the
    # assembly it can use on one processor are left out.
    Library(
        name="zstd",
        version="1.6.0",
        sha256="2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8",
        url="https://github.com/facebook/zstd/releases/download/v{version}/zstd-{version}.tar.gz",
        archive_dir="zstd-{version}",
        marker="lib/zstd.h",
        licence="LICENSE",
        sources=("lib/common/*.c", "lib/compress/*.c", "lib/decompress/*.c"),
        include_dirs=("lib", "lib/common"),
        public_include_dirs=("lib",),
        defines=("ZSTD_DISABLE_ASM", "ZSTD_LEGACY_SUPPORT=0"),
    ),
    # Vulkan. The headers, volk and vk-bootstrap are released together and
    # share a version number. VK_NO_PROTOTYPES because every call goes through
    # volk, which finds the machine's Vulkan library when the program starts;
    # nothing is linked against it.
    Library(
        name="Vulkan-Headers",
        version="1.4.363.0",
        sha256="4a078be12bef21cfebc09d878b77a63cff9d68f899254a0b00d0e37ef73e7f7e",
        url="https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-{version}.tar.gz",
        archive_dir="Vulkan-Headers-vulkan-sdk-{version}",
        marker="include/vulkan/vulkan_core.h",
        licence="LICENSE.md",
        sources=(),
        include_dirs=(),
        public_include_dirs=("include",),
        defines=("VK_NO_PROTOTYPES",),
    ),
    Library(
        name="volk",
        version="1.4.363.0",
        sha256="1547d8d74395d4048fb3f4a6313da56db626e89b55db238d0d7e8944c8a645f3",
        url="https://github.com/zeux/volk/archive/refs/tags/vulkan-sdk-{version}.tar.gz",
        archive_dir="volk-vulkan-sdk-{version}",
        marker="volk.h",
        licence="LICENSE.md",
        sources=("volk.c",),
        include_dirs=(".",),
        public_include_dirs=(".",),
        uses=("Vulkan-Headers",),
    ),
    # Picks a device and builds the instance, device and swapchain.
    Library(
        name="vk-bootstrap",
        version="1.4.363",
        sha256="11927b43a5c5d64646982b273d6436d2243acaa2da8834f7ba382060431155fe",
        url="https://github.com/charles-lunarg/vk-bootstrap/archive/refs/tags/v{version}.tar.gz",
        archive_dir="vk-bootstrap-{version}",
        marker="src/VkBootstrap.h",
        licence="LICENSE.txt",
        sources=("src/VkBootstrap.cpp",),
        include_dirs=("src",),
        public_include_dirs=("src",),
        std="c++20",
        uses=("Vulkan-Headers",),
    ),
    # Reads TrueType fonts: the outlines text is drawn from, their advances
    # and their kerning. One header; src/text compiles its implementation.
    # stb publishes no releases, so this is a commit.
    Library(
        name="stb",
        version="21866938dc8288aec83f31bb02e655a0d3847cd7",
        sha256="53acae7521c3456309e5ca44a738819040e2c458b1a8e808d2950abbea5e146c",
        url="https://github.com/nothings/stb/archive/{version}.tar.gz",
        archive_dir="stb-{version}",
        marker="stb_truetype.h",
        licence="LICENSE",
        sources=(),
        include_dirs=(),
        public_include_dirs=(".",),
    ),
    # Vulkan Memory Allocator: one header. src/render compiles its implementation.
    Library(
        name="VulkanMemoryAllocator",
        version="3.5.0",
        sha256="c5f3db848fca9cb9726b41f256cc3007773321fa92a86d1e0902e66474e8a9e3",
        url="https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/refs/tags/v{version}.tar.gz",
        archive_dir="VulkanMemoryAllocator-{version}",
        marker="include/vk_mem_alloc.h",
        licence="LICENSE.txt",
        sources=(),
        include_dirs=(),
        public_include_dirs=("include",),
        uses=("Vulkan-Headers",),
    ),
    # Tracy, the profiler: what the program gives it, which its viewer,
    # tracy-capture and tracy-csvexport read. Its version is the AUR's
    # package of the viewer, since the two must speak the same protocol. It
    # is on only in the profile configuration: elsewhere its zones are
    # nothing and its one file compiles to nothing. It finds Vulkan's
    # functions as the renderer does, through vkGetInstanceProcAddr.
    Library(
        name="tracy",
        version="0.15.0",
        sha256="3d57da54aa67d7875da1e8fecd0bd5957675cef73c27dd52bffb6ab8d290a5e6",
        url="https://github.com/wolfpld/tracy/archive/refs/tags/v{version}.tar.gz",
        archive_dir="tracy-{version}",
        marker="public/TracyClient.cpp",
        licence="LICENSE",
        sources=("public/TracyClient.cpp",),
        include_dirs=("public",),
        public_include_dirs=("public",),
        defines=("TRACY_VK_USE_SYMBOL_TABLE",),
        uses=("Vulkan-Headers",),
    ),
]



@dataclass(frozen=True)
class Font:
    """A typeface built into the client, fetched as one file into
    vendor/fonts/ with its licence beside it. The compiler is given that
    folder to #embed from (see src/text/noto_sans.h)."""

    file: str
    url: str
    sha256: str
    licence_file: str
    licence_url: str
    licence_sha256: str

    @property
    def path(self) -> Path:
        return FONTS_DIR / self.file

    @property
    def licence(self) -> Path:
        return FONTS_DIR / self.licence_file


FONTS_DIR = ROOT / "vendor" / "fonts"

# Noto Sans 2.015, as the Noto project builds it, without hinting: the
# interface's text. The project's own releases are archives of every weight
# and width; its site keeps each font as one file, which is pinned here by
# the commit that last changed it.
NOTO = "https://raw.githubusercontent.com/notofonts/notofonts.github.io/28b15b4b43b7bed62b5cf6e6b0b5ff5846270535/fonts"
FONTS = [
    Font(
        file="NotoSans-Regular.ttf",
        url=f"{NOTO}/NotoSans/unhinted/ttf/NotoSans-Regular.ttf",
        sha256="f3961a9cde016d41a4879aecda1474d3a36d6bf54fa0e4643de029cc2248b0e8",
        licence_file="NotoSans-OFL.txt",
        licence_url=f"{NOTO}/LICENSE",
        licence_sha256="f2095b08bed08b23a6fe26112fcd679a2bee3f002eef077eb05d215ed1051bd8",
    ),
]

# AMD's FidelityFX SDK 2.4.0: the GPU half of FSR 3.1's upscaler and FSR 1's
# RCAS, which src/render/fsr3.slang and src/render/present.slang include.
# Fetched one file at a time, from the release's commit, into
# vendor/FidelityFX as the SDK's Kits/FidelityFX lays them out, since their
# own includes reach each other by relative paths. The SDK's archive is some
# 200 MB of prebuilt libraries and samples. Each file is under the MIT
# licence, which it carries at its top.
FIDELITYFX_DIR = ROOT / "vendor" / "FidelityFX"
FIDELITYFX = "https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX"
FIDELITYFX_UPSCALER = "upscalers/fsr3/include/gpu"
FIDELITYFX_CORE = "api/internal/gpu"
FIDELITYFX_FILES = {
    f"{FIDELITYFX_CORE}/ffx_common_types.h": "30b4f299e48eddaa64d9ad56c259fc13688fa5bc5735475c84d9ae10fd94907c",
    f"{FIDELITYFX_CORE}/ffx_core.h": "db3268fc71b7663ca4b51504998602dde9e91262385efbf81acdc9a790133a4d",
    f"{FIDELITYFX_CORE}/ffx_core_hlsl.h": "c14a6bcb12f40284412b54c584bc86d424e5231fc579211008bcda547c3d5d05",
    f"{FIDELITYFX_CORE}/ffx_core_gpu_common.h": "2df061c94b04bb4dedb6931a9e8241c1aa94eae826c506a75851a7f72ea4f4e8",
    f"{FIDELITYFX_CORE}/ffx_core_gpu_common_half.h": "1f7368a8cd327c87c6b8031cf8c2aa32a6c46bb39d8fadf151212dcfd5d61900",
    f"{FIDELITYFX_CORE}/ffx_core_portability.h": "217281792d09b88ad122055a6361a9303ccbce22238172fa6b30df7978d38968",
    f"{FIDELITYFX_UPSCALER}/spd/ffx_spd.h": "4d3b02d58b215f7d0d3fcdc4cabfa8f2cd03a8efdde12f770c2142b1ccc81033",
    f"{FIDELITYFX_UPSCALER}/fsr1/ffx_fsr1.h": "328ee880b26f400f7d8e59ffcdf55b83ae71d6de759e72f106a3c8cfc0d4cc8e",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_common.h": "b4ee5b5dbf10df0e81d704cfff92507231fb3e3b93f06b9bfa8490f316e7bb66",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_prepare_inputs.h": "12e14745f8da1df56546873726c6f5ea10e26a944ebaff982fa10f18084280bb",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_luma_pyramid.h": "3f3362c5115688ad5a868c497c4ce45d0e0019cac51dac277e2f918dac76c242",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_shading_change_pyramid.h": "69c7d21737ff16affe10fe27053b762debe535f304a451832dc20beadfe56301",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_shading_change.h": "09097c77256ce5a0a43c286eb3d6e2a5568be7905d9b7374058135df18c2210e",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_prepare_reactivity.h": "1346c7dd03c39430bcac4e482fb4a33b3e45af76ecfb214cd61b833b036c59ee",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_luma_instability.h": "ea921c3af883fa5ef20d214749b269d793668ea916d97a749dd86c3320ad1d46",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_sample.h": "4446848fedae924d28235839c5d2884c3daaa9f02d34f64912a96b670d285f03",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_upsample.h": "ccff9b22f7051b864d46d1d11a8efd0a0b8dd96d0cb2b94515e61df579deaf60",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_reproject.h": "2d6f878fd59444d767ff02214256ed93e8fd3a5b4b423bd1a90c9821b757b327",
    f"{FIDELITYFX_UPSCALER}/fsr3upscaler/ffx_fsr3upscaler_accumulate.h": "d3d47fbf9c83bddbeb6f0d0f05f648b739a7edfaee287ea38fb18bf53ed478a3",
}  # fmt: skip

# What checks/sim prints after CHECK_TICKS ticks, as `build.py check` expects
# it: a checksum of every tick of runs whose inputs are fixed in advance,
# along a course made in checks/sim, about the first dungeon and across the
# made-up land. Every machine and every configuration has to print this
# value. It was recorded on x86-64 Linux. When the simulation, the course, the
# first dungeon, the land or those inputs are changed on purpose, run the
# check and copy the new value here.
CHECK_TICKS = 3600
CHECK_CHECKSUM = "5524281a31e6f431"

# What checks/script prints: a checksum of the results of number arithmetic
# done by a Luau script. The same rule applies: one value for every machine and
# configuration. It was recorded on x86-64 Linux.
SCRIPT_CHECKSUM = "c3095fc16ff337c7"

# The frames `build.py check` draws and the pictures they have to match: for
# each, the client's arguments and the picture's name under checks/pictures. A
# check that fails says which folder it left its frames in. After an intended
# change, replace a picture with the frame left there:
#   uv run tools/compare_images.py --update FOLDER/render-check-NAME.png checks/pictures/NAME.png
RENDER_CHECK_SIZE = "640x360"

# The check whose session is also recorded, and then played again from the
# recording up to the same frame: the world has to come out as it went,
# which the client says, and the picture has to match one of its own, which
# is the session's but for the camera, a tick behind and not as fine. So a
# recording that no longer plays as its session went is found out.
REPLAYED_CHECK = "dungeon"

RENDER_CHECKS = {
    "dungeon": ["--scene", "dungeon", "--frames", "520"],
    # The map of the dungeon's places, looked at from the first room.
    "map": ["--scene", "dungeon", "--frames", "300", "--open-map"],
    "land": ["--scene", "land", "--frames", "30"],
    # Text over the world, light on dark and dark on light, at the sizes
    # the interface draws it, drawn by an interface script.
    "text": ["--scene", "land", "--frames", "30", "--interface", "text_sample"],
    # Display text, and text drawn with an outline, a shadow and a glow.
    "display": ["--scene", "land", "--frames", "30", "--interface", "display_sample"],
    # Every widget of the interface's toolkit, in a window over the world.
    "widgets": ["--scene", "land", "--frames", "30", "--interface", "gallery"],
    # The menu the game begins with.
    "menu": ["--scene", "menu", "--frames", "30", "--interface", "main"],
    # The way out of a made dungeon, with what is seen through its doorway.
    "doorway": [
        "--scene", "made", "--frames", "3850", "--camera", "-0.7,0.15,6",
    ],  # fmt: skip
}
RENDER_CHECK_REFERENCES = ROOT / "checks" / "pictures"
# What a package carries of the game's own files, as patterns under assets/,
# put in the same places beside the program (src/assets). The big ones are
# not carried but fetched by the game: the manifest says which, and from
# where (build.py publish).
SHIPPED_ASSETS = ("interface/*.luau", "kinds/*.luau", "planner.luau", "fetched.txt")
# What the game fetches rather than carries, under assets/; where publish
# puts them, sealed, and where the game fetches them from; and for how long
# one no longer fetched is kept there, for the releases that still do.
FETCHED_ASSETS = ("world.map",)
FETCHED_MANIFEST = ROOT / "assets" / "fetched.txt"
PUBLISHED_TO = Path.home() / "public_html" / "ersatsz"
PUBLISHED_AT = "http://ersatsz.com/~boardwalk/ersatsz/"
PUBLISHED_FOR_DAYS = 30

# --- What gets built ----------------------------------------------------------


@dataclass(frozen=True)
class Module:
    """One folder of our code. Its .cpp files are found by globbing."""

    name: str
    # Name of the executable to link, or None if the module is only linked into others.
    program: str | None = None
    # Modules whose object files are linked into this program.
    uses: tuple[str, ...] = ()
    # Libraries built by their own CMake whose headers the module can see:
    # "SDL" and "curl". Only modules that ask for SDL can see its headers;
    # the simulation must never ask.
    built: tuple[str, ...] = ()
    # Names of the LIBRARIES whose headers the module can see. A program is
    # linked with the libraries that it and the modules it uses ask for.
    libraries: tuple[str, ...] = ()
    # Whether `build.py package` puts the program in the archive players get.
    shipped: bool = True
    # Where it is, from the root: src/<name> if not said.
    folder: str = ""

    @property
    def dir(self) -> Path:
        return ROOT / (self.folder or f"src/{self.name}")


def check(name: str, uses: tuple[str, ...] = (), **options) -> Module:
    """A program that checks the game, in checks/<name>: ersatsz-<name>check.
    Every one has what the checks share, in checks/common, and what that uses."""
    shared = ("checks", "files", "fault", "logging")
    return Module(f"{name}check", program=f"ersatsz-{name}check", shipped=False,
                  folder=f"checks/{name}", uses=tuple(dict.fromkeys((*shared, *uses))), **options)  # fmt: skip


def tool(folder: str, program: str, name: str = "", **options) -> Module:
    """A program that works on the game's files, in tools/<folder>."""
    options["uses"] = ("files", *options.get("uses", ()))
    return Module(name or folder, program=program, shipped=False, folder=f"tools/{folder}",
                  **options)  # fmt: skip


MODULES = [
    # What the program says of itself as it runs. Anything may use it.
    Module("logging"),
    # Work kept from holding a frame up: done aside, or a little a frame.
    Module("work", libraries=("tracy",)),
    Module("ease"),
    # Numbers that look random, the same from a seed everywhere.
    Module("chance"),
    # Reading a file whole, and writing one whole or not at all.
    Module("files"),
    # When the program fails: the log written out, and where it was.
    Module("fault", uses=("logging",)),
    # Where the game's own files are: carried beside it, or fetched.
    Module("assets", uses=("files",)),
    # Files made fit to be fetched by anyone and opened only by the game.
    Module("seal", libraries=("monocypher", "zstd")),
    # Fetching what the game does not carry, into the user's cache.
    Module("fetch", uses=("assets", "seal", "files", "logging"), built=("curl",)),
    Module("settings", libraries=("Luau",)),
    # Which button, stick or key does what, and what a player does with them.
    Module("bindings", built=("SDL",)),
    Module("image", libraries=("stb",)),
    # Where things are, what the world is built from, and a level of it.
    Module("world"),
    # The land, made from the map of the world.
    Module("land"),
    # Dungeons, made by rule or by hand.
    Module("dungeon"),
    # What is placed in the world as players come to it.
    Module("places"),
    Module("physics", libraries=("Jolt",)),
    Module("sim", libraries=("Jolt", "Luau")),
    Module("bot"),
    # What is kept and sent, as values, as bytes and as text; and the store
    # it is kept in.
    Module("record"),
    Module("store", libraries=("lmdb",)),
    # Who a player is to a host: names, passwords and what is kept of them.
    Module("account", libraries=("monocypher",)),
    # The game's own side of a session: what it says, what it does to its
    # simulation, and how one that follows makes its world.
    Module("game", libraries=("Luau",)),
    # Sessions: links, following, predicting and the network.
    Module("session"),
    # The transport: how bytes get between machines.
    Module("net", libraries=("monocypher", "zstd")),
    Module("render", libraries=("volk", "vk-bootstrap", "VulkanMemoryAllocator", "tracy")),
    Module("text", libraries=("stb",)),
    Module("interface", libraries=("Luau",)),
    # What the world is drawn as: its meshes, and what is shown of it.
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
            "world", "land", "dungeon", "places",
            "physics",
            "sim",
            "bot",
            "record",
            "store",
            "account",
            "session",
            "game",
            "net",
            "text",
            "interface",
            "view",
        ),
        libraries=("tracy",),
        built=("SDL",),
    ),
    # --- The checks: `build.py check` runs all but land.
    # What they share, included as "common/check.h".
    Module("checks", folder="checks/common"),
    check("sim", uses=("logging", "assets", "record", "world", "land", "dungeon", "places", "physics", "sim", "bot")),
    check("script", libraries=("Luau",)),
    check("world", uses=("record", "world", "land", "dungeon", "places")),
    check("net", uses=("net",)),
    check("logging", uses=("logging",)),
    check("files"),
    check("fault", uses=("settings",)),
    check("fetch", uses=("assets", "seal", "fetch")),
    check("work", uses=("logging", "work")),
    check("settings", uses=("logging", "settings")),
    check("bindings", uses=("logging", "settings", "bindings"), built=("SDL",)),
    check("store", uses=("logging", "record", "store")),
    check("text", uses=("logging", "text"), libraries=("stb",)),
    check(
        "interface",
        uses=("logging", "assets", "interface", "text", "settings", "record"),
        libraries=("Luau",),
    ),
    check(
        "host",
        uses=(
            "logging", "work", "assets",
            "record", "store", "world", "land", "dungeon", "places", "physics", "sim", "bot", "account", "session", "game",
            "net",
        ),  # fmt: skip
    ),
    # Run by hand: it takes long.
    check(
        "land",
        uses=(
            "logging", "work", "assets",
            "view", "render", "image", "record", "store", "world", "land", "dungeon", "places", "physics", "sim", "bot",
            "account", "session", "game", "net",
        ),  # fmt: skip
    ),
    # --- The tools.
    # Makes the map of the world.
    tool("mapgen", "ersatsz-mapgen", uses=("record", "world", "land", "dungeon", "places", "image")),
    # Looks into a store and changes it, as text.
    tool("store", "ersatsz-store", name="storetool", uses=("logging", "record", "store", "account", "net")),
    # Seals a file the game fetches: `build.py publish`.
    tool("seal", "ersatsz-seal", name="sealtool", uses=("seal",)),
    # Luau's type checker and linter over the game's scripts: `build.py lint`.
    tool(
        "luaucheck",
        "ersatsz-luaucheck",
        uses=(
            "logging", "fault", "work", "assets", "interface", "text", "settings",
            "record", "store", "world", "land", "dungeon", "places", "physics", "sim", "bot", "account", "session", "game",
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
    # Lightly optimised, with assertions on: unoptimised, the game takes many
    # times as long to read the map of the world and to make its ground.
    "debug": ["-Og", "-g"],
    "release": ["-O2", "-g", "-DNDEBUG"],
    "asan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
             "-fno-sanitize-recover=all"],
    "tsan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=thread"],
    # Release, measured by Tracy: never shipped, since it listens for the
    # profiler. Only on this machine, and it announces itself to nobody.
    "profile": ["-O2", "-g", "-DNDEBUG", "-DTRACY_ENABLE", "-DTRACY_ONLY_LOCALHOST",
                "-DTRACY_NO_BROADCAST"],
}
SANITIZER_PREFIX = "-fsanitize="

# --- Target and toolchain -----------------------------------------------------


@dataclass(frozen=True)
class Target:
    """The machine the output runs on. Everything below takes one of these
    instead of asking what it is running on: the host, or Windows built on
    Linux (chosen_target)."""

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


def chosen_target(name: str | None) -> Target:
    """The target named on the command line: the host, or Windows from Linux."""
    host = host_target()
    if name is None or name == host.name:
        return host
    if name == "windows-x86_64" and host.name == "linux-x86_64":
        return Target("windows", "x86_64")
    fail(f"cannot build for {name} on {host.name}")


@dataclass(frozen=True)
class Toolchain:
    root: Path  # the LLVM installation; tools are in root/bin
    # The target's prefix on the compiler's name when cross-compiling, as in
    # x86_64-w64-mingw32-clang++.
    triple: str = ""

    def tool(self, name: str) -> Path:
        return self.root / "bin" / (name + (".exe" if os.name == "nt" else ""))

    def compiler(self, name: str) -> Path:
        return self.tool(f"{self.triple}-{name}" if self.triple else name)


def clang_major(clangxx: Path) -> int | None:
    try:
        out = subprocess.run([clangxx, "--version"], capture_output=True, text=True).stdout
    except OSError:
        return None
    match = re.search(r"clang version (\d+)\.", out)
    return int(match.group(1)) if match else None


def compiler_version(toolchain: Toolchain) -> str:
    """The compiler's whole version, down to the commit it was built from."""
    return subprocess.run(
        [toolchain.compiler("clang++"), "--version"], capture_output=True, text=True, check=True
    ).stdout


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


def cross_toolchain(target: Target) -> Toolchain:
    """llvm-mingw, for Windows programs built on Linux."""
    name = f"llvm-mingw-{LLVM_MINGW_VERSION}-{LLVM_MINGW_BUILD}"
    url = f"https://github.com/mstorsjo/llvm-mingw/releases/download/{LLVM_MINGW_VERSION}/{name}.tar.xz"
    dest = BUILD / "tools" / name
    triple = f"{target.arch}-w64-mingw32"
    fetch(name, url, LLVM_MINGW_SHA256, dest, f"bin/{triple}-clang++")
    toolchain = Toolchain(dest, triple)
    major = clang_major(toolchain.compiler("clang++"))
    if major != LLVM_MAJOR:
        fail(f"{name} has Clang {major}, not {LLVM_MAJOR}; see LLVM_MINGW_VERSION in build.py")
    return toolchain


def standard_library_link_args(toolchain: Toolchain, target: Target) -> list[str]:
    """How programs get the C++ standard library."""
    if target.os == "windows":
        # libc++, its unwinder and the threads library all linked in, so that
        # a program needs only what Windows has.
        return ["-static"]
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


# --- Libraries built by their own CMake ---------------------------------------


@dataclass(frozen=True)
class Built:
    """A static library built by its own CMake (build_with_cmake)."""

    include_dir: Path
    library: Path
    licence: Path
    # What a file that includes its headers is compiled with, besides them.
    flags: list[str]
    # What a program it is linked into is linked with: it and what it needs.
    link_args: list[str]


def download(url: str, sha256: str, name: str) -> Path:
    """The file at url, downloaded as name unless it has been already."""
    downloads = (CACHE or BUILD) / "downloads"
    downloads.mkdir(parents=True, exist_ok=True)
    # By its hash too in the cache, where every version ever used may be.
    file = downloads / (f"{sha256[:16]}-{name}" if CACHE else name)
    if not file.exists():
        print(f"Fetching {url}")
        # Under a name of this run's own until it is whole, since another job
        # may be using the cache.
        partial = file.with_name(f"{file.name}.{os.getpid()}.part")
        urllib.request.urlretrieve(url, partial)
        partial.replace(file)
    digest = hashlib.sha256(file.read_bytes()).hexdigest()
    if digest != sha256:
        file.unlink()
        fail(f"{file.name} has SHA-256 {digest}, expected {sha256}")
    return file


def fetch(name: str, url: str, sha256: str, dest: Path, marker: str, bare: bool = False) -> None:
    """Download and unpack an archive into dest, unless dest is already there.

    name is the archive's top-level directory, or with bare just a name for the
    download, the archive's files having no directory around them. marker is a
    file that shows dest is populated."""
    if (dest / marker).exists():
        return
    archive = download(url, sha256, name + (".tar.xz" if url.endswith(".tar.xz") else ".tar.gz"))
    unpacked = BUILD / "downloads" / "unpacked"
    shutil.rmtree(unpacked, ignore_errors=True)
    with tarfile.open(archive) as tar:
        tar.extractall(unpacked, filter="data")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(unpacked if bare else unpacked / name, dest)
    shutil.rmtree(unpacked, ignore_errors=True)


def fetch_file(url: str, sha256: str, dest: Path) -> None:
    """Download one file to dest, unless it is already there."""
    if dest.exists():
        return
    file = download(url, sha256, dest.name)
    dest.parent.mkdir(parents=True, exist_ok=True)
    partial = dest.with_suffix(dest.suffix + ".part")
    shutil.copyfile(file, partial)
    partial.rename(dest)


def fetch_font(font: Font) -> None:
    fetch_file(font.url, font.sha256, font.path)
    fetch_file(font.licence_url, font.licence_sha256, font.licence)


def fetch_fidelityfx() -> None:
    for path, sha256 in FIDELITYFX_FILES.items():
        fetch_file(f"{FIDELITYFX}/{path}", sha256, FIDELITYFX_DIR / path)


def fidelityfx_licence() -> bytes:
    """The MIT licence AMD's files carry at their tops, as text."""
    first = FIDELITYFX_DIR / next(iter(FIDELITYFX_FILES))
    lines = []
    for line in first.read_text().splitlines():
        if not line.startswith("//"):
            break
        lines.append(line.removeprefix("//").removeprefix(" ").rstrip())
    return ("\n".join(lines).strip() + "\n").encode()


def fetch_sdl() -> None:
    name = f"SDL3-{SDL_VERSION}"
    url = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/{name}.tar.gz"
    fetch(name, url, SDL_SHA256, SDL_DIR, "CMakeLists.txt")


def fetch_library(library: Library) -> None:
    fetch(
        library.archive_dir.format(version=library.version),
        library.url.format(version=library.version),
        library.sha256,
        library.dir,
        library.marker,
    )


def fetch_slang(host: Target) -> Path:
    """The Slang compiler for the machine running the build."""
    if host.name not in SLANG_BUILDS:
        fail(f"no Slang compiler is listed for {host.name}; see SLANG_BUILDS in build.py")
    build, sha256 = SLANG_BUILDS[host.name]
    name = f"slang-{SLANG_VERSION}-{build}"
    url = f"https://github.com/shader-slang/slang/releases/download/v{SLANG_VERSION}/{name}.tar.gz"
    dest = BUILD / "tools" / name
    slangc = dest / "bin" / ("slangc" + host.exe_suffix)
    fetch(name, url, sha256, dest, str(slangc.relative_to(dest)), bare=True)
    return slangc


def build_with_cmake(
    name: str,
    source: Path,
    options: list[str],
    toolchain: Toolchain,
    target: Target,
    pc: str,
    licence: str,
    sha256: str,
) -> Built:
    """Build a library as a static library with its own CMake, and install it
    under build/deps. Its own Ninja build decides what is out of date, so an
    edit anywhere in its source is picked up by the next build. pc is the
    name of the pkg-config file it installs, which says how to use it,
    licence its licence's file in source, and sha256 the source's hash as it
    was downloaded."""
    work = BUILD / "deps" / target.name / name
    build_dir = work / "build"
    prefix = work / "install"
    ninja = require_tool("ninja")
    cmake = require_tool("cmake")

    configure = [
        cmake, "-S", str(source), "-B", str(build_dir), "-G", "Ninja",
        f"-DCMAKE_MAKE_PROGRAM={ninja}",
        f"-DCMAKE_C_COMPILER={toolchain.compiler('clang')}",
        f"-DCMAKE_CXX_COMPILER={toolchain.compiler('clang++')}",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        f"-DCMAKE_INSTALL_PREFIX={prefix}",
        "-DCMAKE_INSTALL_LIBDIR=lib",
        "-DBUILD_SHARED_LIBS=OFF",
        *options,
    ]  # fmt: skip
    if target.os == "macos":
        configure.append(f"-DCMAKE_OBJC_COMPILER={toolchain.tool('clang')}")
        configure.append(f"-DCMAKE_OSX_DEPLOYMENT_TARGET={MACOS_OLDEST}")
    if target != host_target():
        configure += [
            "-DCMAKE_SYSTEM_NAME=Windows",
            f"-DCMAKE_SYSTEM_PROCESSOR={target.arch}",
            f"-DCMAKE_RC_COMPILER={toolchain.compiler('windres')}",
        ]
    configured_with = work / "configure-args.txt"
    wanted = "\n".join(configure)
    kept = None
    if CACHE:
        # All that decides what comes of building it. A checkout with the
        # cache has the source as it was downloaded, so its hash stands for
        # it; the system is there for the libraries CMake looks for in it.
        system = Path("/etc/os-release")
        made_of = "\n".join([
            wanted, sha256, compiler_version(toolchain),
            system.read_text() if system.exists() else platform.platform(),
        ])  # fmt: skip
        kept = CACHE / "built" / f"{name}-{hashlib.sha256(made_of.encode()).hexdigest()[:32]}"
        if kept.exists():
            return built_library(name, kept, pc, source / licence)
    if (
        not (build_dir / "build.ninja").exists()
        or not configured_with.exists()
        or configured_with.read_text() != wanted
    ):
        print(f"Configuring {name}")
        run(configure, quiet=True)
        configured_with.write_text(wanted)

    installed = work / "installed.stamp"
    built_something = not installed.exists()
    if built_something:
        print(f"Building {name}")
        run([ninja, "-C", str(build_dir)])
    else:
        # Usually there is nothing to do, so stay quiet unless it really compiled something.
        result = subprocess.run([ninja, "-C", str(build_dir)], capture_output=True, text=True)
        steps = [line for line in result.stdout.splitlines()
                 if line.startswith("[") and "Re-checking globbed directories" not in line]
        if result.returncode != 0 or steps:
            print(f"Building {name}\n" + result.stdout + result.stderr, end="")
        if result.returncode != 0:
            sys.exit(result.returncode)
        built_something = bool(steps)
    if built_something:
        run([cmake, "--install", str(build_dir)], quiet=True)
        installed.touch()
    if kept:
        partial = kept.with_name(f"{kept.name}.{os.getpid()}.part")
        shutil.copytree(prefix, partial)
        try:
            partial.rename(kept)
        except OSError:
            # Another job has just kept the same.
            shutil.rmtree(partial)
        prefix = kept
    return built_library(name, prefix, pc, source / licence)


def built_library(name: str, prefix: Path, pc: str, licence: Path) -> Built:
    """What build_with_cmake has installed under prefix."""
    # The library is static, so the system libraries and frameworks it needs
    # are ours to link. Its pkg-config file lists them, and what its headers
    # must be compiled with; the library itself is linked by path instead.
    fields = read_pkgconfig(prefix / "lib" / "pkgconfig" / pc)
    listed = shlex.split(fields.get("Libs", "") + " " + fields.get("Libs.private", ""))
    own = next((arg for arg in listed if arg.startswith("-l")), None)
    if own is None:
        fail(f"{pc} does not name {name}'s library")
    library = prefix / "lib" / f"lib{own[2:]}.a"
    if not library.exists():
        fail(f"{name} installed no static library at {library}")
    cflags = shlex.split(fields.get("Cflags", "") + " " + fields.get("Cflags.private", ""))
    return Built(
        include_dir=prefix / "include",
        library=library,
        licence=licence,
        flags=[flag for flag in cflags if not flag.startswith("-I")],
        link_args=[str(library), *(arg for arg in listed if arg != own and not arg.startswith("-L"))],
    )


def build_sdl(toolchain: Toolchain, target: Target) -> Built:
    fetch_sdl()
    options = ["-DSDL_SHARED=OFF", "-DSDL_STATIC=ON", "-DSDL_TEST_LIBRARY=OFF", "-DSDL_TESTS=OFF",
               "-DSDL_EXAMPLES=OFF"]  # fmt: skip
    return build_with_cmake("SDL", SDL_DIR, options, toolchain, target, "sdl3.pc", "LICENSE.txt",
                            SDL_SHA256)  # fmt: skip


def build_curl(toolchain: Toolchain, target: Target) -> Built:
    """libcurl, for downloading over HTTP and reading file:// addresses in the
    checks: no TLS, no other protocol and nothing it would need another
    library for, so it is small and the same on every system."""
    fetch(f"curl-{CURL_VERSION}", f"https://curl.se/download/curl-{CURL_VERSION}.tar.gz",
          CURL_SHA256, CURL_DIR, "CMakeLists.txt")  # fmt: skip
    off = [
        "CURL_ENABLE_SSL", "CURL_USE_LIBPSL", "CURL_USE_LIBSSH2", "CURL_USE_GSSAPI",
        "CURL_USE_PKGCONFIG", "CURL_ZLIB", "CURL_BROTLI", "CURL_ZSTD", "USE_NGHTTP2",
        "USE_LIBIDN2", "USE_WIN32_IDN", "USE_APPLE_IDN", "USE_WIN32_LDAP", "CURL_WINDOWS_SSPI",
        "ENABLE_ARES", "ENABLE_UNIX_SOCKETS", "BUILD_CURL_EXE", "BUILD_TESTING",
        "BUILD_EXAMPLES", "BUILD_LIBCURL_DOCS", "BUILD_MISC_DOCS", "ENABLE_CURL_MANUAL",
    ]  # fmt: skip
    disabled = [
        "ALTSVC", "AWS", "COOKIES", "DICT", "DOH", "FTP", "GOPHER", "HSTS", "IMAP", "IPFS",
        "KERBEROS_AUTH", "LDAP", "LDAPS", "MIME", "FORM_API", "MQTT", "NEGOTIATE_AUTH", "NETRC",
        "POP3", "RTSP", "SMTP", "TELNET", "TFTP", "WEBSOCKETS",
    ]  # fmt: skip
    options = [f"-D{option}=OFF" for option in off]
    options += [f"-DCURL_DISABLE_{part}=ON" for part in disabled]
    return build_with_cmake("curl", CURL_DIR, options, toolchain, target, "libcurl.pc", "COPYING",
                            CURL_SHA256)  # fmt: skip


@dataclass(frozen=True)
class MacVulkan:
    """The Vulkan the Mac package carries."""

    loader: Path
    driver: Path
    manifest: Path  # tells the loader of the driver
    licences: dict[str, Path]


def build_mac_vulkan(toolchain: Toolchain, target: Target) -> MacVulkan:
    """The Vulkan loader and Mesa's KosmicKrisp, which draws with Metal.

    A Mac has neither. Homebrew's do for building and checking, but its
    KosmicKrisp needs other libraries of Homebrew's; built here with nothing
    optional, both need only the system's.

    Mesa is built twice. The driver has shaders of its own in OpenCL C, which
    three of Mesa's programs compile while it is built, and those need LLVM
    and the SPIR-V libraries. The first build makes the three programs, and
    the second the driver, with them and without what they need."""
    source = BUILD / "deps" / target.name / "vulkan-source"
    done = BUILD / "deps" / target.name / f"vulkan-{VULKAN_LOADER_VERSION}-mesa-{MESA_VERSION}"
    made = MacVulkan(
        loader=done / "libvulkan.1.dylib",
        driver=done / "libvulkan_kosmickrisp.dylib",
        manifest=done / "kosmickrisp.json",
        licences={"Vulkan-Loader": done / "LICENSE.txt", "Mesa": done / "license.rst"},
    )
    if done.exists():
        return made

    # Built in one folder, and what is wanted put in another that is given
    # its name last, so that one half made is never taken for finished.
    work = BUILD / "deps" / target.name / "vulkan-build"
    shutil.rmtree(work, ignore_errors=True)
    keep = work / "keep"
    keep.mkdir(parents=True)
    cmake, ninja, meson = require_tool("cmake"), require_tool("ninja"), require_tool("meson")

    name = f"Vulkan-Loader-vulkan-sdk-{VULKAN_LOADER_VERSION}"
    loader = source / name
    fetch(name, "https://github.com/KhronosGroup/Vulkan-Loader/archive/refs/tags/"
          f"vulkan-sdk-{VULKAN_LOADER_VERSION}.tar.gz", VULKAN_LOADER_SHA256, loader, "CMakeLists.txt")  # fmt: skip
    print("Building the Vulkan loader")
    headers = ROOT / "vendor" / "Vulkan-Headers"
    run([cmake, "-S", str(headers), "-B", str(work / "headers"), "-G", "Ninja",
         f"-DCMAKE_INSTALL_PREFIX={work / 'installed'}"], quiet=True)  # fmt: skip
    run([cmake, "--install", str(work / "headers")], quiet=True)
    run([cmake, "-S", str(loader), "-B", str(work / "loader"), "-G", "Ninja",
         "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_OSX_DEPLOYMENT_TARGET={MACOS_OLDEST}",
         f"-DCMAKE_PREFIX_PATH={work / 'installed'}", "-DBUILD_TESTS=OFF"], quiet=True)  # fmt: skip
    run([ninja, "-C", str(work / "loader")], quiet=True)
    shutil.copy(work / "loader" / "loader" / made.loader.name, keep)
    shutil.copy(loader / "LICENSE.txt", keep)

    name = f"mesa-{MESA_VERSION}"
    mesa = source / name
    fetch(name, f"https://archive.mesa3d.org/{name}.tar.xz", MESA_SHA256, mesa, "meson.build")
    options = [
        "-Dbuildtype=release", "-Db_ndebug=true", "-Dvulkan-drivers=kosmickrisp",
        "-Dgallium-drivers=", "-Dplatforms=macos", "-Dopengl=false", "-Dgles1=disabled",
        "-Dgles2=disabled", "-Degl=disabled", "-Dglx=disabled", "-Dgbm=disabled",
        "-Dzstd=disabled", "-Dexpat=disabled", "-Dxmlconfig=disabled",
    ]  # fmt: skip
    environment = dict(os.environ, MACOSX_DEPLOYMENT_TARGET=MACOS_OLDEST)

    def with_path(first: Path) -> dict[str, str]:
        return dict(environment, PATH=f"{first}{os.pathsep}{environment['PATH']}")

    print("Building the programs that compile KosmicKrisp's shaders")
    compilers = [
        "src/compiler/clc/mesa_clc",
        "src/compiler/spirv/vtn_bindgen2",
        "src/kosmickrisp/clc/kk_clc",
    ]
    first = work / "mesa-compilers"
    with_llvm = with_path(toolchain.root / "bin")
    with_llvm["PKG_CONFIG_PATH"] = "/opt/homebrew/lib/pkgconfig"
    run([meson, "setup", str(first), str(mesa), *options, "-Dllvm=enabled",
         "-Dmesa-clc=enabled", "-Dprecomp-compiler=enabled"], quiet=True, env=with_llvm)  # fmt: skip
    run([ninja, "-C", str(first), *compilers], quiet=True, env=with_llvm)
    programs = work / "programs"
    programs.mkdir()
    for program in compilers:
        shutil.copy(first / program, programs)

    print("Building KosmicKrisp")
    second = work / "mesa-driver"
    with_programs = with_path(programs)
    run([meson, "setup", str(second), str(mesa), *options, "-Dllvm=disabled",
         "-Dspirv-tools=disabled", "-Dmesa-clc=system", "-Dprecomp-compiler=system"],
        quiet=True, env=with_programs)  # fmt: skip
    run([ninja, "-C", str(second)], quiet=True, env=with_programs)
    driver = second / "src" / "kosmickrisp" / "vulkan"
    shutil.copy(driver / made.driver.name, keep)
    shutil.copy(driver / "kosmickrisp_mesa_icd.aarch64.json", keep / made.manifest.name)
    shutil.copy(mesa / "docs" / "license.rst", keep)

    keep.rename(done)
    shutil.rmtree(work)
    return made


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
    # The licences of what is compiled into the programs players get, by
    # the library's name.
    licences: dict[str, Path]


def write_ninja(
    toolchain: Toolchain, target: Target, config: str, built: dict[str, Built]
) -> Plan:
    out_dir = BUILD / f"{target.name}-{config}"
    config_flags = CONFIGS[config]
    compile_flags = ["-std=c++20", "-fdiagnostics-color=always", f"-I{SRC.relative_to(ROOT)}"]
    compile_flags += WARNINGS + DETERMINISM + config_flags
    if target.os == "linux":
        compile_flags.append("-stdlib=libc++")
    # What everything is compiled and linked with for the target's system.
    system_flags = [f"-mmacosx-version-min={MACOS_OLDEST}"] if target.os == "macos" else []
    compile_flags += system_flags
    link_flags = system_flags + [flag for flag in config_flags if flag.startswith(SANITIZER_PREFIX)]
    if target.os == "macos":
        # A program exports nothing. Otherwise the libc++ linked into it is
        # exported too, partly as weak symbols, which the system's loader joins
        # with the system's own libc++: then half of a stream is one library's
        # and half the other's, and freeing it crashes.
        link_flags += ["-Wl,-dead_strip", "-Wl,-no_exported_symbols"]
        # No warnings, of which there is one for each file of Homebrew's
        # libc++, built for the macOS of the machine rather than MACOS_OLDEST.
        # It uses nothing the older one lacks: a program links against the
        # SDK of macOS 26 too.
        link_flags.append("-Wl,-w")
    link_flags += standard_library_link_args(toolchain, target)
    if target.os != "windows":
        link_flags.append("-pthread")
    else:
        # Windows' own libraries that our code and the libraries we compile
        # call: its sockets (src/net), and the user's name (Tracy's client).
        link_flags += ["-lws2_32", "-lsecur32"]

    # Libraries are optimised even in debug builds, where their assertions stay
    # on, because an unoptimised interpreter or physics step is too slow to play with.
    library_config_flags = ["-O2", "-g"] if config == "debug" else config_flags
    sanitized = any(flag.startswith(SANITIZER_PREFIX) for flag in config_flags)

    def library_defines(library: Library) -> list[str]:
        defines = list(library.defines)
        if "-DNDEBUG" not in config_flags:
            defines += library.assert_defines
        if sanitized:
            defines += library.sanitizer_defines
        return [f"-D{define}" for define in defines]

    # What goes before the compiler, for ccache to answer in its place.
    launcher = [require_tool("ccache")] if CACHE else []

    lines = [
        "# Generated by build.py. Do not edit; run `uv run build.py` instead.",
        "ninja_required_version = 1.11",
        f"builddir = {ninja_path(out_dir)}",
        f"cxx = {shell_join([str(toolchain.compiler('clang++'))])}",
        "",
        "rule cxx",
        f"  command = {' '.join([*launcher, '$cxx'])} $flags -MD -MF $out.d -c $in -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = CXX $in",
        "",
        "rule cc",
        f"  command = {shell_join([*launcher, str(toolchain.compiler('clang'))])} $flags -MD -MF $out.d -c $in -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = CC $in",
        "",
        "rule link",
        "  command = $cxx $in $libs -o $out",
        "  description = LINK $out",
        "",
        # A .slang file becomes one SPIR-V module holding all of its entry
        # points under their own names. Matrices are laid out column by column,
        # as our C++ code stores them. AMD's headers are found as the SDK's own
        # shaders find them.
        "rule slang",
        f"  command = {shell_join([str(fetch_slang(host_target()))])} $in -target spirv "
        "-fvk-use-entrypoint-name -matrix-layout-column-major -warnings-as-errors all "
        f"-I {ninja_path(FIDELITYFX_DIR / FIDELITYFX_UPSCALER)} "
        f"-I {ninja_path(FIDELITYFX_DIR / FIDELITYFX_CORE)} "
        "-depfile $out.d -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = SLANG $in",
        "",
    ]

    def compile_line(source: Path, base: Path, flags: list[str], after: str = "") -> Path:
        obj = (out_dir / "obj" / source.relative_to(base)).with_suffix(".o")
        rule = "cc" if source.suffix == ".c" else "cxx"
        lines.extend([
            f"build {ninja_path(obj)}: {rule} {ninja_path(source)}{after}",
            f"  flags = {shell_join(flags)}",
        ])  # fmt: skip
        return obj

    libraries = {library.name: library for library in LIBRARIES}

    def with_dependencies(names: tuple[str, ...]) -> list[Library]:
        """The named libraries and the ones they use, in LIBRARIES order."""
        wanted: set[str] = set()
        pending = list(names)
        while pending:
            name = pending.pop()
            if name not in wanted:
                wanted.add(name)
                pending += libraries[name].uses
        return [library for library in LIBRARIES if library.name in wanted]

    def use_flags(names: tuple[str, ...]) -> list[str]:
        """What a file needs on its command line to include these libraries."""
        flags = []
        for library in with_dependencies(names):
            for d in library.public_include_dirs:
                flags += ["-isystem", str((library.dir / d).relative_to(ROOT))]
            flags += library_defines(library)
        return flags

    library_objects: dict[str, list[Path]] = {}
    for library in LIBRARIES:
        fetch_library(library)
        sources = sorted(s for pattern in library.sources for s in library.dir.glob(pattern))
        if library.sources and not sources:
            fail(f"vendor/{library.name} has no source files")
        flags = ["-fdiagnostics-color=always", "-w", *library.flags]
        flags += [f"-I{(library.dir / d).relative_to(ROOT)}" for d in library.include_dirs]
        flags += library_defines(library) + use_flags(library.uses)
        flags += DETERMINISM + library_config_flags + system_flags
        cxx_flags = [f"-std={library.std}", *flags]
        if target.os == "linux":
            cxx_flags.append("-stdlib=libc++")
        library_objects[library.name] = [
            compile_line(source, ROOT, flags if source.suffix == ".c" else cxx_flags)
            for source in sources
        ]

    # Shaders: src/<module>/<name>.slang becomes <module>/<name>.spv under
    # obj, and fonts are fetched into vendor/fonts; the C++ #embeds both (see
    # src/render/shaders.h and src/text/noto_sans.h). Every compile waits for
    # the shaders, which its depfile names once it has embedded them.
    obj_dir = out_dir / "obj"
    shaders = []
    for source in sorted(SRC.rglob("*.slang")):
        spirv = (obj_dir / source.relative_to(SRC)).with_suffix(".spv")
        lines.append(f"build {ninja_path(spirv)}: slang {ninja_path(source)}")
        shaders.append(spirv)
    for font in FONTS:
        fetch_font(font)
    fetch_fidelityfx()
    compile_flags += [
        f"--embed-dir={obj_dir.relative_to(ROOT)}",
        f"--embed-dir={FONTS_DIR.relative_to(ROOT)}",
    ]
    after_shaders = " || " + " ".join(map(ninja_path, shaders)) if shaders else ""

    objects: dict[str, list[Path]] = {}
    for module in MODULES:
        if not module.dir.is_dir():
            fail(f"{module.dir.relative_to(ROOT)} is not there")
        # A module of headers alone has nothing to compile.
        sources = sorted(module.dir.rglob("*.cpp"))
        flags = list(compile_flags)
        if module.folder.startswith("checks/"):
            flags.append("-Ichecks")
        for name in module.built:
            flags += ["-isystem", str(built[name].include_dir), *built[name].flags]
        flags += use_flags(module.libraries)
        objects[module.name] = [
            compile_line(source, ROOT, flags, after_shaders) for source in sources
        ]
    lines.append("")

    programs: dict[str, Path] = {}
    licences: dict[str, Path] = {}
    for module in MODULES:
        if module.program is None:
            continue
        # Built for another machine, nothing here can run the checks and
        # tools, so only what players get is built.
        if target != host_target() and not module.shipped:
            continue
        exe = out_dir / "bin" / (module.program + target.exe_suffix)
        programs[module.name] = exe
        inputs = [obj for name in (module.name, *module.uses) for obj in objects[name]]
        by_name = {m.name: m for m in MODULES}
        wanted = tuple(
            lib for name in (module.name, *module.uses) for lib in by_name[name].libraries
        )
        for library in with_dependencies(wanted):
            inputs += library_objects[library.name]
        libs = list(link_flags)
        line = f"build {ninja_path(exe)}: link {' '.join(map(ninja_path, inputs))}"
        linked = dict.fromkeys(name for m in (module.name, *module.uses) for name in by_name[m].built)
        if linked:
            line += " | " + " ".join(ninja_path(built[name].library) for name in linked)
        for name in linked:
            libs = built[name].link_args + libs
        lines += [line, f"  libs = {shell_join(libs)}"]
        if module.shipped:
            for library in with_dependencies(wanted):
                licences[library.vendor or library.name] = library.dir / library.licence
            for name in linked:
                licences[name] = built[name].licence
    lines += ["", "default " + " ".join(ninja_path(exe) for exe in programs.values()), ""]

    ninja_file = out_dir / "build.ninja"
    write_if_changed(ninja_file, "\n".join(lines))

    # The compilation database is what clangd and clang-tidy read.
    database = subprocess.run(
        [require_tool("ninja"), "-f", str(ninja_file), "-t", "compdb", "cxx", "cc"],
        cwd=ROOT, capture_output=True, text=True, check=True,
    ).stdout  # fmt: skip
    write_if_changed(out_dir / "compile_commands.json", database)
    # The one at the root, which editors read, is the machine's own.
    if target == host_target():
        write_if_changed(ROOT / "compile_commands.json", database)
    return Plan(out_dir, ninja_file, programs, licences)


# --- Commands -----------------------------------------------------------------


def prepare(config: str, target: Target) -> tuple[Toolchain, Plan]:
    toolchain = find_toolchain() if target == host_target() else cross_toolchain(target)
    built = {"SDL": build_sdl(toolchain, target), "curl": build_curl(toolchain, target)}
    return toolchain, write_ninja(toolchain, target, config, built)


def command_build(args: argparse.Namespace) -> Plan:
    _, plan = prepare(args.config, chosen_target(args.target))
    run([require_tool("ninja"), "-f", str(plan.ninja_file)])
    return plan


def require_host(args: argparse.Namespace) -> None:
    """Stop if the command would run programs built for another machine."""
    if chosen_target(args.target) != host_target():
        fail(f"{args.command} runs what it builds, so only for {host_target().name}")


def command_run(args: argparse.Namespace) -> None:
    require_host(args)
    plan = command_build(args)
    program_args = args.args[1:] if args.args[:1] == ["--"] else args.args
    sys.exit(subprocess.run([plan.programs[args.program], *program_args]).returncode)


def command_check(args: argparse.Namespace) -> None:
    require_host(args)
    plan = command_build(args)
    # What the check writes goes in a folder of the system's for temporary
    # files, never in the repository. It goes away when the check passes, and
    # is left to be looked at when it does not.
    wrote = Path(tempfile.mkdtemp(prefix="ersatsz-check-"))
    try:
        check(plan, args.config, wrote)
    except BaseException:
        print(f"build.py: what the check wrote is left in {wrote}")
        raise
    shutil.rmtree(wrote, ignore_errors=True)


def check(plan: Plan, config: str, wrote: Path) -> None:
    """Run every check of a build, writing what they write under `wrote`."""
    # Every program the check runs is started at once, since none depends on
    # another, and what each says is shown, and judged, in this order.
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:

        def start(command: list[str | Path], **options) -> concurrent.futures.Future:
            return pool.submit(subprocess.run, command, capture_output=True, text=True, **options)

        # Programs that check themselves and only have to succeed.
        selves = {
            name: start([plan.programs[name]])
            for name in (
                "worldcheck", "settingscheck", "bindingscheck", "storecheck", "netcheck", "textcheck",
                "interfacecheck",
                "luaucheck",
                "loggingcheck",
                "filescheck",
                "faultcheck",
                "fetchcheck",
                "workcheck",
            )  # fmt: skip
        }
        # The map generator checks the map it makes: a small one is enough here.
        made = start(
            [plan.programs["mapgen"], "--across", "128", "--steps", "40", "--pixels", "64",
             "--out", str(wrote / "map")]
        )  # fmt: skip
        checks = [
            ("simulation", "CHECK_CHECKSUM", CHECK_CHECKSUM, [plan.programs["simcheck"], str(CHECK_TICKS)]),
            ("script", "SCRIPT_CHECKSUM", SCRIPT_CHECKSUM, [plan.programs["scriptcheck"]]),
        ]  # fmt: skip
        sums = [start(command) for _, _, _, command in checks]
        frames = start_rendering(plan, start, wrote)

        for name, future in selves.items():
            result = future.result()
            print(result.stdout + result.stderr, end="")
            if result.returncode != 0:
                fail(f"{plan.programs[name].name} failed (exit code {result.returncode})")
        result = made.result()
        print("".join(result.stdout.splitlines(keepends=True)[-2:]) + result.stderr, end="")
        if result.returncode != 0:
            fail(f"ersatsz-mapgen failed (exit code {result.returncode})")
        # The host is checked on the land of the map that has just been made.
        result = start(
            [plan.programs["hostcheck"], str(wrote / "map" / "world.map")]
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
        check_rendering(plan, frames, config, wrote)


def replayed_recording(wrote: Path) -> Path:
    """Where the recording of the check that is played again goes."""
    return wrote / f"render-check-{REPLAYED_CHECK}.rec"


def start_rendering(
    plan: Plan, start, wrote: Path
) -> dict[str, tuple[Path, concurrent.futures.Future]] | None:
    """Start drawing a frame of each scene off screen, with Vulkan's validation
    layers watching: for each, where the frame goes and the run drawing it.
    Nothing if rendering is not to be checked: see check_rendering."""
    if os.environ.get("ERSATSZ_SKIP_RENDER_CHECK"):
        return None
    environment = drawing_environment()
    frames = {}
    for name, arguments in RENDER_CHECKS.items():
        frame = wrote / f"render-check-{name}.png"
        if name == REPLAYED_CHECK:
            arguments = [*arguments, "--record", str(replayed_recording(wrote))]
        command = [
            plan.programs["client"], "--headless", "--validate", *arguments,
            "--size", RENDER_CHECK_SIZE, "--screenshot", str(frame),
        ]  # fmt: skip
        frames[name] = (frame, start(command, env=environment))
    return frames


def drawing_environment() -> dict[str, str]:
    """The environment the client draws a check's frames in."""
    environment = dict(os.environ)
    # Graphics drivers and the Vulkan loader keep memory they allocate once
    # until the process ends, and unload themselves before the sanitizer looks,
    # so it reports leaks it cannot attribute. Leak checking is off for this
    # one program; every other sanitizer check stays on.
    environment["ASAN_OPTIONS"] = ":".join(
        filter(None, [environment.get("ASAN_OPTIONS"), "detect_leaks=0"])
    )
    if host_target().os == "macos" and "DYLD_FALLBACK_LIBRARY_PATH" not in environment:
        # Homebrew's validation layer names its library without a folder,
        # and macOS does not look in Homebrew's.
        environment["DYLD_FALLBACK_LIBRARY_PATH"] = "/opt/homebrew/lib:/usr/local/lib:/usr/lib"
    return environment


def check_rendering(
    plan: Plan,
    frames: dict[str, tuple[Path, concurrent.futures.Future]] | None,
    config: str,
    wrote: Path,
) -> None:
    """Compare the frames start_rendering drew with their reference pictures.

    Drawing needs a Vulkan 1.3 device, which may be a software one such as
    Mesa's lavapipe, and the validation layers. A machine without them can set
    ERSATSZ_SKIP_RENDER_CHECK to say so; the check never skips itself."""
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
            check_replay(plan, RENDER_CHECKS[name], RENDER_CHECK_REFERENCES / "replay.png", wrote)
    print(f"rendering matches ({config})")


def check_replay(plan: Plan, arguments: list[str], reference: Path, wrote: Path) -> None:
    """Play the recording a check made of its session up to the frame the
    check drew, which fails if the world does not come out as it went, and
    compare what that shows with its picture."""
    frame = wrote / "render-check-replay.png"
    frames = arguments[arguments.index("--frames") + 1]
    run(
        [
            plan.programs["client"], "--headless", "--validate", "--settings", "-", "--bindings", "-",
            "--replay", str(replayed_recording(wrote)), "--frames", frames,
            "--size", RENDER_CHECK_SIZE, "--screenshot", str(frame),
        ],
        env=drawing_environment(),
    )  # fmt: skip
    compare_images(frame, reference)


def compare_images(frame: Path, reference: Path) -> None:
    """Stop the check if a frame does not match its picture."""
    run([sys.executable, "tools/compare_images.py", str(frame), str(reference)])


def command_package(args: argparse.Namespace) -> None:
    """Archive the release programs as build/dist/ersatsz-<target>.tar.gz, or
    .zip for Windows and the Mac, where that is what people open."""
    args.config = "release"
    plan = command_build(args)
    target = chosen_target(args.target)
    name = f"ersatsz-{target.name}"
    # What goes in, by where it goes: a file's path, or its bytes.
    files: dict[str, Path | bytes] = {}
    for module in MODULES:
        if module.program and module.shipped:
            program = plan.programs[module.name]
            files[program.name] = program
    # The client carries these fonts inside it, and their licences ask to
    # travel with them; and so do those of the libraries compiled into it.
    for font in FONTS:
        files[f"licences/{font.licence_file}"] = font.licence
    for library, licence in sorted(plan.licences.items()):
        files[f"licences/{library}-{licence.name}"] = licence
    # And the shaders AMD's FidelityFX code is compiled into.
    files["licences/FidelityFX-MIT.txt"] = fidelityfx_licence()
    # The game's own files, read from beside it, and so can be changed while
    # it runs.
    for pattern in SHIPPED_ASSETS:
        for asset in sorted((ROOT / "assets").glob(pattern)):
            files[asset.relative_to(ROOT).as_posix()] = asset

    archive = BUILD / "dist" / (name + (".tar.gz" if target.os == "linux" else ".zip"))
    archive.parent.mkdir(parents=True, exist_ok=True)
    if target.os == "macos":
        bundle(files, archive)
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


def bundle(files: dict[str, Path | bytes], archive: Path) -> None:
    """Make the Mac's app of what a package holds and the Vulkan it needs,
    beside the archive, and archive it.

    ersatsz.app/Contents/
      MacOS/       the program
      Frameworks/  the Vulkan loader and KosmicKrisp
      Resources/   assets/, licences/, and vulkan/icd.d/, which tells the
                   loader of KosmicKrisp"""
    vulkan = build_mac_vulkan(find_toolchain(), host_target())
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
        # Shown when macOS asks the player whether the game may reach the
        # local network, as it does the first time it would.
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

    # A library found on the machine that builds it would be missing on the
    # player's.
    code = [*sorted((contents / "Frameworks").iterdir()), contents / "MacOS" / "ersatsz"]
    for binary in code:
        listed = subprocess.run(["otool", "-L", binary], capture_output=True, text=True, check=True)
        for line in listed.stdout.splitlines()[1:]:
            needs = line.split()[0]
            if not needs.startswith(("/usr/lib/", "/System/", "@rpath/" + binary.name)):
                fail(f"{binary.name} needs {needs}, which a player's Mac does not have")

    # Signed by nobody in particular, which an arm64 Mac needs to run it at
    # all; the libraries first, since the app's signature covers theirs.
    for signed in [*code[:-1], app]:
        run(["codesign", "--force", "--sign", "-", str(signed)], quiet=True)
    run(["codesign", "--verify", "--strict", "--deep", str(app)])
    archive.unlink(missing_ok=True)
    run(["ditto", "-c", "-k", "--keepParent", str(app), str(archive)])


def manifest_hashes(text: str) -> dict[str, str]:
    """The files a manifest (assets/fetched.txt) names, and their hashes."""
    named = {}
    for line in text.splitlines():
        words = line.split("#", 1)[0].split()
        if len(words) == 3:
            named[words[0]] = words[2]
    return named


def command_publish(args: argparse.Namespace) -> None:
    """Seal the files the game fetches into the folder it fetches them from,
    those not there already, and write the manifest the game carries. A file
    the manifest no longer names is kept for PUBLISHED_FOR_DAYS after, for
    the releases that still fetch it, and then taken away."""
    require_host(args)
    args.config = "release"
    plan = command_build(args)
    PUBLISHED_TO.mkdir(parents=True, exist_ok=True)
    lines = [
        "# What the game fetches rather than carries (src/assets, src/fetch):",
        "# written by build.py publish.",
        f"from {PUBLISHED_AT}",
    ]
    for name in FETCHED_ASSETS:
        source = ROOT / "assets" / name
        if source.read_bytes()[:40].startswith(b"version https://git-lfs"):
            fail(f"{source.relative_to(ROOT)} is Git LFS's pointer to it: git lfs pull first")
        print(f"sealing {name} (the first time takes a minute or two)")
        result = subprocess.run(
            [plan.programs["sealtool"], source, PUBLISHED_TO],
            capture_output=True, text=True,
        )  # fmt: skip
        if result.returncode != 0:
            fail(result.stderr.strip() or f"ersatsz-seal failed on {name}")
        file_hash, size, how = result.stdout.split()
        print(f"  {name}: {file_hash[:16]}, {how}")
        lines.append(f"{name} {size} {file_hash}")

    before = manifest_hashes(FETCHED_MANIFEST.read_text()) if FETCHED_MANIFEST.exists() else {}
    FETCHED_MANIFEST.write_text("\n".join(lines) + "\n")
    now = manifest_hashes(FETCHED_MANIFEST.read_text())
    # A file no longer named is dated from now, so that it is kept as long
    # after it stopped being fetched by the newest release.
    for file_hash in set(before.values()) - set(now.values()):
        if (PUBLISHED_TO / file_hash).exists():
            os.utime(PUBLISHED_TO / file_hash)
    oldest = time.time() - PUBLISHED_FOR_DAYS * 24 * 60 * 60
    for path in PUBLISHED_TO.iterdir():
        sealed = re.fullmatch(r"[0-9a-f]{64}", path.name)
        if sealed and path.name not in now.values() and path.stat().st_mtime < oldest:
            path.unlink()
            print(f"  taken away: {path.name[:16]}, not fetched for {PUBLISHED_FOR_DAYS} days")
    if before != now:
        print(f"{FETCHED_MANIFEST.relative_to(ROOT)} changed: commit it, so packages fetch these")


def source_files(*suffixes: str) -> list[Path]:
    """Our own code: every module's folder."""
    return sorted(p for m in MODULES for p in m.dir.rglob("*") if p.suffix in suffixes)


# Keeps the session code apart from the game: it may use only SEAM_NAMES, from
# SEAM_HEADERS, and nothing from GAME_NAMESPACES. See src/game/seam.h.
SESSION_FILES = ["src/session/*.h", "src/session/*.cpp", "src/client/host_connection.*", "src/client/tape.*"]
SEAM_HEADERS = {"game/seam.h", "game/simulation_types.h", "game/encoding.h"}
SEAM_NAMES = {
    "Input", "Inputs", "Rules", "Snapshot", "Entity", "Simulation", "Runtime", "kTicksPerSecond",
    "PartId", "Part", "get_part", "merge_inputs", "predict_input", "Change", "Look", "FollowerWorld",
    "create_follower_world", "can_encode", "MessageRestorer", "encode", "decode",
}  # fmt: skip
GAME_NAMESPACES = ("sim", "world", "land", "dungeon", "places", "account", "store", "bot", "physics", "view", "render")


def check_seam() -> None:
    """Fail if the session code uses more of the game than the seam."""
    wrong = []
    files = sorted({path for pattern in SESSION_FILES for path in ROOT.glob(pattern)})
    for path in files:
        where = path.relative_to(ROOT).as_posix()
        for number, line in enumerate(path.read_text().splitlines(), start=1):
            code = line.split("//")[0]
            included = re.match(r'\s*#include "([^"]+)"', code)
            if included:
                header = included.group(1)
                if header.split("/")[0] in (*GAME_NAMESPACES, "game", "interface") and (
                    header not in SEAM_HEADERS
                ):
                    wrong.append(f"{where}:{number}: includes {header}")
                continue
            for space in GAME_NAMESPACES:
                if re.search(rf"\b{space}::", code):
                    wrong.append(f"{where}:{number}: uses {space}::")
            for name in re.findall(r"\bgame::(\w+)", code):
                if name not in SEAM_NAMES:
                    wrong.append(f"{where}:{number}: uses game::{name}, which is not in SEAM_NAMES")
    if wrong:
        print("\n".join(wrong))
        fail(
            f"the session code uses more of the game than it may in {len(wrong)} places: "
            "see src/game/seam.h"
        )
    print(f"session code: {len(files)} files use only the seam")


# Code held to plain names and short comments, as the start of each path.
PLAIN_CODE = ("src/", "tools/")

# Yes-or-no functions may start with one of PREFIXES instead of a verb. Names
# that a library or a base class chose are left alone.
NAMING_CHECK = """
CustomChecks:
  - Name: function-starts-with-verb
    Query: |
      match functionDecl(
        isExpansionInFileMatching("(^|/)(PATHS)"),
        unless(isImplicit()), unless(isMain()),
        unless(cxxConstructorDecl()), unless(cxxDestructorDecl()), unless(cxxConversionDecl()),
        unless(cxxMethodDecl(isOverride())), unless(cxxMethodDecl(ofClass(isLambda()))),
        unless(matchesName("::operator[^:]*$")),
        unless(matchesName("::(VERBS)(_[a-z0-9_]*)?$")),
        unless(allOf(returns(booleanType()), matchesName("::(PREFIXES)_[a-z0-9_]*$")))
      ).bind("function")
    Diagnostic:
      - BindName: function
        Message: "function name must start with a verb from tools/function_verbs.txt"
        Level: Warning
"""


def write_tidy_config(folder: Path) -> Path:
    """Write .clang-tidy with the naming check added, and return its path."""
    listed = (ROOT / "tools" / "function_verbs.txt").read_text().splitlines()
    verbs = [line for line in listed if line and not line.startswith("#")]
    check = (
        NAMING_CHECK.replace("PATHS", "|".join(PLAIN_CODE))
        .replace("VERBS", "|".join(verbs))
        .replace("PREFIXES", "is|has|can|should")
    )
    config = folder / "clang-tidy.yaml"
    config.write_text((ROOT / ".clang-tidy").read_text() + check)
    return config


def list_scripts() -> list[str]:
    """The game's own scripts, without the type files, which are generated."""
    scripts = (path.relative_to(ROOT) for path in (ROOT / "assets").rglob("*.luau"))
    return sorted(path.as_posix() for path in scripts if "types" not in path.parts)


def list_shaders() -> list[str]:
    return sorted(path.relative_to(ROOT).as_posix() for path in SRC.rglob("*.slang"))


def check_comments() -> None:
    files = [path.relative_to(ROOT).as_posix() for path in source_files(".cpp", ".h")]
    plain = [file for file in files if file.startswith(PLAIN_CODE)]
    run([sys.executable, "tools/check_comments.py", *plain, *list_scripts(), *list_shaders()])


def check_function_names() -> None:
    """Check the names in scripts and shaders. clang-tidy checks those in C++."""
    run([sys.executable, "tools/check_function_names.py", *list_scripts(), *list_shaders()])


def check_saved_names() -> None:
    files = [path.relative_to(ROOT).as_posix() for path in source_files(".cpp", ".h")]
    in_src = [file for file in files if file.startswith("src/")]
    run([sys.executable, "tools/check_saved_names.py", *in_src])


def command_lint(args: argparse.Namespace) -> None:
    require_host(args)
    check_seam()
    check_comments()
    check_function_names()
    check_saved_names()
    toolchain, plan = prepare(args.config, host_target())
    tidy = str(toolchain.tool("clang-tidy"))
    config = write_tidy_config(plan.out_dir)

    def check(source: Path) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [tidy, "--quiet", "--experimental-custom-checks", f"--config-file={config}",
             "--checks=custom-*", "-p", str(plan.out_dir), str(source)],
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
    # The scripts, by Luau's own checker and linter: see tools/luaucheck.
    luaucheck = plan.programs["luaucheck"]
    # Ninja names its targets by their paths from the root, where it runs.
    target = luaucheck.relative_to(ROOT).as_posix()
    run([require_tool("ninja"), "-f", str(plan.ninja_file), target], quiet=True)
    run([str(luaucheck)])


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


def run(command: list[str], quiet: bool = False, env: dict[str, str] | None = None) -> None:
    """Run a command from the repository root; stop the build if it fails."""
    result = subprocess.run(command, cwd=ROOT, capture_output=quiet, text=True, env=env)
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
    if CACHE:
        os.environ.update(
            CCACHE_DIR=str(CACHE / "ccache"),
            CCACHE_MAXSIZE="4G",
            # A file's inputs are those the compiler lists in its depfile.
            # Left to look for them itself, ccache sees what is included but
            # may not see what is embedded, and so could answer with an old
            # shader.
            CCACHE_DEPEND="1",
            # The compiler is told by its version, not by when it was installed.
            CCACHE_COMPILERCHECK="%compiler% --version",
        )
    # When output goes to a file or a CI log, keep our messages in order with
    # those of the tools we run instead of holding them back until exit.
    sys.stdout.reconfigure(line_buffering=True)
    parser = argparse.ArgumentParser(description="Build ersatsz.")
    parser.add_argument("--config", choices=list(CONFIGS), default="debug")
    parser.add_argument(
        "--target", help=f"what to build for: by default this machine, {host_target().name}"
    )
    commands = parser.add_subparsers(dest="command")
    commands.add_parser("build", help="build everything (the default)")
    run_parser = commands.add_parser("run", help="build, then run a program")
    run_parser.add_argument("program", choices=[m.name for m in MODULES if m.program])
    run_parser.add_argument("args", nargs=argparse.REMAINDER)
    commands.add_parser("check", help="build, then verify the recorded checksums")
    commands.add_parser("package", help="build release and archive it into build/dist/")
    commands.add_parser("publish", help="seal what the game fetches where it fetches it from")
    commands.add_parser("lint", help="run clang-tidy over our C++ and check the Luau scripts")
    format_parser = commands.add_parser("format", help="run clang-format over our C++")
    format_parser.add_argument("--check", action="store_true", help="report, do not rewrite")
    commands.add_parser("clean", help="delete build/")
    args = parser.parse_args()

    handlers = {
        None: command_build,
        "build": command_build,
        "run": command_run,
        "check": command_check,
        "package": command_package,
        "publish": command_publish,
        "lint": command_lint,
        "format": command_format,
        "clean": command_clean,
    }
    handlers[args.command](args)


if __name__ == "__main__":
    main()
