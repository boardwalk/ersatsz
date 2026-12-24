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
                                         Luau's type checker, and names and comments
    uv run build.py format               format the C++ with clang-format (--check only
                                         reports)
    uv run build.py clean                delete build/

Each build finds the pinned LLVM, builds SDL and curl in vendor/ with their own CMake
files, writes a Ninja file for our code and the other libraries in vendor/ (see
LIBRARIES), and runs Ninja. The game is in src/, and the programs for checking it and
working on it are in checks/ and tools/. A pinned Slang compiler, downloaded into
build/tools, compiles the shaders.

uv supplies Python, Ninja and CMake at the versions in uv.lock. Only LLVM has to be
installed on the machine.

ERSATSZ_CACHE can name a folder that is shared between checkouts, for CI. It keeps the
downloads, the built SDL and curl, and ccache's files. Everything in it can be deleted
at any time.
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

# Every machine builds with this major version of Clang, so that warnings and generated
# code are the same everywhere.
LLVM_MAJOR = 23

# Windows programs are built on Linux with llvm-mingw. One release has Clang at
# LLVM_MAJOR for x86_64-w64-mingw32, mingw-w64's headers and import libraries, the UCRT
# and libc++. It is downloaded into build/tools.
LLVM_MINGW_VERSION = "20261215"
LLVM_MINGW_BUILD = "ucrt-ubuntu-22.04-x86_64"
LLVM_MINGW_SHA256 = "7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be"

# Downloaded into vendor/SDL if that folder is missing. An existing folder is used as it
# is, so it can be patched. To change the version, delete vendor/SDL and change these
# two lines.
SDL_VERSION = "3.4.22"
SDL_SHA256 = "60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427"
SDL_DIR = ROOT / "vendor" / "SDL"

# Downloaded into vendor/curl in the same way.
CURL_VERSION = "8.24.0"
CURL_SHA256 = "879678355aba249bff88332d297dae28c606dbd435720faa52d166c2abf15ef4"
CURL_DIR = ROOT / "vendor" / "curl"

# The oldest macOS that the game runs on. Its Vulkan driver, KosmicKrisp, needs Metal 4.
MACOS_OLDEST = "26.0"

# The Vulkan in the Mac package (build_mac_vulkan): the loader, from the same release as
# the Vulkan-Headers in LIBRARIES, and Mesa for KosmicKrisp. Update Mesa together with
# Homebrew's, which the checks use.
VULKAN_LOADER_VERSION = "1.4.363.0"
VULKAN_LOADER_SHA256 = "941eff558fc74f248745fb7df367640cf89a8457f216dae498a74ae14b6ba6f7"
MESA_VERSION = "26.3.2"
MESA_SHA256 = "a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d"

# The shader compiler, from the Slang project's own builds, downloaded into build/tools.
# There is one entry for each machine that we can build on.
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
    """A third-party library that our own Ninja file compiles, so that it gets the same
    determinism flags as our code. It is downloaded into vendor/<name> in the same way
    as SDL."""

    name: str
    version: str
    sha256: str
    url: str
    # The archive's top-level folder, and a file that exists if vendor/<name> is
    # complete.
    archive_dir: str
    marker: str
    # The licence file, relative to vendor/<name>. It is shipped with the programs.
    licence: str
    # The files to compile (none for a header-only library), and the include folders for
    # them, relative to vendor/<name>.
    sources: tuple[str, ...]
    include_dirs: tuple[str, ...]
    # The include folders for modules that use the library.
    public_include_dirs: tuple[str, ...]
    # Defined for the library and for every module that uses it, because these change
    # its headers.
    defines: tuple[str, ...] = ()
    # The same, but only in configurations with assertions (no NDEBUG), or with a
    # sanitizer.
    assert_defines: tuple[str, ...] = ()
    sanitizer_defines: tuple[str, ...] = ()
    # Only for compiling the library itself.
    flags: tuple[str, ...] = ()
    std: str = "c++17"
    # Other libraries whose headers this one needs. Modules that use this library get
    # them too.
    uses: tuple[str, ...] = ()
    # The folder in vendor/, if it is not the name. Used for a second part of a library
    # that is downloaded once.
    vendor: str = ""

    @property
    def dir(self) -> Path:
        return ROOT / "vendor" / (self.vendor or self.name)


