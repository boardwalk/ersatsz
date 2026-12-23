---
name: gpu-scene
description: 2026-12-21 — chosen: keep instances on the GPU, cull per view in compute, draw indirectly (bzr's GPU_SCENE method); plan in docs/gpu-scene.md; why, the user's steers, the three steps
metadata:
  type: project
---

Chosen by the user on 2026-12-21 after profiling their recording: "yes, you should plan it like that". The plan, its measurements and its order are in `docs/gpu-scene.md`.

**The user's steers:** don't optimise for the cut view ("I'm a little skeptical we'll be keeping the cut view"); do optimise "for things like more portals or larger portals"; "I don't want to stack anything on top that we'll have to undo later"; the scene should let us "draw the land and the dungeons ... and the character, all in a way that would allow us to add more detail and effects later". bzr moved its scene to the GPU because drawing thousands of far objects with real draw calls cost the CPU too much just to build the frame, with the same long view distance in mind.

**What I found:** nothing was culled anywhere; each of about 4,900 ground tiles is its own draw call, every view; GPU time was geometry-bound (no change at a quarter of the pixels). I first proposed CPU culling, then changed to the GPU scene because CPU culling would be undone later.

**Moving things use the same slots** (user, 2026-12-21: fine "if using the same slots that are only rewritten when an object moves doesn't limit us in terms of things like blended objects that need to be drawn in a certain order"). bzr's separate CPU path for moving things was an artifact of the old client; its one real reason, blending, applies to still things as well and is about the draw list, not the slot: a blended list is made sorted (CPU each frame, or GPU later) from slots in the same buffer. The user also accepted positions in whole metres from an anchor and a bit per view.

**Order:** (1) instances kept on the GPU and drawn indirectly, no culling, pictures identical; (2) frustum culling with boxes covering the far form and the curve, counts plotted in Tracy; (3) portals narrowed to their doorway's rectangle and plane, with a scissor. Step 1 built and committed 2026-12-21 (render::Instance kept by Renderer::put/change/take_out, view::InstanceSet lists per seat, src/render/cull.slang, two view bits per seat); step 2 built and committed the same day (culling by the four sides only, since the cut's passes clamp depth; draws and triangles plotted in profiled builds; GPU at the second mark from ~10.1 to ~5.8 ms); step 3 built and committed the same day (Through::doorway, the rectangle narrows the cull and scissors the doorway's view; other doorways show the background outside it; second mark's doorway view 2.03 → 1.26 ms). All three steps done. Left: a dungeon's pieces are one mesh of ~1.2M triangles that whole-mesh culling cannot narrow; FSR 3 at 2.3 ms. The view check must set Scene::origin like the game; I once misreported it passing from `tail -3`: read every dungeon's line.

See [[cpu-decides-gpu-draws]], [[profiling]], [[mac-build]], [[portals]].

**After the plan, 2026-12-21:** whole faces with the checkerboard in the shader (ed2c296); the camera kept out of walls (610deb5); the cut view removed (groups now Scenery, Others, Doorways; cull.slang has its own kGroups, keep it in step with scene.h; depth D32_SFLOAT; the doorway's view clipped by SV_ClipDistance). Part 2 done the same day: a mesh and an instance per authored piece (`view::make_piece_meshes`; `LevelMeshes::Placed` holds a group's meshes, one origin, one fade; the stage names a group by its first mesh). Next agreed: a map view, as a design conversation when the user is ready.
