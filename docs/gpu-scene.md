# The scene on the GPU

What is drawn is kept on the GPU from frame to frame, and culled and drawn
there, a camera at a time. Agreed 2026-12-21, after the first use of the
profiler. It is the method bzr came to (`/home/boardwalk/Code/bzr`,
`GPU_SCENE.md`, `runtime/portable/renderer/vk/resident.{h,cpp}`), on the
same machine, and much smaller: what we draw is grey boxes and ground.

## Why

Measured with the profile build on the user's recording
`2026-12-21-143939.rec`, headless at 2560x1440, GPU time a frame:

| | first mark (11089) | second mark (12916) |
|---|---|---|
| seen through doorways | | 4.3 ms |
| world | 3.0 ms | 3.4 ms |
| FSR 3 | 2.3 ms | 2.3 ms |
| all | about 5.4 ms | about 10.1 ms |

The main thread waited on the GPU for nearly all of its drawing time. The
world and the view through a portal cost the same at a quarter of the
pixels: they are bound by how much geometry is drawn, not by pixels.

Nothing is culled anywhere. Every tile of the ground's 11 rings, about 4,900
tiles and some 2.5 million triangles, is drawn for every view, behind the
camera too, and each tile is a draw call of its own: about 5,000 a view, and
twice that with a portal in sight. The CPU's share is small now (about 1 ms
of recording at the second mark), but it is all rebuilt every frame, and it
grows with the view distance we want.

bzr, on the same Strix Halo, found that the CPU rebuilding a scene that has
not changed takes power from the GPU, which shares its budget. Keeping what
stands still on the GPU took its far land from 2.5 ms of CPU to 0.08 ms, for
about 0.1 ms of GPU culling.

## The user's steers

- Do not optimise for the cut view, which may not be kept. Optimise for more
  portals and larger ones. (It was taken out on 2026-12-21: see the end.)
- Nothing stacked on top that will have to be undone: what we draw is simple
  now, and lighting, sky, grass and detail come later.
- Work goes on the GPU when it returns more than it costs, balanced against
  the CPU having budget to run the simulation and feed the GPU, on an APU.
- A Mac build is wanted, possibly soon. bzr's way works there: its Mac runs
  on KosmicKrisp, which has what this needs.

## The design

**One place for every instance.** The renderer keeps instances in a buffer
on the GPU, a slot each, from when something is put in the scene until it is
taken out. The renderer's interface gains putting an instance in, changing
it and taking it out, by an id; a frame no longer lists every instance.
What stands still is written once. What moves (the character, objects, doors)
has its slot written in the frames it moves, with where it was the frame
before for motion. One path for everything: nothing is drawn by a list made
afresh on the CPU each frame. A slot holds:

- its mesh, by number, in a table of meshes on the GPU: where its indices and
  vertices are in the shared buffers, as now, and its box (below);
- where it is: whole metres, as the scene's origin is measured, from
  somewhere near it (the corner of its sector, or the scene's origin for
  what is made each frame), and a transform from there. Each view gives
  its own origin, and the shader subtracts the whole numbers before it
  turns anything to floating point, so precision does not depend on where
  in the world it is. Thirty-two bits of metres hold the whole world, so
  nothing is ever moved to keep them small;
- its colour, how much of it is shown, and where it was the frame before;
- which group it is drawn in (solids, others, ground, whole, doorways, and
  the cut's own; since the cut went, scenery, others and doorways) and which
  views it belongs to, as bits: each pane and each
  portal's view, since split screen draws each player's rings of ground,
  and a tile two of them share is one slot;
- for a tile of ground, its ring, by number. The far form a ring turns into
  is given once a frame for each ring of each view, and not in every slot,
  since it moves with what the camera looks at.

Why bzr kept a CPU path for what moves, looked into 2026-12-21: mostly
because of the old client it was built on. Its moving things came through
the game's own walk each frame (server ids, picking, animation and scripts,
particles and children), and the CPU chose things for each draw every frame
(up to eight lights a part indoors, scrolling textures, a part turned to face
the eye). None of that is about moving, and none of it is ours. The one real
reason was blending: what is blended is drawn back to front, sorted each
frame, and bzr's GPU lists drew only what is solid or cut out. That is so
whether a thing moves or not: bzr split a still object's blended parts out to
the CPU too. So here, too, the lists the cull writes are for what is drawn
in any order. When something is blended, its slots stay in the same buffer,
and only its list is made differently: by the CPU each frame, sorted back to
front, and drawn after the rest; or later sorted on the GPU, or blended in
any order. A slot that stops moving is written once more, the frame after, so
that where it was before is where it is.

