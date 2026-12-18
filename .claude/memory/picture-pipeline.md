---
name: picture-pipeline
description: "2026-12-17 HDR output built (float world image, separate 8-bit interface, present pass, HDR10); upscaling plan: FSR 3.1 ported bzr-style from AMD's shaders, not the SDK; FSR 4 blocked on Linux"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-18T04:10:17.131Z
---

**Built 2026-12-17 (step 1 of 4, committed 2026-12-17):** the world is drawn as light into `B10G11R11_UFLOAT` (falls back to RGBA16F if the device can't draw, blend, 4x-multisample and sample it; RADV picks the small float). The interface draws into its own `R8G8B8A8_SRGB` image cleared to transparent (premultiplied by the blend). `present.slang` composites them and encodes sRGB or HDR10 (bzr's lessons: 2.2 curve, 203 nits × SDL's SDR white, BT.2020 matrix, PQ). `read_pixels` runs the same pass into an 8-bit picture, so reference pictures stayed valid (max diff 3/255). Setting `screen.hdr` (default true) and SDL's HDR-enabled flag reach the renderer through `render::Window::hdr`, polled every frame, so HDR switches live. This machine's KDE desktop has HDR on: SDL says white 1.0, headroom about 7.7 (1572 nits).

**Agreed order:** 1 HDR → 2 render size + jitter + depth → 3 motion vectors (far land's vertex-shader reshaping, portals' through-views, reset on portal crossing) → 4 FSR 3.1 replacing 4x MSAA.

**Why:** the user wants the end-of-timeline structure now so they can output light past white later without revisiting it; any upscaler (FSR 4, ANR, DLSS) wants the same inputs.

**How to apply:**
- FSR 3.1: port bzr's `runtime/portable/renderer/vk/fsr3.cpp` and `shaders/fsr3.slang`, vendoring only AMD's GPU headers (FidelityFX SDK 2.4.0 `Kits/FidelityFX/upscalers/fsr3`, MIT). Do not use the SDK's API, provider or Vulkan backend (it is its own mini-renderer with its own memory and barriers); the user prefers this, as bzr did.
- FSR 4 is only a signed Windows DLL (binary-only licence); revisit when AMD ships Linux. ANR (Apex Compute) had no upscaler or source as of 2026-12-17.
- Open items (light past white has no chosen look, MSAA averages past white, metadata/KWin dimming question, no dithering) are in issues.md under "The picture". The user must judge HDR by eye.

Related: [[cpu-decides-gpu-draws]], [[bzr-camera-source]], [[engine-direction]].
