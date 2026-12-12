# World Scale, Travel and Content Placement

Status: design notes from an early discussion. Nothing here is decided except the items under "Constraints from Dan". The rest is a catalogue of options and a proposed direction.

Companion document: `terrain-generation.md` (how the world is generated and stored).

## The problem

The world is a planet at roughly Earth scale. Authored content can only ever cover a tiny fraction of it. With realistic feature spacing it is hours of walking between anything interesting. Two failure modes sit on either side:

- **Volume without interest.** Huge space filled with nothing, or with the same few things repeated (the No Man's Sky / Starfield problem).
- **The portal hallway.** Fast travel becomes so free that the world collapses into a menu of destinations and geography stops mattering.

## Constraints from Dan

- Stylized, game-first world in the vein of Breath of the Wild. Not a realism simulator.
- Avoid the sameness of large procedural games.
- Wary of fast travel. The game that inspired this one ended up with travel to anywhere at any time, which shrank the world. This may be a balance and pricing problem more than a reason to ban fast travel outright.
- Activities exist only in certain places. Most of the planet has nothing authored in it.
- Large-scale terrain is not edited after generation. Content goes where the terrain already suits it, or terrain is patched locally.
- How to deal with scale is an open question.

## Proposed world structure: an archipelago of regions

Let authoring capacity set the amount of content, and treat the planet as context for it.

- **Dense regions.** Handcrafted or heavily curated areas with their own identity, sized like a conventional open-world map or smaller.
- **Wilderness between them.** Real procedural terrain: vistas, routes, and the sense of a whole world. It does not pretend to be full.
- **Journeys.** Crossing between regions is a designed experience using one or more of the travel schemes below.

The central design question becomes: what does the journey between regions feel like?

## Travel techniques

| Technique | Examples | Strength | Risk |
|---|---|---|---|
| Sparse travel network: routes only between neighbouring nodes | Morrowind's silt striders and boats | Geography still matters; planning a route is a small puzzle | Needs enough nodes to be useful without becoming a complete graph |
| Two-scale traversal: move on a zoomed-out map where time and supplies are spent, drop to ground on arrival or encounter | Mount & Blade, Daggerfall | Makes planetary distance cheap in play time while keeping it meaningful | The overworld layer is a second game to design |
| Travel as the game | Wind Waker's sailing, Sable's bike, Death Stranding | The in-between is content, not a gap | Needs real mechanics; gets old if the terrain is monotonous |
| Player-built infrastructure: speed is earned along routes already walked | Death Stranding's roads and ziplines | Fast travel becomes a reward tied to specific geography | Significant systems work |
| Tiered speed: foot, mount, ship, flight | Many | Natural progression; flight suits the high-altitude views the terrain supports | Top tier can trivialize everything below it |
| Honest emptiness | Shadow of the Colossus | Empty land as mood and scale | Only works when the world does not pretend to be full |
| Compressed world | Skyrim, Breath of the Wild | Dense and fully authored | Not this project: it abandons planetary scale |

These combine. For example: tiered speed within a region, a sparse network or two-scale map between regions.

## Keeping fast travel from collapsing the world

The portal hallway appears when the travel graph becomes complete and free. Levers against that:

- **Keep edges local.** Fast links connect neighbours, not arbitrary pairs. Long trips are chains of hops.
- **Price by distance.** Cost in time, money, supplies or risk scales with how far the trip goes.
- **Limit capacity.** Fast travel cannot carry everything (cargo, mounts, companions), so some trips still have to be made the slow way.
- **Give endpoints a place in the world.** You travel *from* a physical node, not from anywhere via a menu.
- **Make it earned per route.** A link exists because the player walked or built it.
- **Allow interruption.** Journeys can be broken by events, so they are not pure teleports.

Which of these apply is a tuning question. The principle is that travel cost should never reach zero in all of time, resources and attention at once.

## Procedural versus handcrafted

Procedural generation makes space. It does not make meaning.

- **Procedural is the substrate:** terrain, vistas, routes, weather, ecology.
- **Handcrafted is the meaning:** sites, encounters, stories. Placed as patches on the procedural terrain.
- **Never repeat an authored piece in recognizable form.** Seeing an identical outpost a second time is what breaks the illusion, more than emptiness does.
- **Do not sprinkle content uniformly.** Cluster it into regions and leave the rest as honest wilderness.
- **Vary rules by region**, not only seeds, so regions differ in kind.

## Composition and landmarks

Breath of the Wild's designers described shaping terrain with triangular landforms at several scales, which block sightlines and then reveal landmarks as the player goes around or over them. That map was hand-composed, but parts of the idea can be automated as search over generated terrain rather than generation:

- Pick landmark candidates by topographic prominence and isolation.
- Use viewshed analysis along likely routes to find occlude-then-reveal moments.
- Exaggerate or patch the high-scoring sites; leave the rest alone.
- Tag landmarks with archetypes and enforce spacing per archetype, so no trick repeats within a region. Any device used too often becomes wallpaper.

Details of the terrain-side queries are in `terrain-generation.md` under "Site search and patches".

## How this couples to the terrain data

- The stored river graph and derived maps make site and route search a query problem: rivers of a given size, passes between basins, natural harbours, defensible high ground.
- Rivers, coasts and passes are natural travel corridors. A sparse travel network can follow them.
- Region boundaries can follow drainage divides or climate zones, which gives regions distinct terrain character for free.
- Authored sites are terrain patches. Routes between them should be checked against the real generated terrain, not assumed.

## Open questions

- How many dense regions, how large, and how far apart?
- Which travel scheme, or combination, carries the journey between regions?
- Is there fast travel at all? If so, which levers price it?
- What does the player do in the wilderness, if anything: navigation, survival, gathering, pure transit?
- Is flight available, and when? It changes what terrain and sightline design can rely on.
- Does anything procedural count as an activity, or are all activities authored?
- How are regions chosen: searched for on the generated planet, or is the planet regenerated until good candidates exist?
