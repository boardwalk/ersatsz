---
name: mac-build
description: 2026-12-21 — the user definitely wants a Mac build, possibly soon; don't leave Mac debt for the end; they can make a Mac environment available on request
metadata:
  type: project
---

Said by the user on 2026-12-21: "definitely want a Mac build, even if we're not actively working on it right now. We may very soon. I don't want to leave it until the end and have a lot of debt there." And: "If you need something a Mac environment, I can make one available. But if it's basically the same method that bzr used, then it will work."

**Why:** leaving portability to the end piles up debt.

**How to apply:** when choosing Vulkan features, libraries or system calls, check they exist on the Mac. bzr's Mac build runs on KosmicKrisp (Mesa's Vulkan over Metal), which has multi-draw indirect and indirect draw counts (bzr commit 404bedaf2 requires both). Where something cannot be checked from here, say so and ask for the Mac environment rather than guess. The code already has macOS branches for the program's own path, the cache folder and libcurl's name ([[assets-and-downloads]]).

**2026-12-21, built and checked on a Mac:** the user lent `zeropoint.ersatsz.com` (M1 Max, macOS 27, arm64), with a forgejo-runner in host mode labelled `macos` (`/opt/homebrew/etc/forgejo-runner/config.yaml`; ask before changing anything there). Homebrew provides git-lfs (the first CI run needed it; the user installed it), llvm@23 (with a static libc++), cmake, ninja, uv, vulkan-loader, vulkan-validationlayers and mesa (KosmicKrisp, lavapipe), plus MoltenVK. SSH's plain shell lacks Homebrew's path: `eval "$(/opt/homebrew/bin/brew shellenv)"`. The CI job `macos` builds and runs the debug and release checks (5–6 s each once built). Every picture matched on the GPU via KosmicKrisp, and the simulation checksums were the same as Linux's. I tried things there by rsyncing the working tree into `~/ersatsz-scratch` with `HOME` pointed into it; the user agreed to that folder, and it is mine to delete.

What it took, in case it comes back:
- `<ucontext.h>` is refused without `_XOPEN_SOURCE`; `<sys/ucontext.h>` instead.
- **Mixed libc++:** the program's statically linked libc++ was exported partly as weak symbols, and dyld joined them with the system's libc++ (`malloc: pointer being freed was not allocated` in `~ios_base`). Fix: `-Wl,-no_exported_symbols`.
- The loader is not where macOS looks: `render::vulkan_library()` gives Homebrew's by path to volk and to SDL (`SDL_HINT_VULKAN_LIBRARY`), and sets `VK_DRIVER_FILES` to KosmicKrisp unless already set, since the loader may take MoltenVK otherwise. The packaged app carries its own instead (below).
- Homebrew's validation layer names its dylib without a folder, so `build.py`'s `drawing_environment()` sets `DYLD_FALLBACK_LIBRARY_PATH` to include `/opt/homebrew/lib`.
- KosmicKrisp has no `fillModeNonSolid`, so the wires view is off where the device cannot draw edges. Nothing else the renderer needs was missing.

**2026-12-21, packaged:** on a Mac `uv run build.py package` makes `build/dist/ersatsz.app` and its zip (6.5 MB). `build_mac_vulkan` builds the loader and Mesa's KosmicKrisp from source, bzr's method; 3 min 39 s for everything from nothing on the M1 Max. CI's `macos-package` job runs after `linux` and `macos` both pass on a push to main and adds the zip to `latest` (`publish_release.py --add`, which does nothing if `latest` has moved on), so an offline Mac holds up nobody else.
- Needs macOS 26 (Metal 4, `MACOS_OLDEST`), arm64 only. Only ever run on macOS 27; the program was linked by hand against the 26 SDK to see that Homebrew's libc++ needs nothing newer, which is why the linker's warnings are off.
- Signed ad hoc, not notarized (that needs a paid Apple account): a downloaded copy has to be allowed once in System Settings. No icon yet; the version is 0.0.0.
- The user downloaded CI's app and played it, 2026-12-21. It crashed on closing: the window, and its Metal layer, went before the renderer's swapchain. Checks draw off screen and cannot see such things; `ersatsz --scene menu --interface main --frames 60` over SSH does open a window on the Mac and shows them.
- To try the app away from the repository's files, move `assets/` aside: a program inside the tree finds the tree's, and never downloads.
