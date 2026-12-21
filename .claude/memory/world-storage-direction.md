---
name: world-storage-direction
description: "2026-12-14 likely direction for storing the world, for later (after scale tuning) — the map plus rules, with a voxel store for caves and dungeons; map compression and paging are inevitable"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-14T18:37:04.754Z
---

Agreed with the user on 2026-12-14 as the likely direction, **for later: it comes after the scale tuning** (the questionnaire in `docs/world-scale-and-travel.md`). Not a decision to build now.

**The shape of it.** Three systems, not one. The user: "Sometimes you just need multiple systems."

- **The map we already have, with rules on top**, stays the base for the land.
- **A voxel store for caves and dungeons** (and other truly three-dimensional places), laid over the land as patches. The user: "A combination of the map we already have with rules on top and a cave and or dungeon system based on a voxel store would probably be what we'll end up using."
- **The whole world as voxels is out.** The user: "the whole world as a voxel volume would be pretty absurd." My rough figure, from general knowledge and not measured: land is about 330 million km², so half-metre cells are on the order of 10^15 surface cells, over a hundred terabytes even at a bit each.

**Why the user wants explicit data at all:** "if we store things explicitly, it does make it slightly easier to apply patches on top without changing rules which may have knock-on effects in a large world." They have no objection to rules as such.

**What I told them and they agreed "sounds right":**
- A volume patch can be turned into triangles and go down the same path as the land, so what is drawn stays what is stood on; the land gets a hole where the patch takes over (the entrance cutting, not built).
- The cure for rule changes disturbing places that matter is baking: run the rules once for such a place and store the result as a patch. That works whatever the patch is made of.
- It would need a mesher for volumes that keeps sharp edges, and a clean seam where a volume meets the land. Neither exists.
- A site of 250 m at half-metre cells is a few hundred thousand surface cells, likely under a megabyte compressed (estimate).

**Map compression and paging**, same day. The user: "this is almost certainly something we'll do eventually"; "it is inevitable once the map grows and it has a known shape"; "once we finalize the map, it doesn't matter if it takes all night to generate, as long as the compressed size is reasonable." Measured on `assets/world.map` (seed 1, 8 km squares): 172 MB as stored, 33 MB whole through zstd -19, 26 MB with each section compressed separately and the two height grids stored as differences; land is 29.5% of squares, about 5 bytes a square of land compressed. Estimates only, nothing generated: 1 km squares 1 to 1.6 GB, 250 m squares 13 to 26 GB. The known shape: tiles compressed one at a time behind an index, and half-size copies of the map for the far view. A finer map moves the line between data and rules (to about 1 km); it cannot make a 20 m mesa explicit. The build has no compression library yet.

**How to apply:** when work turns to caves, dungeons under the land, entrances or hand-made places, start from this and check it still holds with the user. Do not start any of it unasked. See [[game-first]], [[terrain-generation]], [[landscape-and-far-view]].
