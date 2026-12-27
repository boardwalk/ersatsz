# The scene on the GPU

The graphics card keeps everything that is drawn from frame to frame. It also decides what each camera can see, and makes the list of draws. Agreed on 2026-12-21, after the first use of the profiler. bzr uses the same method on the same machine (`/home/boardwalk/Code/bzr`, `GPU_SCENE.md` and `runtime/portable/renderer/vk/resident.{h,cpp}`). Ours is much smaller, because we only draw grey boxes and ground.

[render.md](render.md) describes how drawing works now. This document has the reasons and the measurements.

## Why

Measured with the profile build on the user's recording `2026-12-21-143939.rec`, without a window, at 2560x1440. GPU time for each frame:

| | first mark (11089) | second mark (12916) |
|---|---|---|
| view through doorways | | 4.3 ms |
| world | 3.0 ms | 3.4 ms |
| FSR 3 | 2.3 ms | 2.3 ms |
| total | about 5.4 ms | about 10.1 ms |

The main thread spent nearly all of its drawing time waiting for the GPU. The world and the view through a portal took the same time with a quarter of the pixels, so the amount of geometry was the limit, not the number of pixels.

Nothing was culled. Every view drew all of the 4,900 tiles in the ground's 11 rings, about 2.5 million triangles, including those behind the camera. Each tile was one draw call, so there were about 5,000 for each view, and twice as many with a portal in sight. The CPU only needed about 1 ms at the second mark, but it rebuilt everything in every frame, and that cost grows with the view distance.

On the same Strix Halo, bzr found that rebuilding an unchanged scene on the CPU takes power away from the GPU, because they share one power budget. Keeping still objects on the GPU reduced the CPU time for its far land from 2.5 ms to 0.08 ms, and cost about 0.1 ms of culling on the GPU.

## What the user asked for

- Do not optimise for the cut view, which might be removed. Optimise for more and larger portals. (The cut view was removed on the same day.)
- Do not build anything that will have to be undone. What we draw is simple now, and lighting, sky, grass and detail come later.
- Move work to the GPU when it gains more than it costs. The CPU needs enough of the shared budget for the simulation and for feeding the GPU.
- A Mac build is wanted, possibly soon. bzr's method works there, with KosmicKrisp.

## The design

**One buffer for all instances.** The renderer keeps every instance in a slot of a GPU buffer, from when it is added until it is removed. Its interface adds, changes and removes instances by id, so a frame does not list them all. Still objects are written once. The slot of a moving object, such as a character or a door, is written in the frames where it moves, together with its previous position. Everything uses this one path. A slot has:

- **Its mesh,** as an index into a table of meshes on the GPU. The table has the place of each mesh's indices and vertices, and its box.
- **Its position,** as whole metres from the scene's origin to a point near it, and a transform from there. Each view has its own origin, and the shader subtracts the whole numbers before it converts them to floats. So the precision is the same everywhere in the world. 32 bits of metres cover the whole world, so nothing ever has to be moved to keep the numbers small.
- **Its colour,** its opacity, and its previous position.
- **Its group** (scenery, others or doorways), and a bit for each view that it belongs to. Every pane and every portal view has a bit. In split screen each player has their own rings of ground, and a tile in two of them is one slot.
- **Its ring,** for a tile of ground. The distance at which a ring changes into its far form is given once a frame for each ring and view, because it moves with the camera.

When an object stops moving, its slot is written once more in the next frame, so that its previous position matches.

**Why everything can use one path.** bzr still has a CPU path for moving objects. That is mostly because of the old client under it, which goes through all objects in every frame for animation, scripts, particles and lights. None of that applies here. The one real reason was blending, because blended objects must be drawn from back to front, and bzr's GPU lists only have solid and cut-out ones. That does not depend on movement. If we blend something later, its slots stay in the same buffer. Only its list is made differently: sorted by the CPU in each frame and drawn last, or sorted on the GPU, or blended with a method that does not need an order.

**A box for every mesh.** It contains both the near and the far form of the mesh, including the sideways shift of the far form. The curve of the world makes distant things lower, so culling lowers a box by the drop at its far side.

**Culling for each view,** in one compute pass at the start of the frame. A view has the planes of its camera's frustum, without the jitter of FSR 3 and with a small margin. A portal's view also has its rectangle on the screen and the plane of the far doorway. An instance is tested if it belongs to the view, and if it is visible, an indexed indirect draw is added to the list of its group and view.

**Drawing** a group in a view takes one pipeline and one `vkCmdDrawIndexedIndirectCount`. Each draw is Vulkan's five numbers and then the slot, which the shader finds with `SV_DrawIndex`, as in bzr. So nothing is pushed for each draw, and the graphics card does not have to support a first instance other than 0. The lists are in the order of the slots, so everything is drawn in the same order in every frame, and equal depths do not flicker.

