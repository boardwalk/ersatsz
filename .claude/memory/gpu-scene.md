---
name: gpu-scene
description: 2026-12-21 — chosen: keep instances on the GPU, cull per view in compute, draw indirectly (bzr's GPU_SCENE method); plan in docs/gpu-scene.md; why, the user's steers, the three steps
metadata:
  type: project
---

Chosen by the user on 2026-12-21 after profiling their recording: "yes, you should plan it like that". The plan, its measurements and its order are in `docs/gpu-scene.md`.

**The user's steers:** don't optimise for the cut view ("I'm a little skeptical we'll be keeping the cut view"); do optimise "for things like more portals or larger portals"; "I don't want to stack anything on top that we'll have to undo later"; the scene should let us "draw the land and the dungeons ... and the character, all in a way that would allow us to add more detail and effects later". bzr moved its scene to the GPU because drawing thousands of far objects with real draw calls cost the CPU too much just to build the frame, with the same long view distance in mind.

**What I found:** nothing was culled anywhere; each of about 4,900 ground tiles is its own draw call, every view; GPU time was geometry-bound (no change at a quarter of the pixels). I first proposed CPU culling, then changed to the GPU scene because CPU culling would be undone later.

**Order:** (1) instances kept on the GPU and drawn indirectly, no culling, pictures identical; (2) frustum culling with boxes covering the far form and the curve, counts plotted in Tracy; (3) portals narrowed to their doorway's rectangle and plane, with a scissor. Not yet started when written.

See [[cpu-decides-gpu-draws]], [[profiling]], [[mac-build]], [[portals]].
