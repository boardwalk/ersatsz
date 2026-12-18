---
name: picture-pipeline
description: "2026-12-17 HDR output built (float world image, separate 8-bit interface, present pass, HDR10); FSR 3.1 ported bzr-style from AMD's shaders replaced MSAA (step 3, camera motion only); object motion and auto render scale next; FSR 4 blocked on Linux"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-18T04:10:17.131Z
---

**Built 2026-12-17 (step 1 of 4, committed 2026-12-17):** the world is drawn as light into `B10G11R11_UFLOAT` (falls back to RGBA16F if the device can't draw, blend, 4x-multisample and sample it; RADV picks the small float). The interface draws into its own `R8G8B8A8_SRGB` image cleared to transparent (premultiplied by the blend). `present.slang` composites them and encodes sRGB or HDR10 (bzr's lessons: 2.2 curve, 203 nits × SDL's SDR white, BT.2020 matrix, PQ). `read_pixels` runs the same pass into an 8-bit picture, so reference pictures stayed valid (max diff 3/255). Setting `screen.hdr` (default true) and SDL's HDR-enabled flag reach the renderer through `render::Window::hdr`, polled every frame, so HDR switches live. This machine's KDE desktop has HDR on: SDL says white 1.0, headroom about 7.7 (1572 nits).

**Step 2 built and committed 2026-12-17:** `screen.render_scale` (1/3 to 1, default 1, live) via `Scene::render_scale`; both world views drawn at that size, `present.slang` stretches the world bilinearly; interface stays at window size. No permanent check at other scales (headless uses default settings and the client rewrites settings files; it comments out values equal to the default, so a live test must start from a non-default value). Jitter and readable depth were held back: with 4x MSAA still on they would only shimmer or need throwaway resolves. **Order agreed 2026-12-17:** 3 = remove MSAA, bring jitter, readable depth, camera motion (from depth, as bzr's fsr3.slang does) and FSR 3.1 together, showing the user before/after reference pictures; 4 = object motion (character, things blended between ticks, far land, portals, reset on crossing); 5 = GPU timestamp timing and auto render scale, `render_scale = 0` meaning auto (user chose 0, like max_frame_rate), bzr's control rules (95%/87%/92%, fixed part learned, FSR timed apart).

**Step 3 built 2026-12-17 (not committed when written; reference pictures awaiting the user's OK):** MSAA gone; `src/render/fsr3.{h,cpp,slang}` port AMD's FSR 3.1 passes (headers fetched file by file by `build.py` into `vendor/FidelityFX`, licence shipped by `package`). Jitter Halton(2,3) in clip space (sign checked against the MSAA pictures at full and half scale); motion from depth and the camera only, with `Scene::origin` (focus sector in metres) for the shift; reset on `Scene::jumped`, fresh images or a 20 m jump. RCAS sharpening in `present.slang`, setting `screen.sharpening` on AMD's FSR 3 scale (0 to 1, stops = 2 − 2s, so 0 still sharpens a little), default 0.8 as AMD's sample; the user chose this 2026-12-17 over bzr's 0.84, which was FSR 1's quarter stop on RCAS's own scale. Headless runs now draw their last 8 frames (`kFramesGathered` in main.cpp) so pictures are gathered as in a window; 8 matched MSAA as well as 16 and halves llvmpipe time. `Scene::positions` pictures are shown as drawn (second present set, full scale, no jitter, FSR told to `forget`): through FSR the view check failed a picture. `fragment_cut` now decides at the pixel's middle (see [[seeing-into-spaces]]). Known: the moving character trails (doorway check), until step 4.

**Original order (superseded):** 1 HDR → 2 render size + jitter + depth → 3 motion vectors (far land's vertex-shader reshaping, portals' through-views, reset on portal crossing) → 4 FSR 3.1 replacing 4x MSAA.

**Why:** the user wants the end-of-timeline structure now so they can output light past white later without revisiting it; any upscaler (FSR 4, ANR, DLSS) wants the same inputs.

**How to apply:**
- FSR 3.1: port bzr's `runtime/portable/renderer/vk/fsr3.cpp` and `shaders/fsr3.slang`, vendoring only AMD's GPU headers (FidelityFX SDK 2.4.0 `Kits/FidelityFX/upscalers/fsr3`, MIT). Do not use the SDK's API, provider or Vulkan backend (it is its own mini-renderer with its own memory and barriers); the user prefers this, as bzr did.
- FSR 4 is only a signed Windows DLL (binary-only licence); revisit when AMD ships Linux. ANR (Apex Compute) had no upscaler or source as of 2026-12-17.
- Open items (light past white has no chosen look, metadata/KWin dimming question, no dithering, FSR told only the camera's motion, render scale by hand) are in issues.md under "The picture". The user must judge HDR by eye.

Related: [[cpu-decides-gpu-draws]], [[bzr-camera-source]], [[engine-direction]].
