---
name: placements
description: 2026-12-20: a general mechanism for what is put on the land (sites first, a house as the user's example): added, changed and removed, only by a thing's rule (B: a site's own rule asks for the next along a way), whole where a client holds the simulation and its outside to about 2 km; the four steps and how far they are built
metadata:
  type: project
---

**What the user asked for, 2026-12-20.** When I asked which sites a client should be told, they answered: "how specific id this choice to sites? i'd rather like to have a general mechanism for changing the look and content of the land and it seems like sites are a good analog. you could imagine placing or removing a house, just as an example."

**Their decisions on my three questions:** "added, removed and changed should all be possible. these actions would only happen through a thing (trusted game logic) triggering it. 2km sounds about right."
- So a placement can be added, changed in place, and removed.
- Players do not ask the host for it directly: a thing's rule does, and that is trusted game logic (see [[things-and-partitions]]: "all the code that ticks and perform actions on things is trusted").
- A placement's outside is seen to about 2 km.

**My reading, not confirmed point by point:** a thing asks the world tier, which is the host, and the host does it between ticks and tells followers; the thing does not make the placement inside the tick (making a site takes 150 ms, and the world tier is the one that is not re-run by anyone). The journey's own placing of sites stays the world tier's.

**The shape I described and they did not object to**
- A placement: an id, a kind, a place and whatever the kind is made from. Each kind says how to make its footprint, holes, pieces, portals and things, and separately its outside. Sites are the first kind; no second kind is to be invented until the game has one ([[no-unused-support]]).
- What changes while it stands (a door opening) is a thing in the simulation; a placement is fixed between being placed, changed and removed.
- Two ranges for every kind: whole where a client holds the simulation, outside only as far as it is seen.
- Kept and found by column, as things are.

**Order agreed by my saying it and their going on:** (1) placements stand alone by id, added, changed and removed; (2) told by range; (3) a thing's rule can ask the world; (4) kept by column in the store.

**Step 1 and the rule's way in (step 3), built 2026-12-20, uncommitted when written**
- `places::PlacedSites` keeps sites by number (`add`, `put`, `remove`, `find`, `next`); `world::placed(number, placement)` makes one by itself. The next number is kept (`world/next_site`) so a number is never given twice.
- Changes `SiteAdded` (put or replace) and `SiteRemoved`; told `SiteShown` (carries its number over bytes) and `SiteHidden`. Followers hold sites by number (`FollowerWorld::update_sites` rebuilds the land's holes); the stage holds them in a map and rebuilds the level from its base and every site on any change (`relevel`), with a site's meshes kept spare when it goes.
- `Turn::send_to_world(name, values)` / `sim:send_to_world(what, with)`: a rule says something to the world; `Simulation::get_world_messages()`; `Host::handle_rule_messages` handles `remove_site {site}` and `replace_site {site, seed}` after each tick. Placing by a rule is not built: nothing in the game needs it yet.
- Whatever lies of a site that changes or goes is taken away by the partition rule (`gone {site}`): every thing of a site carries `site`, its number.
- The host and a follower can be given kinds (`game::create_host(..., kinds)`, `game::create_follower_world(message, kinds)`), which the check uses for a kind of its own that asks.
- Correction to what I told the user: sites are placed up to 1,100 *cells* off, which is 550 m, not 1,100 m. They still chose about 2 km for how far an outside is seen.

**Superseded 2026-12-22 by [[game-planner]]: rules only say what happened, and the planner places; `Journey` is gone.** **B chosen 2026-12-20 ("let's do B"): rules ask for placing too.** I had told them sites were placed by the host's journey code with no rule, against their "only through a thing", and offered A (one door on the host for the journey and a rule) or B (the went-in and came-out tests become a rule's, which asks the world). Built, uncommitted when written:
- Each site has a thing of kind `site` (`assets/kinds/site.luau`), laid with the rest of what is in it (`game::laid_out(site)` in `game/object_messages.h`) and gone with it. It lies at the lowest corner of the envelope and carries `within`, the ids of the characters that were inside last tick.
- A character newly inside: `sim:send_to_world("place", {kind = "site", along = character, after = site})`. One that was inside and is now within 3 m of the way out: `sim:send_to_world("through", {site, who})`.
- `Host::handle_rule_messages` does both through the journey (`Journey::went_in(number)`, `came_out(number)`, `pass_over()`); the host no longer reads positions or counts portals for this, and no longer looks for a site every tick. World format 8, since a kept world from before has no site things.
- **Not as I had described it:** I said the rule would say `place {kind = "site", near = ...}`. It cannot: the next site is placed from the way out of the *last* site of the way (two are kept ahead so that one is never placed where the player has just been), which the site being gone into does not know while the way is kept by the host. So the ask is `along` a character. `near` comes with the first rule that knows where.
- **Still the host's with no rule asking:** the two sites placed before a new character is in the world (`Host::begin`, which also picks the start by whether they can be placed), and looking for what a way lacks as a character joins.
- Check: `checks_way` in hostcheck (put inside, placed; put at the way out, through); removing `site.luau` fails three checks.

**Step 2, told by range, built 2026-12-20 after "let's continue" (uncommitted when written).** Two channels, each with its own range, both decided by the host alone:
- *The simulation's.* A client's own simulation has the sites over the parts it holds (a site is over every column within 64 m of its extent, which is how far ground is gathered round a body). `session::Game::holding(client, parts, anew)` replaces `before()`: the server asks it for each following client before each tick and at `FollowStarted`, and the host answers with `SiteAdded`/`SiteRemoved` by comparing a per-client record (`Host::sees_`, number to stamp) with `sites_over_`. Nothing about sites goes through `Server::did` any more, and `Server::tell_all` is gone.
- *The view's.* `Host::show_sites` tells each client `Placed{site}` whole within 256 m of one of its characters (kept to 384 m), as `places::placed_outside` to 2 km (kept to 2.2 km), and `Unplaced` beyond; looked at again when a character has moved 8 m or any site changed (`last_stamp_`). A client with no player is told none. `PlacedSite::whole` crosses the wire.
- **My deviation, told to the user:** I had said "whole where a client holds the simulation". The view goes by distance instead (256 m), because a whole site is 86 to 115 MB of mesh against 5 MB for its outside, and held parts reach 500 to 800 m and flap at column edges. The simulation's channel is by held parts, as said.
- `dungeon::make_exterior(envelope, cutting)` / `site_outside(site)`: the cutting's stone and the tower, exactly the whole site's pieces there (`cut()` shared with the maker), no rock, portal or locks.
- `session::kBuild` 13, recordings 13. Checks: `check_site_range` in hostcheck (near, 3 km off, back, whole at the mouth, kept whole at 300 m, outside at 600 m; `Follower::has_sites` holds a follower to exactly the sites over what it holds), worldcheck compares the outside piece for piece.
- Step 4 (kept and found by column in the store) is what is left.

**Step 4, kept and found by column, built 2026-12-20 after "yes commit and continue" (uncommitted when written).**
- The store keeps a site once, by number (`site/N`, as before), and an index of the columns its extent is over (`column_site/E/S/N`, empty values): written together in `Host::keep`, with the columns a changed or removed site was over taken out first (`WorldState::unkept_sites` is now number to those columns). World format 9. Opening a world reads no site.
- `places::PlacedSites` has only the sites wanted since the world was opened. `set_storage(SiteStorage&)` (the host's `StoredSites` over the store); `load_area(low, high)` reads each column of a square once; `find_or_load(number)` reads one by number; `find` is those here only; `over(low, high)` is the sites here over a square by an in-memory column index, which `near`, `extents(low, high)` and `marks(low, high)` use. No more scans of every site: the journey's search takes sites within 1,100 m of where it looks from.
- The host looks two columns round each character after every tick and before a character is added (`load_sites_near_players`, `load_sites_near`), and 2.2 km round a client's characters when what it is shown is looked at. `update_standing_sites` gives every site here its stamp, hole and ground, cheap when nothing is new; it is called wherever what stands is gone by, because a journey reads its own sites (`find_kept`) behind the host's back. `site_placed(number)` is the one place a new or changed site is marked to be kept and told to the simulation (site thing, keys, doors); sites merely read are not told again.
- With no store there is no keeper and everything is in memory, as with things.
- Not measured after this: placing a site in a world of hundreds (was 16 ms at 200 sites, 33 ms at 400, from scanning every site). The scans are gone; nobody has filled a world to see.

**Changing and removing taken out 2026-12-25,** with the user's agreement ("add it back when something needs it"): `replace_site`, `remove_site`, the `remove_site_objects` message to partitions and the stamps of sites. Nothing in the game asked for them. A site is placed once and stays; a client still drops those that are far away. `33ab073` is the last commit with them.

**Facts found:** a site is made from its number and placement alone (`world::made(number, placement)`); `Places::add` and `FollowerWorld::put_site` take sites only in the order placed; nothing removes one; the stage and renderer cannot drop a site's meshes; sites are placed up to 1,100 m off (`kSitesWithin`) with a tower 36 m high.

Related: [[telling-clients-what-they-need]], [[world-as-pipeline]], [[world-storage-direction]].