**Portals.** The four corners of the doorway are projected to the screen. Normally the rectangle around them limits the portal's view, the plane of the far doorway is its near side, and drawing is limited to the rectangle with a scissor. If a corner is behind the camera, the full frustum is used, which is correct but slower. So the cost of a portal depends on its size on the screen, and each further portal is one more view.

**Requirements:** multi-draw indirect and indirect draw counts, which bzr has required since 2026-11-25. RADV, the Windows drivers and KosmicKrisp support both.

**Measuring:** in the profile build, the numbers of draws and triangles for each group and view are read back after each frame and plotted in Tracy. Culling has its own GPU zone.

## Not now

- **Occlusion culling,** with a depth pyramid and a second culling pass, as in bzr. It would help in dungeons underground, and would be one more test in the culling pass.
- **Coarser or fewer rings.** That is tuning.
- **Shadows.** Each shadow map would be one more view.

## Steps

All of them were done on 2026-12-21. The pictures stayed identical to the pixel in each step.

**1. Instances on the GPU, with indirect draws.** Views only change what changed, and a compute pass makes each view's lists, without culling yet. Each player has two bits, for their screen and for what is seen through their doorways, and keeps `view::InstanceSet` lists for what they draw. (The view check was reported as passing at this step, but only its last three dungeons had been read, and the others had failed. The check did not say where its scene was measured from. That was fixed in step 2. Split screen was not tested, because nothing starts it without devices.)

In the profile build at 2560x1440, the GPU time was unchanged, and making the lists took 0.06 ms. The main thread's own drawing time fell from 0.5 to 0.1 ms at the first mark, and from 1.0 to 0.3 ms at the second.

**2. Culling by the view's frustum.** The box of an instance is made wider by the full far shift of its ring, and lower by the curve at its furthest corner. A view uses the four sides of the frustum, two pixels wider than the picture on each side for the jitter of FSR 3. It does not use the near and far planes.

GPU time in ms, before and after:

| | first mark | second mark |
|---|---|---|
| world | 3.04 → 1.70 | 3.47 → 1.44 |
| of which ground | 1.83 → 0.53 | 1.80 → 0.35 |
| of which dungeon pieces | 1.18 → 1.15 | 1.64 → 1.06 |
| view through doorways | — | 4.35 → 2.03 |
| making the lists | 0.04 | 0.05 |
| draws, screen / doorways | 1,230 / — | 865 / 942 |
| triangles, screen / doorways | 3.4M / — | 2.1M / 2.2M |

After this, the pieces of the dungeon and FSR 3 (2.3 ms) took the most time.

**3. Portals limited to their doorways.** A scene's `DoorwayView` has the transform of its doorway. The renderer projects the corners, lowered by the curve, and uses the rectangle with a margin of two pixels for culling and for the scissor. The far doorway's plane is a fifth culling plane. The portal's camera sees the same as the screen's camera, moved through the portal, so the doorway is at the same place in both pictures. Outside the rectangle the picture has the background colour, so any other visible doorway shows the background. Before, it showed the nearest doorway's view from the wrong camera.

At the second mark, the view through doorways fell from 2.03 to 1.26 ms, and from 942 draws to 2. The rest was the dungeon's pieces, one mesh of about 1.2 million triangles, which can only be culled as a whole.

## Later changes on the same day

- **Whole faces.** The mesh of the pieces no longer divides each face along the half-metre grid. The shader draws the checkerboard from the position in the world. The dungeon at the second mark went from about 1.2 million triangles to a few thousand.
- **The cut view was removed,** and the view from inside the ground with it, because the camera now stays out of walls and the ground (see [camera.md](camera.md)). That removed the count, mark and cut pipelines, the stencil buffer (depth is `D32_SFLOAT`), depth clamping, the slots for the cut's boxes, the meshes of buried ground, three of the six groups, the picture coloured by position, a drawing path without FSR 3, and `ersatsz-viewcheck` with its difficult dungeons. A clip distance in the vertex shader keeps only what is beyond the plane of a doorway, and matches the fifth culling plane.
- **A mesh for each piece.** `view::make_piece_meshes` makes one for each piece of a level or place, and each is an instance, so each can be culled or hidden separately. Its shading by height covers the whole group. Blocks of ground are no longer handled there, because the ground is drawn as a surface. At the second mark, the world went from 0.93 to 0.64 ms, and the view through the doorway from 3,124 triangles to 940. The first mark, outdoors, hardly changed.
