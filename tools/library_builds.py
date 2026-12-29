"""Builds the libraries that have their own build files: SDL and curl with CMake, and
Vulkan for the Mac package."""

from __future__ import annotations

import hashlib
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

from tools.common import BUILD, CACHE, ROOT, Target, fail, get_host_target, require_tool, run
from tools.libraries import (
    CURL_DIR,
    CURL_SHA256,
    CURL_VERSION,
    MESA_SHA256,
    MESA_VERSION,
    SDL_DIR,
    SDL_SHA256,
    VULKAN_LOADER_SHA256,
    VULKAN_LOADER_VERSION,
    LIBRARIES,
    fetch,
    fetch_library,
    fetch_sdl,
)
from tools.toolchain import (
    MACOS_OLDEST,
    Toolchain,
    find_toolchain,
    get_standard_library_args,
    read_compiler_version,
)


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


def make_password_words() -> None:
    """Make the word list that zxcvbn is compiled with, if it is missing. The program that
    makes it runs on this machine, also when building for another system."""
    library = next(each for each in LIBRARIES if each.name == "zxcvbn")
    fetch_library(library)
    header = library.dir / "dict-src.h"
    if header.exists():
        return
    # On Windows, zxcvbn.c includes a header of its author's Visual Studio project.
    (library.dir / "stdafx.h").touch()
    program = library.dir / "dictgen"
    toolchain = find_toolchain()
    # It forgets to include <cstdint>, and LLVM's library has no strings of int.
    text = (library.dir / "dict-generate.cpp").read_text(encoding="utf-8")
    source = library.dir / "dictgen.cpp"
    source.write_text(text.replace("basic_string<int>", "basic_string<char32_t>"), encoding="utf-8")
    flags = ["-std=c++11", "-O2", "-w", "-stdlib=libc++", "-include", "cstdint"]
    libraries = get_standard_library_args(toolchain, get_host_target())
    run([str(toolchain.find_compiler("clang++")), *flags, "-o", str(program), str(source), *libraries])
    words = sorted(str(file) for file in library.dir.glob("words-*.txt"))
    unfinished = header.with_suffix(".new")
    run([str(program), "-o", str(unfinished), *words])
    unfinished.replace(header)
