"""The third-party code that the game uses: its versions, and downloading it.

LLVM is in tools/toolchain.py. tools/library_builds.py builds SDL, curl and the Mac's
Vulkan, and build.py compiles everything in LIBRARIES.
"""

from __future__ import annotations

import hashlib
import os
import shutil
import tarfile
import urllib.request
from dataclasses import dataclass
from pathlib import Path

from tools.common import BUILD, CACHE, ROOT, Target, fail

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

# The Vulkan in the Mac package (build_mac_vulkan): the loader, from the same release as
# the Vulkan-Headers in LIBRARIES, and Mesa for KosmicKrisp. Update Mesa together with
# Homebrew's, which the checks use.
VULKAN_LOADER_VERSION = "1.4.370.0"
VULKAN_LOADER_SHA256 = "9cee8f35624609197e5d9893867bd49b6be2c527099925bf782c916883abaff3"
MESA_VERSION = "26.3.3"
MESA_SHA256 = "36d5dd6f96244ceb3ab27e93cd20da63c8c57800151d032955d4d7adc81df025"

# The shader compiler, from the Slang project's own builds, downloaded into build/tools.
# There is one entry for each machine that we can build on.
SLANG_VERSION = "2026.24.2"
SLANG_BUILDS = {
    "linux-x86_64": (
        "linux-x86_64-glibc-2.28",
        "043e3a4e6ad9a22354e4eb7f4ee4738557f65c49bf6174d22b5369d45707c633",
    ),
    "linux-arm64": (
        "linux-aarch64-glibc-2.28",
        "fd9cd662183037efcd58c477d2d72c946c9063faaff35d5f06c6ab8acb7a39ee",
    ),
    "macos-arm64": (
        "macos-aarch64",
        "e32ec16326f23a1fe707d8006c185497f74e85075645ecf87c628d7d7b1f362f",
    ),
    "windows-x86_64": (
        "windows-x86_64",
        "b02d0ed88d9268734266d41f42b9b813aa55df7aef0d7356bce8f27eaf14bf60",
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
        version="0.751",
        sha256="d3646b335c301c2a178ebf4569d4e850941a98ae0a48c53e23d60ce002302112",
        # GitHub generates this archive from the tag. Luau does not publish another one.
        url="https://github.com/luau-lang/luau/archive/refs/tags/{version}.tar.gz",
        archive_dir="luau-{version}",
        marker="Sources.cmake",
        licence="LICENSE.txt",
        sources=tuple(f"{part}/src/*.cpp" for part in LUAU_PARTS),
        include_dirs=tuple(f"{part}/include" for part in LUAU_PARTS),
        public_include_dirs=("VM/include", "Compiler/include", "Ast/include", "Common/include"),
        flags=("-fno-math-errno",),
    ),
    # Luau's type checker and linter, from the same source. Only ersatsz-luaucheck uses
    # them.
    Library(
        name="LuauAnalysis",
        version="0.751",
        sha256="d3646b335c301c2a178ebf4569d4e850941a98ae0a48c53e23d60ce002302112",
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
    # Estimates how easy a password is to guess: a C version of Dropbox's zxcvbn. Its list
    # of words is made from text files (make_password_words in tools/library_builds.py).
    Library(
        name="zxcvbn",
        version="2.5",
        sha256="77d6c6ecb35952a8d8ce7f736b7a2bf466275c48210e309b73782d6b7e84dffd",
        url="https://github.com/tsyrogit/zxcvbn-c/archive/refs/tags/v{version}.tar.gz",
        archive_dir="zxcvbn-c-{version}",
        marker="zxcvbn.h",
        licence="LICENSE.txt",
        sources=("zxcvbn.c",),
        include_dirs=(".",),
        public_include_dirs=(".",),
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
    # Hashes the simulation. This is one header, and src/sim compiles it. XXH3 gives the
    # same result with SSE2, NEON and plain C.
    Library(
        name="xxHash",
        version="0.8.3",
        sha256="aae608dfe8213dfd05d909a57718ef82f30722c392344583d3f39050c7f29a80",
        url="https://github.com/Cyan4973/xxHash/archive/refs/tags/v{version}.tar.gz",
        archive_dir="xxHash-{version}",
        marker="xxhash.h",
        licence="LICENSE",
        sources=(),
        include_dirs=(),
        public_include_dirs=(".",),
    ),
    # Vulkan. The headers, volk and vk-bootstrap are released together with one version
    # number. VK_NO_PROTOTYPES is set because every call goes through volk, which loads
    # the machine's Vulkan library when the program starts.
    Library(
        name="Vulkan-Headers",
        version="1.4.370.0",
        sha256="e5c30210ffe513138552c12f5e3cc98224c9982df6ed93a4b7c76e7a8524ac1e",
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
        version="1.4.370.0",
        sha256="95a1baa6c87a59da748f16a8aa96e44e6b2a5ae37d5e4969d6a00f39a0024292",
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
        version="1.4.370",
        sha256="db09b6c93c653bb75b703e70cdad5011520d3dddf7c57ff0e95ad8758d585603",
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
    # Samples and blends animations. The offline part builds them as a model loads
    # (src/animation). Its tools, its own glTF and FBX readers and its skinning are left
    # out. The archive is big because it has the sample models.
    Library(
        name="ozz-animation",
        version="0.17.0",
        sha256="22b4401c77a2be68acb0a8aa2e857f94dbaccfed3ab25e304a1ddea4c546e86b",
        url="https://github.com/guillaumeblanc/ozz-animation/archive/refs/tags/{version}.tar.gz",
        archive_dir="ozz-animation-{version}",
        marker="include/ozz/animation/runtime/animation.h",
        licence="LICENSE.md",
        sources=("src/base/**/*.cc", "src/animation/runtime/*.cc", "src/animation/offline/*.cc"),
        include_dirs=("include", "src"),
        public_include_dirs=("include",),
    ),
    # Reads glTF files. This is one header, and src/animation compiles it.
    Library(
        name="cgltf",
        version="1.15",
        sha256="84e352092e5cd6aab7f66de62ddb66beb5e6f18d412ca9d12950d7a55bfef25a",
        url="https://github.com/jkuhlmann/cgltf/archive/refs/tags/v{version}.tar.gz",
        archive_dir="cgltf-{version}",
        marker="cgltf.h",
        licence="LICENSE",
        sources=(),
        include_dirs=(),
        public_include_dirs=(".",),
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
    # Leave out the archive's file times, so that Ninja sees a new version as newer than
    # the objects of the old one.
    with tarfile.open(archive) as tar:
        tar.extractall(
            unpacked, filter=lambda member, path: tarfile.data_filter(member, path).replace(mtime=None)
        )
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
        fail(f"no Slang compiler is listed for {host.name}; see SLANG_BUILDS in tools/libraries.py")
    build, sha256 = SLANG_BUILDS[host.name]
    name = f"slang-{SLANG_VERSION}-{build}"
    url = f"https://github.com/shader-slang/slang/releases/download/v{SLANG_VERSION}/{name}.tar.gz"
    dest = BUILD / "tools" / name
    slangc = dest / "bin" / ("slangc" + host.exe_suffix)
    fetch(name, url, sha256, dest, str(slangc.relative_to(dest)), bare=True)
    return slangc