**A box for every mesh**, worked out when the mesh is uploaded: it holds the
mesh's near form and its far form both, and the far form's shift sideways,
so whatever the vertex shader does to the mesh stays inside it. The world's
curve lowers what is far: the cull lowers a box by as much as the curve
drops at its far side.

**A cull for each view**, in one compute pass at the start of the frame,
outside every render pass. Each view is a camera's planes: its frustum, from
the view and projection without FSR 3's jitter and with a little margin.
For a portal, its rectangle on the screen and the far doorway's plane are
added. For each slot that belongs to the view, its box is moved by its
transform, lowered by the curve and tested against the planes; one kept
writes an indexed indirect draw command to its group's list for that view,
and adds its triangles to a count.

**Drawing** a group of a view is binding its pipeline and one
`vkCmdDrawIndexedIndirectCount` of its list. A draw in a list is Vulkan's
five words and then the slot it draws, which the shader reads by the
draw's index (`SV_DrawIndex`), as bzr does, so that nothing is pushed for
each draw and no device needs to start instances other than at the first.
The lists are written in the order of the slots, from counts each
workgroup makes and a pass that adds them up, so that the same things are
drawn in the same order every frame, and a tie in depth never flickers. The cut
view's passes draw the same lists with their own pipelines, as they do now,
and need nothing of their own.

**Portals.** The doorway's four corners are taken to the screen by the
camera that sees the doorway. If any is behind that camera, the portal's
view is culled by its full frustum, which is right and only slower.
Otherwise the rectangle they cover, clipped to the pane, narrows the portal's
view to it, the far doorway's plane is its near side, and the portal's
picture is drawn with a scissor to the same rectangle. A portal then costs
in proportion to how much of the screen it covers, and each further portal
is a further view. That holds whatever replaces the cut.

**Required of the device:** multi-draw indirect and indirect draw counts,
as bzr requires since 2026-11-25. RADV, the Windows drivers and KosmicKrisp
have both.

**Measured:** the cull's counts, draws and triangles for each group of each
view, are copied back and read once the frame's fence has passed, and plotted
in Tracy in the profile build; Tracy's GPU zones gain the cull.

## Not now

- Occlusion culling: a depth pyramid and a second, late cull, as bzr has.
  It would matter for dungeons under the ground. The cull takes it as one
  more test.
- Making the rings coarser, or fewer. Tuning, once the culled numbers are
  known.
- Shadows. Each map would be one more view through the same cull.

## Order

1. **Instances kept on the GPU, drawn indirectly.** Done 2026-12-21. The interface for
   putting instances in and taking them out; the level view, sites and the
   stage keep their instances' ids and change only what changed; the table of
   meshes; the compute pass writing each view's lists by its bits alone, with
   no culling yet; indirect draws in place of `draw_calls`. Pictures and
   checksums as before, to the pixel.

   As built: each seat takes two bits, its screen's and what is seen
   through its doorways, and keeps what it draws in `view::InstanceSet` lists
   (pieces, buried ground, the character, its copy on this side of a
   doorway, objects and other characters, the copy coming out of the far
   side, doorways), given whole as each frame's scene is made. A tile of
   ground is put in once, with the bits of every seat that draws it. The
   cut's boxes are the renderer's own slots, written each frame and in no
   list. Beyond a plane, a cut now takes away what is in front of it of
   the whole group too, which is what the view through a doorway always
   did with the character. The reference pictures differ from the old
   build in no pixel. (The view check was reported as finding none wrong,
   but only its last three dungeons were read: the rest failed, the check
   not saying where its scene was measured from. Put right with step 2.)
   Split screen was not
   tried: nothing starts it without devices.

   Measured at the two marks (profile build, 2560x1440): the GPU as before,
   and 0.06 ms for listing; the main thread's own part of drawing down from
   0.5 to 0.1 ms at the first mark and from 1.0 to 0.3 ms at the second.
