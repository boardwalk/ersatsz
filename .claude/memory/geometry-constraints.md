---
name: geometry-constraints
description: User's constraints on world geometry and rendering, stated 2026-12-12 — thousands of visually varied pieces, nothing solved pairwise, rendering must not depend on the grid size, and no dependence on things ordinary renderers ignore
metadata:
  type: project
---

Said by the user on 2026-12-12, rejecting my proposal to derive a half-metre cell grid for surface extraction:

- "we will probably have thousands of pieces eventually. probably not that many collision-wise ... visually these pieces will be very varied. and we cannot solve them pairwise."
- "I'm also a little concerned that we even need to worry about what size the grid is ... the 1/2 meter grid is fairly arbitrary and works for now, but I don't know if we want to bake that into code."
- "we keep over-indexing and somehow depending on things that most renderers would not give a flying F about."
- Earlier the same day: very long draw distances and GPU culling are planned.

**Why:** the art will be many kinds of mesh, far beyond boxes and ramps, and the grid is an authoring convenience they may change.

**How to apply:** treat a piece as an arbitrary closed mesh that may overlap others. Do not build rendering on exact joined-up surfaces, on which room a face belongs to, on cell sizes, or on per-shape-pair geometry. Anything special the cutaway view needs should come from data we own and declare (room volumes), not from properties of the world's meshes. See [[seeing-into-spaces]] and [[design-direction]].

**Decided 2026-12-13:** after asking whether the half-metre grid was worth keeping ("it might be useful only in the authoring scenario"), and hearing that nothing at runtime asks what is in a cell, the user said to drop the placement rule now "rather than leaving it until we need it". Done the same day: a `world::Piece` is a shape with a `Position` (`at`), a `Turn` (a quaternion of four whole numbers, so every machine has the same turn and quarter turns are exact) and a size in metres; bounds come from the shape. The grid survives only as a helper for building (`world::make_grid_piece`, which the hand-built dungeons use), as the checkerboard ruler drawn on tops, and as the lattice the piece mesher divides faces along. Cells are still the whole-number address for land, chunks and spaces.

**How to apply (added):** never reintroduce "a piece occupies whole cells" as an assumption in the simulation, the mesher or the view checker; new content may be placed and turned freely. Build turns from whole numbers, never from the platform's sin and cos.
