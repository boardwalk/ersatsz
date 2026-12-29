---
name: windows-build
description: 2026-12-21 — Windows is cross-built on Linux with llvm-mingw and packaged as a zip, in CI on request, first run on real Windows 2026-12-26; the user's decisions, what the port took, and how I tried it under Wine by hand
metadata:
  type: project
---

**The user's decisions (2026-12-21):** cross-build Windows on the Linux runner. "Testing against wine does not seem worth it. Let's skip running checks for the Windows build." Downloads went to plain HTTP with curl built in everywhere, rather than shipping curl's Windows DLL (see [[assets-and-downloads]]).

**How it is built:** `uv run build.py --target windows-x86_64 [package]`, only from linux-x86_64 (`chosen_target`). llvm-mingw (`LLVM_MINGW_VERSION`, UCRT, Clang at `LLVM_MAJOR`) is downloaded into build/tools; SDL and curl are built for it by their own CMake (`CMAKE_SYSTEM_NAME=Windows`). Only the shipped program (`ersatsz.exe`) is built, since nothing here runs the checks and tools. `run`, `check`, `lint` and `publish` refuse another target. The root compile_commands.json stays the host's. Linked `-static` (libc++, unwinder, winpthreads), plus `-lws2_32 -lsecur32` (sockets; Tracy's `GetUserNameExA`). SDL makes it a GUI program (`-mwindows`). It needs only Windows' own DLLs. The package is a zip; CI builds it on request and adds it to the Linux archive's release ([[builds-on-request]]).

**What the port took:** `net/udp.cpp` on Winsock (WSAStartup once, `ioctlsocket` with `FIONBIO` cast to long, `SIO_UDP_CONNRESET` off so an ICMP reply does not read as a failed receive); `fault.cpp` with an unhandled-exception filter, unwinding by `RtlLookupFunctionEntry`/`RtlVirtualUnwind` from the failing context, a `SIGABRT` handler, and `SetThreadStackGuarantee`; `assets.cpp` with `GetModuleFileNameW` and `%LOCALAPPDATA%\ersatsz\assets`. The data folder is SDL's (`AppData\Roaming\ersatsz`). `tools/symbolize.py` adds a PE file's linked image base to the offsets; reading the base from memory gives the load address, as Windows rewrites it.

**Tried under Wine by hand, not as a check:** with `WINEPREFIX` in the scratchpad, `WINEDLLOVERRIDES="mscoree,mshtml="`, `WINEDEBUG=-all`, no `--validate` (Wine has no Windows validation layers), and the screenshot path through `winepath -w`. Every check picture matched its reference within tolerance on RADV through Wine. Both crash kinds were caught and symbolized (with a throwaway patch, reverted). The user installed it from Steam on real Windows on 2026-12-26, and everything seemed to work ([[steam-uploads]]).

**Saving does not work under Wine (seen 2026-12-29, Wine 11.23):** LMDB cannot open a world there ("Access denied"), in any folder, so only scenes without a saved world can be tried. It is not looked into further. Real Windows saved worlds on 2026-12-26.