2. **Culling by each view's frustum.** Boxes of meshes, with the far form
   and the curve; the planes; the counts plotted. Pictures as before. The
   two marks measured again. Done 2026-12-21.

   As built: a mesh's box covers both its forms, from its corners as they
   are put in; an instance's is widened by its ring's whole far shift and
   lowered by as far as the curve takes its furthest corner. A view is
   culled by the four sides of what its camera sees, two pixels wider each
   way than the picture for FSR 3's jitter: not by its near or far planes,
   since a cut's counting and marking clamp depth and count what is
   nearer than the near plane too. A profiled build copies each frame's
   counts back and plots draws and triangles, on the screen and through
   doorways. Pictures as before, to the pixel; the view check finds no
   picture wrong, and the few pixels it finds are the same with culling
   off.

   Measured at the two marks (GPU, ms, before and after):

   | | first mark | second mark |
   |---|---|---|
   | world | 3.04 → 1.70 | 3.47 → 1.44 |
   | of which ground | 1.83 → 0.53 | 1.80 → 0.35 |
   | of which solids | 1.18 → 1.15 | 1.64 → 1.06 |
   | seen through doorways | — | 4.35 → 2.03 |
   | listing | 0.04 | 0.05 |
   | draws, screen / through | 1,230 / — | 865 / 942 |
   | triangles, screen / through | 3.4M / — | 2.1M / 2.2M |

   The solids, the dungeon's pieces, now cost the most of what is
   drawn, with FSR 3 at 2.3 ms.
3. **Portals narrowed to their doorways.** The rectangle, the doorway's
   plane, the scissor. The second mark measured again. Done 2026-12-21.

   As built: a scene's `DoorwayView` says which doorway it is seen through,
   as the transform that puts the cube from -1 to 1 in it. The renderer
   takes its corners to the screen, lowered by the curve, unless one is
   nearer than the camera sees; the rectangle they cover, two pixels wider
   each way, narrows the four sides the doorway's view is culled by, its
   cut's plane is a fifth, and its drawing is scissored to the same
   rectangle. Its camera sees as the screen's, carried through the portal,
   so the doorway is in the same part of both pictures. Outside the
   rectangle the picture keeps the colour it starts as, so any other
   doorway in sight shows the background there, as it does with nothing
   seen through; before, it showed the nearest doorway's view from the
   wrong camera. Pictures as before, to the pixel, in the checks and in
   twelve frames across the profiled recording; the doorway check's
   picture shows a doorway with the land beyond it.

   Measured at the second mark: seen through doorways 2.03 → 1.26 ms of
   the GPU, its draws 942 → 2. What is left there is the dungeon's
   pieces, one mesh of about 1.2 million triangles, which culling whole
   meshes cannot narrow: the solids cost 1.07 ms on the screen and 1.22
   ms through the doorway, counted and then drawn. Split into parts, they
   would be culled like the ground.

## Afterwards

- **Whole faces** (2026-12-21). The pieces' mesh no longer divides every
  face along the half-metre lattice; the checkerboard is drawn in the
  shader from where the fragment is in the world. The dungeon at the
  second mark went from about 1.2 million triangles to a few thousand.
- **The cut view taken out** (2026-12-21), with the view from inside the
  ground, once the camera was kept out of walls and the ground
  (docs/camera.md, Walls). Gone with it: the count, mark and cut
  pipelines, the stencil (depth is `D32_SFLOAT` alone), depth clamping,
  the renderer's own slots for the cut's boxes and the draw that is in no
  list, the buried ground and its meshes, the groups Whole, Ground and
  Buried (three are left: scenery, others, doorways), the picture coloured
  by position and the as-drawn path past FSR 3 that only it used, and
  `ersatsz-viewcheck` with the awkward dungeons it drew. What is seen
  through a doorway keeps what is beyond the doorway's plane by a clip
  distance in the vertex shader, which the cull's fifth plane matches.
- **A mesh for each piece** (2026-12-21). `view::make_piece_meshes` makes one
  for each authored piece, all of a group (the level's, or a site's)
  measured from one cell and shaded by height across the group, and each
  is an instance of its own: culled, and later shown or left out of a
  view, as itself. The branch for blocks of ground went from the mesher:
  a land's ground is drawn as its surface, and nothing else makes them.
  Pictures identical. At the second mark the world went from 0.93 to
  0.64 ms of the GPU, and what is seen through the doorway from 3,124
  triangles to 940; at the first, outdoors, nothing changed much.