LUAU_PARTS = ("Common", "Ast", "Bytecode", "Compiler", "VM")

LIBRARIES = [
    # The scripting language. Only the parts that compile and run scripts are built,
    # without the type checker, the native code generator and the command-line tools.
    Library(
        name="Luau",
        version="0.749",
        sha256="ba0305786382ea428a79cf6db3a89fef7ae56e129e188cd7d0d791949c21f031",
        # GitHub generates this archive from the tag. Luau does not publish another one.
        url="https://github.com/luau-lang/luau/archive/refs/tags/{version}.tar.gz",
        archive_dir="luau-{version}",
        marker="Sources.cmake",
        licence="LICENSE.txt",
        sources=tuple(f"{part}/src/*.cpp" for part in LUAU_PARTS),
        include_dirs=tuple(f"{part}/include" for part in LUAU_PARTS),
        public_include_dirs=("VM/include", "Compiler/include"),
        flags=("-fno-math-errno",),
    ),
    # Luau's type checker and linter, from the same source. Only ersatsz-luaucheck uses
    # them.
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
    # Physics. JPH_CROSS_PLATFORM_DETERMINISTIC gives the same results with every
    # compiler and processor, and makes it slightly slower. No processor extensions are
    # enabled, so it runs on any x86-64 or ARM64 machine.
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
    # The database of the store: a memory-mapped file that is never left half-written.
    # Only its two C files are used, without the tools, the tests and the optional
    # encryption.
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
    # Encryption for the network: one C file with X25519, ChaCha20, Poly1305 and
    # BLAKE2b, in the public domain. Its tests and optional parts are left out.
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
    # Compression for the network: Zstandard. With a dictionary of typical messages,
    # even a packet of a hundred bytes gets smaller. Only the compressor and
    # decompressor are built, without the old formats, the dictionary builder, the tools
    # and the x86-64 assembly.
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
    # Vulkan. The headers, volk and vk-bootstrap are released together with one version
    # number. VK_NO_PROTOTYPES is set because every call goes through volk, which loads
    # the machine's Vulkan library when the program starts.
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
    # Chooses a graphics device, and creates the instance, device and swapchain.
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
        std="c++23",
        uses=("Vulkan-Headers",),
    ),
    # Reads the outlines, widths and kerning of TrueType fonts. This is one header, and
    # src/text compiles its implementation. stb has no releases, so this is a commit.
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
    # Vulkan Memory Allocator. This is one header, and src/render compiles its
    # implementation.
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
    # Tracy, the profiler. Its version must match the viewer in the AUR, because the two
    # have to use the same protocol. It is only active in the profile configuration, and
    # compiles to nothing in the others. It loads Vulkan's functions through
    # vkGetInstanceProcAddr, like the renderer.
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
    """A font that is built into the client. The font and its licence are downloaded
    into vendor/fonts/, which the compiler gets as an #embed folder (see
    src/text/noto_sans.h)."""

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

# Noto Sans 2.015 without hinting, for the text of the interface. The project's releases
# are archives of every weight and width, but its website has each font as one file. The
# commit that last changed that file is pinned here.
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

# AMD's FidelityFX SDK 2.4.0: the shaders of the FSR 3.1 upscaler and of RCAS from FSR
# 1, which src/render/fsr3.slang and src/render/present.slang include. The files are
# downloaded one by one from the release's commit, because the SDK's archive has about
# 200 MB of libraries and samples. They keep their places from the SDK's
# Kits/FidelityFX, because they include each other by relative path. Each file has the
# MIT licence at its top.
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

# The checksum that checks/sim must print after CHECK_TICKS ticks. It covers every tick
# of several runs with fixed inputs: along a course made in checks/sim, through the
# first dungeon and across the trial land. Every machine and configuration must print
# the same value. After an intended change to the simulation, the course, the dungeon,
# the land or the inputs, run the check and copy the new value here.
CHECK_TICKS = 3600
CHECK_CHECKSUM = "346684a52f943710"

# The checksum that checks/script must print, for the results of number arithmetic in a
# Luau script. It must also be the same on every machine.
SCRIPT_CHECKSUM = "c3095fc16ff337c7"

