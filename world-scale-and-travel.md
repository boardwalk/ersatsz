# World Scale, Travel and Content Placement

Status: a working document. What is decided is under "Constraints from Dan". The questionnaire near the end is where the open questions are being settled, one answer at a time: fill in an answer, and what follows from it gets written into the sections above it. The rest is a catalogue of options and a proposed direction from an early discussion.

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

Added 2026-12-14, after the land of the map could be walked and flown over:

- **What this is for.** An interesting setting for a game: memorable and interesting to look at, and usable enough to play in. Realistic only enough that a local view is plausible.
- **Game first.** The land has run ahead of the game. The two have to be joined on purpose; the game will not do it by itself.
- **The world stays large.** Scale and awe, in size and breadth, are one of the things the project is for. Making the world smaller is not the answer; the aim is a large world that is also playable and compelling.
- **Travel is a mix.** Overland, making for a landmark or fighting across country; and hopping across the world by a controlled fast travel that goes where the game means it to go, not anywhere. Walking the whole way is always allowed.
- **Places are persistent.** Visit the same place and it is the same, so places can be got to know.
- **Lonely, not empty.** The world's mood is a lonely one. Desolation is wanted; nothingness is not.
- **Caves, arches and the like** are placed after generation, by rule or by hand. They do not come out of the generator.

What that leaves to settle is how big things are and how long they take: the questionnaire below.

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

## What the game does today

Numbers from the code as it stands, to answer against. None of them is a decision.

**Getting about on foot.** The character is 1.6 m tall, runs at 6 m a second, and a full jump reaches about 2.5 m.

| Distance | What it is | Running time |
|---|---|---|
| 100 m | | 17 s |
| 1 km | | 2 min 47 s |
| 2 km | as far as level ground can be seen, standing on it | 5 min 30 s |
| 8 km | one square of the map | 22 min |
| 14 km | as far as can be seen from the top of a 100 m mesa | 39 min |
| 40 km | where the haze hides everything | 1 h 51 min |
| 1,000 km | | 46 h |
| 33,554 km | once round the world | 65 days without stopping |

**How far can be seen.** The picture curves as a planet of 1,000 km radius would, and haze closes in at 40 km. So how far off something shows depends on how high it and the viewer are:

| Standing | Sees level ground out to | Sees the top of a 100 m mesa from | Sees the top of a 1,000 m peak from |
|---|---|---|---|
| On level ground | 2 km | 16 km | 40 km (the haze) |
| On a 100 m mesa | 14 km | 28 km | 40 km (the haze) |

**What the land is made of.** Valleys come 8 km, 2 km, 500 m, 128 m and 32 m apart. Walls of rock are 5 to 25 m high (small beds) or 80 to 180 m (great beds). Nothing in the land is between half a metre and five metres, which is the size of what the character does. Of eight places picked at random on land, about half were open plain with no walls in view.

**What there is besides land.** One dungeon placed by hand, under a field of its own; and, since 2026-12-14, bare dungeons made by rule from a seed, in a scene of their own (`--scene made --seed N`). Neither is in the land of the map. No towns, roads, ruins, water in the valleys, plants or creatures outdoors.

## Questionnaire

Answer in place: under each question, replace the line after **Answer:**. A number, a tick against an option, or "don't know yet" are all good answers. Where there is a *starting guess*, it is Claude's, there to be struck out. Answers get moved up into the sections above as they settle.

### A. How long things take

**A1. You see a landmark on the horizon and set off towards it on foot. How long until you are there?**
- a few minutes
- ten to twenty minutes
- most of an hour
- it depends on the landmark (say how)

*Starting guess:* two kinds. Near ones 5 to 10 minutes (2 to 4 km), which is the next thing to do. Far ones 30 minutes or more, which are where you are headed overall, and which you would normally reach by fast travel plus a walk.

**Answer:**

I think your guess is reasonable. And I suppose I'm going to hedge here and say that the line between I'm bored, it's taking too long, and everything is too compressed, is probably a fine one, and whatever we do, I would like to keep the ability to compress or expand actual points of interests or just visual points of interests until we're past some playtesting.

**A2. On the way there, how long between things worth stopping for (a fight, a find, a place to look into)?**

*Starting guess:* every 1 to 2 minutes in a region meant for play; every 5 to 10 in wilderness.

**Answer:**

If you are following the golden path of whatever the game has made up for you, then you would find something worth stopping for whenever you get to the place you're going. And so mostly that would be travel time, which, yes, I suppose a couple minutes if you were going in the right direction. If you are not going in a particular direction, you may not see anything interesting for literally days of real time. And the point here is not that there's nothing to do. Certainly there will be wild monsters but generally the game will be tuned so following the path, not the literal path, will get you interesting things and more return for your time.

