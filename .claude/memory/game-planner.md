---
name: game-planner
description: "2026-12-22: the user wants to start on a game planner in Lua, one that watches players and places content ahead of them cohesively; search then place directly, a settlement as the second kind; why a site search is slow, measured"
metadata:
  type: project
---

**The user, 2026-12-22.** They thought most game code was in Lua by now and asked what is left to move, because they want to start on "the game planner": "the piece that watches what players are doing and places sites in front of them ... the very, very start of it ... an overall planner to coordinate the placement of content when players are playing in the world and keeping it a cohesive result." They imagine "a relatively small amount of primitives":
- searching for a place that can physically fit a chunk of content, and putting it down;
- watching players and their overall progress;
- searching for places where it can be put without players noticing;
- all of it "a combination of what players need and what makes sense to naturally be in the place": "a town might have a graveyard or a road might have a bandit camp for harassing travelers."

**Why:** this is the online, just-in-time planner of [[world-as-pipeline]], now wanted as script rather than C++.

**How to apply:** new placement policy goes in Lua, with searching and measuring in C++. Read with [[content-is-offered]] (no strict order), [[world-is-the-world]] (what is placed is everyone's) and [[placements]].

**Decided by the user, 2026-12-22:**
- The planner searches, looks at what was found, and places at the result directly: "You search for something, you find a place for it, and you place it." Not "place this" with the placing deciding where, which "requires you to tell the site placement all the properties of the thing that you want to place. And then you have to accept whatever gets chosen." This replaces B in [[placements]] (a rule asking the world for one more site along a way).
- The second kind of content is a small settlement, not the bandit camp I suggested. Dungeons still have more complexity and room pieces to come.

**My proposal (mine, not objected to):** the planner is a host-only script in its own Lua state, not a kind in the simulation; rules only report what happened; the planner replaces `places::Journey`.

**Why a site search is slow, measured 2026-12-22 (release, throwaway program, a made-up trail of 180 stops over 3.6 km):**
- Level land: 5 ms with nothing remembered, 369 ms with the trail, 360 of it `places::noticed`: 64 places x 180 stops x a line of sight looked at every 4 m. On level land every place near the trail is noticed, so all 64 are always tried.
- The map's own land: 262 ms with nothing remembered (walk 185, first look 73) and 41.6 s with the trail.
- `land::get_ground_height` works out 16 corners to answer for one: 16 us against 1 us on the map's land, the same answer at all 12,000 corners tried.
- Sight looked at every 32 m on coarse heights, with stops merged by 64 m squares: 5.2 ms to 0.015 ms a place on level land, about 500 ms to 1 to 2 ms on the map's; same verdict at 118 of 118 places, though only one of those was unnoticed, and the seconds differ by up to a third.

**Fixed and split the same day (the user said yes to doing it first):** `places::find_rooms(land, RoomQuery, occupied)` (`src/places/rooms.*`) gives rooms of a size, knowing nothing of what goes in them; `places::get_noticed_seconds(land, remembered, top, high)`; `places::make_site(land, room)` digs a dungeon to fit a room; `places::way_to`; `Places::add` places. What to prefer (400 to 550 m, tower in sight, 10 s) is in `Journey::Search::look` in `journey.cpp`, for the planner to take over. `get_ground_height` at a block's corner works out one height.
- The coarse heights of the trial above were wrong on hills (up to 30 % of visible towers called hidden: big blocks leave small valleys out). Built instead with the real ground every 32 m: about 0.7 % wrong, nearly all calling a hidden one seen.
- 100 hilly starts with nothing remembered: 2 find no site, 3 did before.
- `locks.h` went the same day: a level carries a general list, `contents`, and keys and doors are their scripts' own business (see [[things-and-partitions]]). Next, in the order agreed: the planner script; a small settlement.

**The user's idea, 2026-12-22, to be fitted together with the planner:** land that is not flat is certain to come back ("The game isn't going to be flat"). Placing and reshaping the land "interlock pretty tightly": verbs that search for places that can host a site while also allowing the land to be reshaped to fit it, the planner staying ahead of the players and allowed to terraform, "in such a way that the land moves minimally to fit the site". They called it "pretty big sky". Agrees with [[game-first]] ("building the terrain we want for the gameplay").

**My answer (mine, unanswered when written):** levelness stops being pass or fail and becomes a cost, the earth moved; a placement carries the shape of its ground as it carries its hole today; a way on foot likewise has a cost, which makes roads; nothing reshaped under what stands or in sight. Build it after the planner and a settlement work on level land, as the first step of bringing hills back.

**Agreed by the user, 2026-12-22 (later):** planner and settlement on level land first, reshaping as the first step of bringing hills back. "what we're attempting to place defines the requirements of the placement", so requirements are a parameter of the search. Their idea: a search gives a ranked list of best results over several types of placement, not one type, so the planner need not start from its decision and can "choose based on preference and cost. like searching google maps and getting the option of several destinations or routes." They expect search and indexing to need thought as things placed and types grow.

**My answer (mine, unanswered when written):** look the ground over once and hold every kind's requirements against that; costs given apart (earth moved, noticed, walk), weighed by the planner; walks only for the few best; placed things found by the columns there are now, with a kind on each; spots offered by what is placed (beside a town, along a road) besides the rings.

**The planner built 2026-12-22, after the user agreed to the calls, the draft script and what goes ("Yes, that sounds like the right way"):**
- `assets/planner.luau`: `step(player, world)`, a turn about once a second for each player, one turn at a time for all; gives back seconds to wait. Its header says what it is given: `player.at/flying/inside`, `player:has_entered(place)`, `world:near/find/way/place`. It keeps nothing; facts are kept with the player (`places::Player::been`, `through`).
- `src/game/planner.*` runs it: a Lua thread per turn; `find` and `can_walk` yield and are done with `work::start_task`. `Planner::run_turns_for` waits, for a new character with nobody else in. The host gives it the world through `Planner::WorldAccess` (`Host::PlannerWorld`).
- `src/places/spots.*`: `Kind` says what is needed (room, uneven, high), `Search::look` gives every spot for every kind with its costs apart. A second kind is a second entry in `kind_of`, but `Places`, `Placement` and `Site` still only know dungeons: `world:place` and `place.kind` take it for one.
- Gone: `places::Journey`, the ordered list of sites, `game::Going` and the "going to site N" line, `--bot` in the world scene (it now refuses). `site.luau` says `inside` and `through`; what follows is not its business.
- Agreed: any dungeon counts, in any order, whoever it was placed for, so players together share what is near. I said `AHEAD` might have to grow with the players near if a group runs out.
- Added by me beyond the draft: `player.flying` (no turns while flying, or an admin would leave dungeons all along), `spot.faces`, and the seconds to wait.
- Measured, level land: walking 4.2 km past everything, 4 more were placed, all in plain sight; worst tick 3.2 ms.
- A small settlement as the second kind was next; paused by the user 2026-12-23 until it has a reason ([[objects-and-inventory]]).
