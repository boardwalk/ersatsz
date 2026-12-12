# Terrain Generation

Status: design notes from an early discussion. Nothing here is implemented. Items under "Decisions so far" came from Dan; everything else is a proposal to be tuned by feel.

Companion document: `world-scale-and-travel.md` (how the player crosses and uses this world).

## Decisions so far

- The world is a single planet at roughly Earth scale.
- It is seen from ground level and from high altitude. It is not an orbital-view game.
- Storage is equirectangular. Fancier projections (cube-sphere etc.) are not worth the complexity.
- The look is stylized (Breath of the Wild territory), not photoreal. Realism matters for the *shape* of land and water; rendering style is a separate concern.
- The shipped map should contain only what cannot be generated locally on demand. Anything cheap and local is generated at runtime.
- After the initial generation, large-scale terrain is not edited. Content is placed by finding sites that already work, or by patching terrain locally (e.g. to fit a bridge).
- Source data and the global simulation do not ship. Only their outputs do.
- Expect most of the work to be tuning until it feels right.

## Core principle: store only what is non-local

The question for every piece of data is: can this be computed from a small neighbourhood, quickly, without iteration? If yes, generate it at runtime. If no, it belongs in the map.

The non-local part of terrain is mostly water.

| Scale | What | Why it is non-local |
|---|---|---|
| Global | Continents, mountain ranges, sea level (tectonics / uplift) | Sets the layout of everything. Smooth and low-frequency, so cheap to store coarsely. |
| Catchment | Rivers, lakes, closed basins | A river's size depends on everything upstream. Its elevation depends on the whole path downstream to the sea. |
| Regional | Climate: precipitation, temperature | Rain shadows depend on upwind terrain hundreds of km away. Smooth, cheap to store coarsely. |
| Local | Hillslopes, small tributaries, surface detail | The ground between channels is governed by short-range processes. Given the channels as a boundary condition, it can be reconstructed locally. |

## What the shipped map contains

1. **Coarse uplift / base elevation field.** Something like 10-50 km resolution. Defines continents and ranges.
2. **River network as a graph.** Nodes carry position, elevation and discharge. Only streams above a drainage-area threshold are stored; smaller tributaries are generated on demand and only need to flow downhill into a stored stream.
3. **Lakes and sea level.**
4. **Coarse climate fields.** Precipitation and temperature.
5. **Coarse rock-type field.** A handful of types is enough (see Stylization).
6. **Sparse patches.** Local overrides for authored sites.

Size is a rough guess, but this should be tens of megabytes. For comparison, a full 1 km heightmap is about 40,000 x 20,000 samples, around 1.6 GB raw at 16 bits. That is not unmanageable, so the main benefit of this design is correct rivers at ground level and a queryable world, more than bytes saved.

## Offline pipeline (does not ship)

1. **Uplift map.** Painted by hand or derived from a simple plate sketch. A full plate-tectonics simulation is not needed.
2. **Coarse fluvial erosion.** Stream-power model on a grid of perhaps 2-5 km cells:
   `dz/dt = U - K * A^m * S^n`
   where `U` is uplift, `A` is upstream drainage area, `S` is slope, and `K` is erodibility (varies by rock type). This grows ranges with coherent drainage. It is near-linear per step with an implicit solver.
3. **Climate pass.** Heuristic only: latitude, elevation, and rain shadow from prevailing winds. Precipitation feeds back into discharge, so steps 2 and 3 can be alternated a few times.
4. **Flow routing and graph extraction.** Fill or resolve depressions into lakes, compute flow accumulation, extract the river graph above the area threshold.
5. **Derived maps.** Slope, flow accumulation and deposition fall out of the above and are useful for biomes and for site search.
6. **Export** the items listed in the previous section.

## Runtime local reconstruction

Generated per chunk as the player approaches, deterministic from a seed plus the stored map.