**A3. How long is a sitting, and what should a player have done by the end of one?** (For example: an hour; reached one new place and been down one dungeon.)

**Answer:**

I'm going to head here again and say the length of a sitting should not really matter because in the modern day people expect to not be locked in for any sort of sitting length and they would be able to exit and enter at any point within reasonable limits. Obviously, if they log out in a dangerous dungeon, they may have to re-clear things or what have you, but that's not really what you're asking here, I don't think.

**A4. Is running at 6 m a second about right for the everyday speed, or is the character meant to be faster outdoors than in a dungeon?**

**Answer:**

Six meters a second for an everyday speed sounds about right. I think there would probably be a short-term sprint that goes up to maybe 9, as well as an option for some sort of mount that goes maybe 12 meters per second.


**A5. Is there a faster way to cross country that is not fast travel (a mount, gliding, a boat, sliding)? If so, roughly how much faster than running?**

**Answer:**

Answered above, there would be a mount. In the interest of not making it too nitty, I think you would get it early and cheaply, and be able to use it most places where you actually have enough space, so maybe not in tight dungeons.


### B. Fast travel

**B1. What is a fast travel point in the world?** (A waystone, a station, a creature, a ship, a gate.) **Does using one take time or cost anything?**

**Answer:**

A fast travel point is a portal. A thing that you step into that drops you at its exit. It takes no cost or time once you are actually able to use it.

**B2. How does a point become usable?**
- you have to walk to it first
- reaching one opens its neighbours
- they are all open from the start
- something else

**Answer:**

A portal is often only usable when you've traveled to its destination on foot. There would essentially be an exit portal that you find and unlock, and after that point, you can use the entrance portal if/when you encounter it. There will be special case unrestricted portals for when you can't get to places on foot.

**B3. How far apart are points, and how far does one hop take you?** Put it as running time between neighbouring points if that is easier.

*Starting guess:* points 30 to 60 km apart, so every point is over the horizon from the next, and a hop is a real change of country. Arriving, there are landmarks within 5 to 10 minutes' run.

**Answer:**

Portals could go arbitrary distances. How far they could go would probably be a design decision Based on the particular portal you're talking about. For example, a portal that moves you across continents may not actually move you that far, but it does move you across water. So the return or the value of a portal would not particularly be the distance because the world is already so big, but the gameplay value of what it does for your position.

**B4. From one point, can you hop only to its neighbours, or to any point you have opened?**

**Answer:**

As mentioned above, a portal entrance goes to a portal exit, and that is essentially most of the mechanic. There may be a network of portals, but I think it would be fairly tightly tuned so you can't make routes too short.

**B5. How many points in the whole world, roughly: tens, hundreds, thousands?**

**Answer:**

I think the answer here would probably be a calculation based on how many points of interest there are, and how long we want the transit times to be. So rather than spitting out an arbitrary number, I'll just say as many as we need to make the gameplay work.

### C. What is on the horizon

**C1. Standing somewhere ordinary, how many distinct things should there be to head for?**

*Starting guess:* one or two far ones and three to five near ones, in different directions.

**Answer:**

Yes, I'd say three to five POIs for the player to decide between. Not so many that it causes decision paralysis, and not so few that it seems like there's not actually an option. I'd say this partially depends on what the player can actually see and not some sort of map they can open. I'd rather the player see something and want to go to it rather than figure out a degree heading and go in that direction. So, the density of POIs will partially depend on what we can fit in a scene have be discernible.

**C2. Turn round. What makes that view different from the one behind you?** Tick what should do the work, and add your own.
- the shape of the land (a range one way, flat the other)
- one big landmark that can be seen from all over a region, so you always know which way you face
- the kind of country changing (forest that way, bare rock this way)
- things people built
- water: coast, a lake, a big river
- the sky: weather, sun, something in it
- colour

**Answer:**
All of your examples. I think you covered them pretty well and I don't have anything to add or remove.

**C3. Which natural landmarks do you want to exist?** Tick and add. Each is a thing with a silhouette that reads from far off.
- lone peaks and volcanoes
- mesas, buttes and spires
- arches and natural bridges
- great cliffs and escarpments
- canyons and gorges
- waterfalls
- giant trees or groves
- craters
- cave mouths big enough to see from a distance
- islands and sea stacks
- glaciers and ice walls
- things that could not be natural (floating rock, impossible shapes)

**Answer:**
Same answer as C2 for this one. Your examples are good, and I'd leverage all of them given the time and art assets to do it.