# The frames that `build.py check` draws: the picture's name in checks/pictures, and the
# client's arguments. A failed check prints the folder with its frames. After an
# intended change, replace a picture with
#   uv run tools/compare_images.py --update FRAME.png checks/pictures/NAME.png
RENDER_CHECK_SIZE = "640x360"

# The check that is also recorded, and then replayed up to the same frame. The client
# reports if the replayed world differs. The replay has its own picture, because its
# camera is one tick behind and less precise.
REPLAYED_CHECK = "dungeon"

RENDER_CHECKS = {
    "dungeon": ["--scene", "dungeon", "--frames", "520"],
    # The map of the dungeon, opened in the first room.
    "map": ["--scene", "dungeon", "--frames", "300", "--open-map"],
    "land": ["--scene", "land", "--frames", "30"],
    # Light and dark text over the world, at the interface's sizes, drawn by a script.
    "text": ["--scene", "land", "--frames", "30", "--interface", "text_sample"],
    # Large text, and text with an outline, a shadow and a glow.
    "display": ["--scene", "land", "--frames", "30", "--interface", "display_sample"],
    # Every widget of the interface toolkit, in a window over the world.
    "widgets": ["--scene", "land", "--frames", "30", "--interface", "gallery"],
    # The main menu.
    "menu": ["--scene", "menu", "--frames", "30", "--interface", "main"],
    # The exit of a generated dungeon, with the view through its doorway.
    "doorway": [
        "--scene", "made", "--frames", "3850", "--camera", "-0.7,0.15,6",
    ],  # fmt: skip
}
RENDER_CHECK_REFERENCES = ROOT / "checks" / "pictures"
# The game's own files in a package, as patterns under assets/. They get the same places
# next to the program (src/assets). Large files are not included: the game downloads
# them, as listed in the manifest (see build.py publish).
SHIPPED_ASSETS = ("interface/*.luau", "kinds/*.luau", "planner.luau", "fetched.txt")
# The files under assets/ that the game downloads, the folder where publish puts them in
# sealed form, the address where the game gets them, and the number of days that an
# unused file stays there for older releases.
FETCHED_ASSETS = ("world.map",)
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
    # Positions, pieces and levels.
    Module("world"),
    # The land, made from the map of the world.
    Module("land"),
    # Dungeons, generated or made by hand.
    Module("dungeon"),
    # The sites that are placed in the world near players.
    Module("places"),
    Module("physics", libraries=("Jolt",)),
    Module("sim", libraries=("Jolt", "Luau")),
    Module("bot"),
    # Values as bytes and text, for saving and sending, and the store.
    Module("record"),
    Module("store", libraries=("lmdb",)),
    # Accounts: names, passwords and their saved data.
    Module("account", libraries=("monocypher",)),
    # The game's part of a session: its messages, their effects on the simulation, and
    # the worlds of clients.
    Module("game", libraries=("Luau",)),
    # Sessions: hosting, following, predicting and connections.
    Module("session"),
    # The network transport, which sends bytes between machines.
    Module("net", libraries=("monocypher", "zstd")),
    Module("render", libraries=("volk", "vk-bootstrap", "VulkanMemoryAllocator", "tracy")),
    Module("text", libraries=("stb",)),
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
    # --- The checks. `build.py check` runs all of them except land.
    Module("checks", folder="checks/common"),
    define_check("sim", uses=("logging", "assets", "record", "world", "land", "dungeon", "places", "physics", "sim", "bot")),
    define_check("script", libraries=("Luau",)),
    define_check("world", uses=("record", "world", "land", "dungeon", "places")),
    define_check("net", uses=("net",)),
    define_check("logging", uses=("logging",)),
    define_check("files"),
    define_check("fault", uses=("settings",)),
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
            "record", "store", "world", "land", "dungeon", "places", "physics", "sim", "bot", "account", "session", "game",
            "net",
        ),  # fmt: skip
    ),
    # Run this one by hand, because it takes long.
    define_check(
        "land",
        uses=(
            "logging", "work", "assets",
            "view", "render", "image", "record", "store", "world", "land", "dungeon", "places", "physics", "sim", "bot",
            "account", "session", "game", "net",
        ),  # fmt: skip
    ),
    # --- The tools.
    # Makes the map of the world.
    define_tool("mapgen", "ersatsz-mapgen", uses=("record", "world", "land", "dungeon", "places", "image")),
    # Shows and changes the contents of a store as text.
    define_tool("store", "ersatsz-store", name="storetool", uses=("logging", "record", "store", "account", "net")),
    # Seals a file that the game downloads, for `build.py publish`.
    define_tool("seal", "ersatsz-seal", name="sealtool", uses=("seal",)),
    # Runs Luau's type checker and linter on the scripts, for `build.py lint`.
    define_tool(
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

# --- Target and toolchain -----------------------------------------------------


@dataclass(frozen=True)
class Target:
    """The machine that the programs run on: this one, or Windows when building on
    Linux. The code below uses this instead of checking the current machine."""

    os: str  # "macos", "linux" or "windows"
    arch: str  # "arm64" or "x86_64"

    @property
    def name(self) -> str:
        return f"{self.os}-{self.arch}"

    @property
    def exe_suffix(self) -> str:
        return ".exe" if self.os == "windows" else ""


def get_host_target() -> Target:
    systems = {"Darwin": "macos", "Linux": "linux", "Windows": "windows"}
    machines = {"arm64": "arm64", "aarch64": "arm64", "x86_64": "x86_64", "AMD64": "x86_64"}
    try:
        return Target(systems[platform.system()], machines[platform.machine()])
    except KeyError:
        fail(f"unsupported host: {platform.system()} {platform.machine()}")


def choose_target(name: str | None) -> Target:
    """Return the target from the command line, which is this machine by default."""
    host = get_host_target()
    if name is None or name == host.name:
        return host
    if name == "windows-x86_64" and host.name == "linux-x86_64":
        return Target("windows", "x86_64")
    fail(f"cannot build for {name} on {host.name}")


@dataclass(frozen=True)
class Toolchain:
    root: Path  # The LLVM installation, with its tools in root/bin.
    # The prefix of the compiler's name when building for another system, as in
    # x86_64-w64-mingw32-clang++.
    triple: str = ""

    def find_tool(self, name: str) -> Path:
        return self.root / "bin" / (name + (".exe" if os.name == "nt" else ""))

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
        major = read_clang_major(toolchain.find_tool("clang++"))
        if major == LLVM_MAJOR:
            return toolchain
        if major is not None:
            seen.append(f"  {root} has Clang {major}")
    fail(
        f"LLVM {LLVM_MAJOR} not found. Install it (macOS: brew install llvm@{LLVM_MAJOR}; "
        f"Linux: apt.llvm.org; Windows: the LLVM {LLVM_MAJOR} installer), or set ERSATSZ_LLVM "
        f"to its install directory.\n" + "\n".join(seen)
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
        fail(f"{name} has Clang {major}, not {LLVM_MAJOR}; see LLVM_MINGW_VERSION in build.py")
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
            return args
    fail(f"libc++.a not found under {toolchain.root / 'lib'}")


# --- Libraries built by their own CMake ---------------------------------------


@dataclass(frozen=True)
class Built:
    """A static library that was built with its own CMake files (build_with_cmake)."""

    include_dir: Path
    library: Path
    licence: Path
    # Extra compiler arguments for files that include its headers.
    flags: list[str]
    # Linker arguments for programs that use it: the library and what it needs.
    link_args: list[str]


def download(url: str, sha256: str, name: str) -> Path:
    """Return the file at url, and download it as name if that has not been done yet."""
    downloads = (CACHE or BUILD) / "downloads"
    downloads.mkdir(parents=True, exist_ok=True)
    # The cache also has the hash in the name, because it may have several versions.
    file = downloads / (f"{sha256[:16]}-{name}" if CACHE else name)
    if not file.exists():
        print(f"Fetching {url}")
        # Download under a temporary name, because another job may use the cache.
        partial = file.with_name(f"{file.name}.{os.getpid()}.part")
        urllib.request.urlretrieve(url, partial)
        partial.replace(file)
    digest = hashlib.sha256(file.read_bytes()).hexdigest()
    if digest != sha256:
        file.unlink()
        fail(f"{file.name} has SHA-256 {digest}, expected {sha256}")
    return file


def fetch(name: str, url: str, sha256: str, dest: Path, marker: str, bare: bool = False) -> None:
    """Download and unpack an archive into dest, if it is not there yet.

    name is the archive's top-level folder. If bare is set, the archive has no such
    folder, and name is only used for the download. marker is a file that exists if dest
    is complete.
    """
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
    """Download one file to dest, if it is not there yet."""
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


def read_fidelityfx_licence() -> bytes:
    """Return the MIT licence at the top of AMD's files as text."""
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
    """Download the Slang compiler for this machine."""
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
    """Build a static library with its own CMake files, and install it under build/deps.

    The library's own Ninja file decides what is out of date, so changes to its source
    are noticed. pc is the name of its pkg-config file, licence is its licence file in
    source, and sha256 is the hash of the downloaded source.
    """
    work = BUILD / "deps" / target.name / name
    build_dir = work / "build"
    prefix = work / "install"
    ninja = require_tool("ninja")
    cmake = require_tool("cmake")

    configure = [
        cmake, "-S", str(source), "-B", str(build_dir), "-G", "Ninja",
        f"-DCMAKE_MAKE_PROGRAM={ninja}",
        f"-DCMAKE_C_COMPILER={toolchain.find_compiler('clang')}",
        f"-DCMAKE_CXX_COMPILER={toolchain.find_compiler('clang++')}",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        f"-DCMAKE_INSTALL_PREFIX={prefix}",
        "-DCMAKE_INSTALL_LIBDIR=lib",
        "-DBUILD_SHARED_LIBS=OFF",
        *options,
    ]  # fmt: skip
    if target.os == "macos":
        configure.append(f"-DCMAKE_OBJC_COMPILER={toolchain.find_tool('clang')}")
        configure.append(f"-DCMAKE_OSX_DEPLOYMENT_TARGET={MACOS_OLDEST}")
    if target != get_host_target():
        configure += [
            "-DCMAKE_SYSTEM_NAME=Windows",
            f"-DCMAKE_SYSTEM_PROCESSOR={target.arch}",
            f"-DCMAKE_RC_COMPILER={toolchain.find_compiler('windres')}",
        ]
    configured_with = work / "configure-args.txt"
    wanted = "\n".join(configure)
    kept = None
    if CACHE:
        # Everything that affects the result. With a cache, the source is unchanged, so
        # its hash is enough. The system matters because CMake looks for libraries in
        # it.
        system = Path("/etc/os-release")
        inputs = "\n".join([
            wanted, sha256, read_compiler_version(toolchain),
            system.read_text() if system.exists() else platform.platform(),
        ])  # fmt: skip
        kept = CACHE / "built" / f"{name}-{hashlib.sha256(inputs.encode()).hexdigest()[:32]}"
        if kept.exists():
            return find_built_library(name, kept, pc, source / licence)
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
        # Usually there is nothing to do, so print nothing unless something was
        # compiled.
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
            # Another job has just added the same library.
            shutil.rmtree(partial)
        prefix = kept
    return find_built_library(name, prefix, pc, source / licence)


def find_built_library(name: str, prefix: Path, pc: str, licence: Path) -> Built:
    """Return the library that build_with_cmake installed under prefix."""
    # A static library does not bring its own dependencies. Its pkg-config file lists
    # them, together with the compiler arguments for its headers. The library itself is
    # linked by its path.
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
    """Build libcurl for HTTP, and for file:// addresses in the checks. TLS and all
    other protocols are left out, so it is small and needs no other libraries."""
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
    """The Vulkan libraries in the Mac package."""

    loader: Path
    driver: Path
    manifest: Path  # The file that tells the loader about the driver.
    licences: dict[str, Path]


def build_mac_vulkan(toolchain: Toolchain, target: Target) -> MacVulkan:
    """Build the Vulkan loader and Mesa's KosmicKrisp, a driver that uses Metal.

    macOS has neither. Homebrew's versions are good enough for building and checking,
    but its KosmicKrisp needs other Homebrew libraries. The ones built here only need
    the system.

    Mesa is built twice. The driver has shaders in OpenCL C, which three of Mesa's
    programs compile during the build, and these need LLVM and the SPIR-V libraries. The
    first build makes the three programs. The second one uses them to build the driver,
    which then does not need those libraries.
    """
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

    # Build in one folder, and collect the results in another. That one gets its final
    # name last, so that an interrupted build is not used.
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

    def put_on_path(first: Path) -> dict[str, str]:
        return dict(environment, PATH=f"{first}{os.pathsep}{environment['PATH']}")

    print("Building the programs that compile KosmicKrisp's shaders")
    compilers = [
        "src/compiler/clc/mesa_clc",
        "src/compiler/spirv/vtn_bindgen2",
        "src/kosmickrisp/clc/kk_clc",
    ]
    first = work / "mesa-compilers"
    with_llvm = put_on_path(toolchain.root / "bin")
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
    with_programs = put_on_path(programs)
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
    """Read the fields of a pkg-config file, and expand its ${variables}."""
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
                fail(f"{plan.programs[name].name} failed (exit code {result.returncode})")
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
        command = [
            plan.programs["client"], "--headless", "--validate", *arguments,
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
            "--replay", str(get_recording_path(output)), "--frames", frames,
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
    run(["ditto", "-c", "-k", "--keepParent", str(app), str(archive)])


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
        file_hash, size, how = result.stdout.split()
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


# Keeps the session code separate from the game. It may use only SEAM_NAMES from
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
    """Fail if the session code uses more of the game than SEAM_NAMES."""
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
            f"the session code uses parts of the game that it must not, in {len(wrong)} places; "
            "see src/game/seam.h"
        )
    print(f"session code: {len(files)} files, no problems")


# Keeps the code from reading the clock wherever it likes. Each pattern may appear only
# in the files after it. See src/timing/timing.h.
CLOCK_READS = {
    r"\b(steady_clock|system_clock|high_resolution_clock|clock_gettime|gettimeofday|SDL_GetTicks(NS)?"
    r"|SDL_GetPerformanceCounter)\b": ("src/timing/timing.h", "src/bindings/event_time.cpp"),
    r"\btiming::(get_time\b|Clock::)": (
        "src/bindings/event_time.cpp",
        # The frame loop, the server's loop, and the pace of ticks while connecting.
        "src/client/main.cpp",
        "src/client/hosts.cpp",
        "src/client/host_connection.cpp",
    ),
}


def check_clock_reads() -> None:
    """Fail if a file reads the clock that is not listed in CLOCK_READS."""
    files = list_source_files(".cpp", ".h")
    wrong = []
    for path in files:
        where = path.relative_to(ROOT).as_posix()
        text = path.read_text()
        for pattern, allowed in CLOCK_READS.items():
            if where in allowed:
                continue
            for found in re.finditer(pattern, text):
                number = text.count("\n", 0, found.start()) + 1
                wrong.append(f"{where}:{number}: reads the clock with {found[0]}")
    if wrong:
        print("\n".join(wrong))
        fail(
            f"the clock is read in {len(wrong)} places where it must not be; pass the frame's time, "
            "or use Stopwatch or Deadline from src/timing/timing.h"
        )
    print(f"clock reads: {len(files)} files, no problems")


# The most lines a file may have, and the ceilings of files that were longer when this
# was added. Split a file that reaches its limit, or decide to raise its ceiling.
MAX_LINES = 1000
LINE_CEILINGS = {
    "src/render/renderer.cpp": 2950,
    "checks/world/main.cpp": 3050,
    "checks/host/main.cpp": 2350,
    "build.py": 2200,
    "assets/interface/ui.luau": 1800,
    "src/sim/sim.cpp": 1600,
    "src/client/main.cpp": 1550,
    "src/game/host.cpp": 1500,
    "checks/sim/main.cpp": 1400,
    "src/dungeon/generator.cpp": 1400,
    "src/client/seat.cpp": 1250,
    "src/sim/objects.cpp": 1250,
    "src/interface/host.cpp": 1150,
    "src/land/map_land.cpp": 1150,
}
# A ceiling must come down once a file is this far below it.
MAX_LINES_TO_SPARE = 100


def list_limited_files() -> list[str]:
    code = [path.relative_to(ROOT).as_posix() for path in list_source_files(".cpp", ".h")]
    tools = [path.relative_to(ROOT).as_posix() for path in (ROOT / "tools").glob("*.py")]
    return ["build.py", *code, *tools, *list_scripts(), *list_shaders()]


def check_lengths() -> None:
    """Fail if a file is longer than its limit, or a ceiling is higher than needed."""
    files = list_limited_files()
    wrong = [f"{name}: is in LINE_CEILINGS, but there is no such file" for name in LINE_CEILINGS.keys() - files]
    for name in files:
        lines = len((ROOT / name).read_text().splitlines())
        limit = LINE_CEILINGS.get(name, MAX_LINES)
        if lines > limit:
            wrong.append(f"{name}: has {lines} lines, but its limit is {limit}")
        elif name in LINE_CEILINGS and lines <= MAX_LINES:
            wrong.append(f"{name}: has {lines} lines, so it no longer needs a ceiling")
        elif name in LINE_CEILINGS and limit - lines > MAX_LINES_TO_SPARE:
            wrong.append(f"{name}: has {lines} lines, so lower its ceiling of {limit}")
    if wrong:
        print("\n".join(wrong))
        fail(f"{len(wrong)} problems with the lengths of files; see LINE_CEILINGS in build.py")
    print(f"lengths: {len(files)} files, no problems")


# Functions that return a boolean may also start with one of PREFIXES. Names from
# libraries and base classes are allowed.
NAMING_CHECK = """
CustomChecks:
  - Name: function-starts-with-verb
    Query: |
      match functionDecl(
        isExpansionInFileMatching("(^|/)(src|checks|tools)/"),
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
        NAMING_CHECK.replace("VERBS", "|".join(verbs))
        .replace("PREFIXES", "is|has|can|should")
    )
    config = folder / "clang-tidy.yaml"
    config.write_text((ROOT / ".clang-tidy").read_text() + check)
    return config


def list_scripts() -> list[str]:
    """Return all of our scripts except the generated type files."""
    found = (path for folder in ("assets", "checks", "tools") for path in (ROOT / folder).rglob("*.luau"))
    scripts = (path.relative_to(ROOT) for path in found)
    return sorted(path.as_posix() for path in scripts if "types" not in path.parts)


def list_shaders() -> list[str]:
    return sorted(path.relative_to(ROOT).as_posix() for path in SRC.rglob("*.slang"))


def check_comments() -> None:
    files = [path.relative_to(ROOT).as_posix() for path in list_source_files(".cpp", ".h")]
    run([sys.executable, "tools/check_comments.py", *files, *list_scripts(), *list_shaders()])


def check_function_names() -> None:
    """Check the names in scripts and shaders. clang-tidy checks those in C++."""
    run([sys.executable, "tools/check_function_names.py", *list_scripts(), *list_shaders()])


def check_saved_names() -> None:
    files = [path.relative_to(ROOT).as_posix() for path in list_source_files(".cpp", ".h")]
    in_src = [file for file in files if file.startswith("src/")]
    run([sys.executable, "tools/check_saved_names.py", *in_src])


def run_lint_command(args: argparse.Namespace) -> None:
    require_host(args)
    check_seam()
    check_clock_reads()
    check_lengths()
    check_comments()
    check_function_names()
    check_saved_names()
    toolchain, plan = prepare(args.config, get_host_target())
    tidy = str(toolchain.find_tool("clang-tidy"))
    config = write_tidy_config(plan.out_dir)

    def run_clang_tidy(source: Path) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [tidy, "--quiet", "--experimental-custom-checks", f"--config-file={config}",
             "--checks=custom-*", "-p", str(plan.out_dir), str(source)],
            cwd=ROOT, capture_output=True, text=True,
        )  # fmt: skip

    failed = 0
    with concurrent.futures.ThreadPoolExecutor() as pool:
        for source, result in zip(sources := list_source_files(".cpp"), pool.map(run_clang_tidy, sources)):
            if result.returncode != 0 or result.stdout.strip():
                failed += 1
                print(result.stdout + result.stderr, end="")
    if failed:
        fail(f"clang-tidy: problems in {failed} of {len(sources)} files")
    print(f"clang-tidy: {len(sources)} files, no problems")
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