- **Prefer closed-form over iterative.** At steady state the stream-power model gives slope directly: `S = (U/K)^(1/n) * A^(-m/n)`. Terrain height can be built outward from the river graph as a function of distance to the nearest stream, local uplift and rock type. No local simulation loop is needed.
- **Small tributaries** are generated inside the sub-catchment bounded by stored streams and ridges. The catchment is the natural unit of locality.
- **Rivers are carved from the vector graph**, not upsampled from heights. This guarantees they run downhill and have sensible width for their discharge.
- **Avoid a local iterative erosion pass** unless a region really needs it. Iterative sims leave seams at chunk borders unless padded generously.
- **High-altitude views** use the coarse data directly, with detail fading in by distance.

## Equirectangular notes

- Cells shrink east-west by cos(latitude). The offline sim must use true distances and cell areas for slope, drainage area and flow routing, or high-latitude terrain comes out stretched.
- Rows converge to a point at the poles. Simplest handling: cover the poles with ocean or ice, or make them unreachable.

## Stylization layer

The global data stays physically plausible. The local reconstruction function is where art direction lives, and it is deliberately non-physical.

- Exaggerate vertical relief. Real slopes are gentle and read as flat in a game.
- Steepen cliffs and sharpen peaks for strong silhouettes.
- Shape the slope distribution into clear bands for gameplay: walkable, climbable, impassable.
- Use rock type for style. Layered strata are cheap and produce mesas, terraces and cliffs that stylize well.

## Avoiding sameness

One rule set applied everywhere gives one look everywhere: each mountain is mathematically unique and perceptually identical (Kate Compton's "10,000 bowls of oatmeal" problem).

- Vary the inputs by region: rock type, uplift pattern, climate, and the parameters of the local reconstruction itself. Regions should differ in kind, not only in seed.
- Give each region at least one feature that breaks its own rules.
- Boost natural landmarks rather than inventing uniform ones (next section).

## Site search and patches

Because large-scale terrain is fixed after generation, content placement is a search problem over the stored map.

- **Landmark candidates:** topographic prominence and isolation.
- **Reveal and sightlines:** viewshed analysis from likely routes. This is a way to encode composition ideas such as landforms that block a view and then reveal a landmark as the player goes around or over them.
- **Structural queries on the river graph:** for example, a river of a given size in a valley of a given depth, or a pass between two basins.
- **Archetype budget:** tag each landmark with an archetype and enforce spacing per archetype so the same trick does not repeat within a region.
- **Patches:** sparse local height and feature overrides, blended into the reconstructed terrain. Patches must not break drainage; if a patch touches a stored stream, it has to respect that stream's elevation profile.

## What to skip

- Real plate-tectonics simulation.
- Sediment transport and physically calibrated erosion rates.
- Atmospheric circulation modelling.
- Fine hydraulic (droplet-style) erosion. It is the wrong model at kilometre scale and its detail would be hidden by stylized rendering anyway.

## Alternative considered: real planetary data

- Earth elevation including seafloor is available at roughly 450 m (ETOPO, GEBCO). Mars and the Moon have good global data but are crater-dominated; only Earth has river-carved terrain.
- People recognize Earth by its coastlines. Ways to disguise it: shift sea level, invert land and sea, or cut and rearrange regions. Rearranging breaks drainage, which would then need recomputing.
- Current thinking: Earth is more useful as a reference for statistics and detail than as a layout. The simulated route above is the main plan.

## Open questions

- Resolution of the offline sim and the drainage-area threshold for stored rivers.
- How much vertical exaggeration, and whether it varies by region.
- Whether any regions get a higher-resolution offline pass (10-30 m) instead of pure runtime reconstruction.
- Patch format and blending rules.
- Chunk size, seeding scheme, and level-of-detail transitions between coarse and reconstructed terrain.
- How ocean floor is handled, if it is ever visible or reachable.

## References

- Cordonnier et al., 2016. "Large Scale Terrain Generation from Tectonic Uplift and Fluvial Erosion."
- Génevaux et al., 2013. "Terrain Generation Using Procedural Models Based on Hydrology."
- Kate Compton, "So you want to build a generator" (the oatmeal problem).
- ETOPO and GEBCO global relief datasets.