**C4. How far should the biggest landmarks be seen from?** Today a 100 m mesa shows from 16 km and nothing shows past 40 km. Is that enough for the awe you are after, or should a few things be seen from much further?

**Answer:**
We should probably be able to see landmarks up to 50 kilometers. The world might be much larger, but that's fine.

### D. Kinds of country

**D1. How many kinds of country (biomes) should the world have?**
- a handful (4 to 6), each very distinct
- a dozen or so
- many, shading into each other

**Answer:**

I think of the types of biomes they should each be distinct. And if we do shade between them, it is actually for visual cohesion.

**D2. Which ones?** Tick, strike and add. The map already knows temperature, rainfall, height, ice and coast, so most of these can be told apart today.
- grassland and plains
- desert: sand
- desert: bare rock, mesas and canyons
- temperate forest
- rainforest or jungle
- swamp and wetland
- tundra
- ice sheet
- high mountain
- coast and islands
- volcanic
- something unnatural (blighted, crystalline, overgrown ruin-land)

**Answer:**

I'd say all of your examples should be in the running. The collection of unnatural ones is to be determined. To some extent, they may be mixed up in the more natural biomes.

**D3. How big is one stretch of one kind of country?** As running time across it, or as fast travel hops.

*Starting guess:* 50 to 200 km across: big enough that it fills the view to the horizon and takes more than one hop to leave, small enough that a world this size has hundreds of them.

**Answer:** I'd say your starting guess as 50 to 200. Sounds about right.I think your implied metric that if you are at the edge of one average biome blob, you just barely cannot see in a wide view to the other side, so it does fill the view. Some blobs will be skinnier than others, and perhaps you can see from one side to the other.

**D4. Is the change from one kind to the next sudden or gradual?** Sudden makes a place memorable; gradual is more plausible.

**Answer:**

In a realistic sense, the change would be sudden, but by sudden I mean maybe 1-5 kilometers.

**D5. Does the kind of country change what you do there, or only how it looks?** (Different foes, hazards, ways of getting about, things to find.)

**Answer:**

I think the differentiator here is how rugged the landscape is. The more rugged the landscape, the more difficult the foes, and you can sort of guess just by looking what kind of situation you're in. But other than that, generally, Gameplay will be the same between regions other than changes that happen naturally, as the player progresses. I'm trying not to overreach by going for simulation style here.

### E. What people built

**E1. Who built things, and are they still here?**
- a people long gone: only ruins
- a people mostly gone: ruins, and a few living places
- living peoples, thinly spread
- more than one of these, in different regions

**Answer:**

I'd say a mixture of these things. Yes, there will be ruins. Yes, there will be some small towns or outpost posts really. But no cities, I don't think. The theme I would say is sort of a not so sad post-apocalyptic. Civilization is just sort of slowly fading. Yokohama Kaidashi Kikou would be a reference point.

**E2. How often does the player meet someone alive who is not a foe?**
- almost never
- at fast travel points and a few settlements
- along roads
- often

**Answer:**
I'd say you'd meet people at settlements and sometimes long roads. Not necessarily along fast travel points, just because they don't necessarily coincide. Rather, it's that the fast travel points you use are usually at or near settlements that Would have people.


**E3. What is the difference between desolation and nothingness, in things you can see?** Tick what marks a place as desolate and not just empty, and add.
- ruins and foundations
- roads and bridges that go on though nobody uses them
- waymarkers, cairns, standing stones
- abandoned camps, carts, boats
- old fields, walls and terraces
- graves and battlefields
- huge works: walls, towers, dams, statues
- lights that are still lit

**Answer:**
I don't know how to answer this one because it's a hard one. On one hand, I feel like I would make the land more interesting, though it is so large by placing much of your examples all over the place. But the places where we place these are not necessarily interesting, and so somehow you would want to signpost the ones that are worth paying attention to. Occupation by people or foes could be indicated by things like smoke or campfires or torches so the player can know to go somewhere because there will be something to do or not.

**E4. Are there roads? If so, do they join the fast travel points, and is following one the normal way to go overland?**

**Answer:**
Yes, there will be roads, and they will be markedly safer than going overland. And yes, they will be somewhat adjacent to portal entrances and exits because those are adjacent to settlements.

**E5. Are there living settlements? How big is the biggest, and how many are there in one stretch of country?**

**Answer:**
Yes, there are settlements as above. The largest may be a dozen inhabitants.I think the number of settlements will be somewhat aligned with the number of biomes. Not that there will necessarily be a one-to-one relationship, but there will be a relation, and it will make some sense based on the basic difficulty range of that biome.

**E6. What is the biggest man-made thing in the world, and from how far should it be seen?**

**Answer:**
Let's say 50 kilometers, like the farthest land mark. And let's say it's the ruins of a city and/or large castle

### F. Playing on the land

**F1. Outdoors, what is the player doing most of the time?** Put these in order, and strike any that are not in the game.
- fighting
- running towards something
- climbing and jumping
- looking for a way in or a way round
- solving puzzles
- finding things
x surviving (cold, hunger, night)

**Answer:**

**F2. "Battle your way across the landscape": what is out there to fight?** Wandering creatures, camps, patrols on roads, things that guard landmarks?

**Answer:**
All of these things.

**F3. How much of the play is underground or indoors, against outdoors?**

*Starting guess:* about half and half by time, with the outdoors leading you to the way in.

**Answer:**
Yes, about half. I wouldn't favor one over the other, really. Indoor and outdoors can be as difficult and rewarding and designed as the other.

**F4. How big is one place where play is dense** (a ruin and its surroundings, a cave and what leads up to it)**, and how many are there near one fast travel point?**

*Starting guess:* 200 to 500 m across; five to ten within 15 minutes' run of a point.

**Answer:**
I'll take your guess, that sounds right.

**F5. Should the bare land itself be playable in places** (steps and ledges of 1 to 2 m to climb, boulder fields to fight in)**, or is the land only what lies between places that are?**

**Answer:**
Fields will definitely be a place you can fight in, And they will be populated with monsters. Rougher terrain, which is harder for both you and the monsters to deal with may just be less populated.

### G. Scale and awe

**G1. Name a moment of awe you want the player to have.** What are they looking at, and from where?

**Answer:**
Just looking out at the view beneath them, seeing the different places they can go and the different opportunities, perhaps. It may be a ruin, it may be water, it may be a town. The awe is in the layers of the scene and the completeness of the vibe.

**G2. Is true size needed for it, or the look of size?** A 180 m wall is 110 times the character's height. Would 60 m do the same work if the camera and the land around it were set up for it?

**Answer:**
I can't answer this without seeing what you mean. I'm assuming, practically speaking, yes, because people can do tricks with cameras, and that may well work. So, I guess the answer is no. The true size is not needed. It's the look of the size.

**G3. Should the map show the player the whole planet, and should they be able to tell where on it they are?**

**Answer:**
Yes and yes. I think one benefit of having the planet so large is that it's not really giving much away to be able to see the whole planet.But being able to see the planet doesn't mean to be able to see every settlement and road. Those may be covered in fog of war.

**G4. How much of the planet is ever meant to be visited: a few regions, a tenth, most of it?** The earlier proposal was an archipelago of dense regions in wilderness. Does that still hold, with fast travel points as the regions' centres?

**Answer:**
With a planet so large and hand authoring to get a good experience being kind of important, the actual amount that is "meant to be visited" is going to be a fraction of a fraction of a percent. Just because it's there doesn't mean that people want to visit. It also doesn't mean they can't. It also doesn't mean it's not too rugged, as in steep or covered with water. One of the things that the design will need to support is being brave enough to allow the player to find their own way while still giving the player enough clues to direct them. The game will not be a hand-holding one in that respect. One thing the scale does give us is the ability to turn those regions that were not meant to be visited into ones that are eventually. You could also consider the design something like a roguelike where every single possibility is instantiated, and you just have to go find it.

### H. What to build first

**H1. If the next thing built is one stretch of land that shows the game and the scenery joined, what has to be in it?** Tick and add.
- a fast travel point to arrive at
- a far landmark to see from it
- two or three near landmarks
- one way underground, with a dungeon behind it
- one thing people built
- something to fight on the way
- a second kind of country in view

**Answer:**
I don't think we have to go very far from where we've started with our one-off dungeon. A landmark in view that you can travel to to get to a dungeon. A dungeon you can enter and complete, And a portal back to the surface so you can enter again.

**H2. Where in the world should it be?** Near the present start (dry mesa country), or somewhere chosen with the key that goes to a random place?

**Answer:**
It can be at our present start location.

## Open questions

Most of what was open here is now asked in the questionnaire above: how many regions and how far apart (B3, D3, G4), what carries the journey between them (A5, B1 to B5), and what the player does in the wilderness (F1, F2). Fast travel is settled in principle: there is some, it goes where the game means it to, and walking is always allowed. Still open and not asked above:

- Is flight available to the player, and when? It changes what terrain and sightline design can rely on.
- Does anything made by rule count as an activity, or are all activities authored?
- How are regions chosen: searched for on the generated planet, or is the planet made again until good candidates exist?
