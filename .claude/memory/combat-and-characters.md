---
name: combat-and-characters
description: "2026-12-23/24: start of combat; a player's character is a real object in one player record; the input is the state of named controls with the camera's direction, panel choices are requests through the host, movement and use are in Luau, a swing on slot_1; the user's line: camera and interface outside the simulation, everything else inside"
metadata:
  node_type: memory
  type: project
  originSessionId: b033fa08-a57f-49fa-93f2-c405edfd2d03
  modified: 2026-12-24T04:25:44.405Z
---

On 2026-12-23 the user wanted to start on abilities for players and baddies, with "swing" as the first: swing with a baddie in front and it dies. They asked who drives combat, how keys bind to actions that scripts add, and whether the character needs a script.

**Decided by the user**

- "as long as the character gets converted into a real object eventually, I don't really care what order we do it in. I think we should just do it all, essentially."
- One record for a player: "It would make sense to me if the player had a singular record with all its held items nested inside ... having them in separate records just separates things where it is not necessary and not quite logical."
- Small utility records (such as one for the list of characters) are fine, but "it should be intentional". None exists yet. `issues.md` notes that the list and the trails read every whole player record.
- They were concerned that the trail in that record could get large. It grew without limit, so it is now trimmed to the 8 hours that the planner reads.

**The conversion, built the same day**

- A player's character is a `sim::Object` of kind `character` in `Objects`, with its id chosen by the host (`sim::is_character(id)`: below `IdAllocator::kFirstId`). Scripts read its values like any object's (and since 2026-12-24 only its own turn sets them). A turn that gives or destroys a character is not applied: only the host adds and removes one.
- Its body and `Controller` are still in the partition, as for walking objects. It has no `walks` value: a character always has a body.
- `sim::CharacterObjects{character, held_objects}` is a character out of the simulation. `Simulation::add_character(CharacterObjects)`, `remove_character` and `copy_character` use it, and so do the `CharacterAdded` change and the host's `ActivePlayer::kept`.
- The store's `player/N` is one record: the fields of `places::Player`, then `character` and `held_objects`. `holding/N` and `places::Player::feet` are gone: the position is the character object's.
- `Simulation::get_objects()` includes characters. Column contents for storage never do.
- Being an object, a character gets a turn each tick from `assets/kinds/character.luau`, and can read the messages sent to it.
- World format 15, `session::kBuild` and recordings 23, `CHECK_CHECKSUM` `260de6858de41804` (debug and release agree).

**The user's answers, 2026-12-23**

- Hurt by message: "Yes, I think hurt by message makes sense to me."
- "movement can stay in C++ for now."
- Slots, not named actions: "I think we should probably just bind by slot from the start ... we could just define our actions for all our slots up front." So nothing is declared by scripts: the slots are ordinary actions in `src/client/controls.h`, and the character's script decides what a slot does. Actions that scripts define still wait for an interface panel that needs them ([[key-bindings]]).
- The conversion was committed on their word ("let's commit it"), as `f8ca540`.

**The input rethought, decided by the user 2026-12-23/24** (this replaces the slot bit field above, which was never committed)

- They called the input struct "kind of a junky design" and the fixed slot bits "real restrictive", and wanted far more than 8 slots for an action bar with complex chords.
- The line they settled on: "Keeping the camera outside and the interface outside. But everything else inside does make sense to me. Either we've got it right this time, or we're going to end up coming back later and putting more in the simulation."
- The input is the state of the bound actions, by name, each with a value (analog too): "a list of actions that have already been resolved through the bindings, and all they are names of those actions. Along with a value for things like analog joysticks and triggers." No ids, no fixed count. The character's script does "the whole kit and caboodle" from them.
- Where the player looks goes in the input as one of those values; the camera rig stays on the client, per frame. They accepted this though the sent camera "was not really intended to be an integral part of the system, but rather a monitoring mechanism for replays".
- Choices made in a panel (use this object, drop that one) are commands through the host, delivered to the character's script, not part of the input. My proposal, which they agreed to.
- Movement is ported to Lua now, reversing "movement can stay in C++" from hours before: C++ reading `move` and `jump` privately hid logic from the script.
- Names on the wire: "the action names should compress if we are training the compression dictionary with them."
- Order they chose: the input as named controls; movement and `use` in the character's script; then the swing on top.
- I had first proposed actions with arguments in the input. The user's point against it: that keeps part of the rules on the client. Do not propose it again.

**Built 2026-12-24, committed that day on the user's word with the review's fixes below**

- `sim/input.h`: `Input` is a sorted list of `Control{name, value}` for the controls not at rest, each value three parts from -1 to 1 in 32767ths. `merge_inputs` keeps a control that the later input lacks (so a short press survives); `predict_input` returns the same. `make_push_input(east, south)` and `make_input({names})` for bots and checks.
- The client sends the keys of its bound actions as names (`kCharacterButtons` in `src/client/controls.h`: jump, down, use, slot_1 to slot_8), the push of `move`, and `camera`: yaw, pitch and the player's own turning, in half turns (`Seat::read_player_input`). Without a `camera`, forward is north.
- Panel choices: the client sends `game::AskCharacter{seat, name, values}`; the host checks it against the kind's `requests`, tells followers with the change `RequestMade` and passes it to the character (`Simulation::send_request`). The inventory's Use and Drop go this way.
- Movement is `assets/kinds/shared/movement.luau` (`movement.step(self, sim, wish)`), used by `character.luau` and `baddie.luau`. `src/sim/character.*` and `sim::Controller` are gone; the movement state is values on the object (`facing`, `late_jump`, `safe_place` and so on). A simulation without the game's kinds has characters that do not move, so checks pass `game::load_kinds()`.
- A script moves its own body at once through `sim:` functions (`move`, `is_on_ground`, `stick_to_ground`, `set_place`, `find_ground`, `measure_clear`, `has_fallen` ...), which reach it by `Turn::get_body()` and `sim::Bodies`. Places are opaque (`sim:get_place`, `add_offset`, `get_place_offset`).
- `character.luau` also turns the stick into a heading (the steady steering, ported from the client; `steer_again` is no longer a setting), keeps `usable` (what `use` would use, which the client and the bot read through `Simulation::find_usable_object`), uses with `sim:use(object, with)` (a nested turn for the object's `used`), drops, and swings on `slot_1`.
- The simulation interprets only these values: `box`, `walks`, `facing` and `portals_used` (a portal turns and counts), `flying` (nothing collides with it; `set_modes` sets it).
- Kinds share scripts in `assets/kinds/shared` with `require("./shared/NAME")`.
- The wire's dictionary is trained with a sample input (`make_sample_input`). One message packed alone: a client's input 69 bytes plain, 62 with the old dictionary, 39 now; a tick update for two walkers 248, 87, 70.
- Fixed on the way: the host queued resends oldest first, and a link with over 8,000 bytes waiting drops what was queued first, so a client that fell behind never got the tick it needed once updates passed 195 bytes. Resends now go newest first.
- Measured in release: a lone character's tick 5.9 microseconds; movement in Luau about 2.5 microseconds a walker a tick, physics included. Compared with C++ on 2026-12-24, on a flat floor with 100 walkers, microseconds a walker a tick, everything included: 1.0 before the port (f8ca540), 2.9 after it; the same rules in C++ on the new interface 1.45, or 0.98 with the state in a struct in place of named values; Jolt alone is 0.7 of each. Then a turn was made to remember its own object and body, instead of looking them up on every call: 2.35 now. The user expects to move expensive parts back to C++ selectively, if ever.
- World format 16, `session::kBuild` and recordings 24, `CHECK_CHECKSUM` `db9bc840e38ce6fd` (debug and release agree). The dungeon, replay and doorway pictures were renewed: the bot ends a few centimetres off.
- Known and in `issues.md`: a turn cannot change an object that an earlier turn changed in the same tick, and a moving character changes itself most ticks; the character looks for a usable object every tick.
- To drive the real client with no window I patched `Seat::read_player_input` for a moment to set controls by tick from an environment variable and print where the character went, then took the patch out.

**Not built:** the player has no health and nothing hurts it; a baddie has no health either (one `hurt` destroys it); no action bar, and nothing shows which skill is in a slot; actions made at run time for a bar's buttons.

**How to apply:** nothing in C++ reads a control by name; what a control means is the character's script's business. Harm goes as a `hurt` message that the victim's own script answers. What only shows (camera, interface) stays out of the simulation ([[draw-between-ticks]]). See [[things-and-partitions]], [[key-bindings]], [[modes-and-commands]], [[objects-and-inventory]], [[keep-it-forgiving]].
- Design review by an agent, 2026-12-24, gone through with the user one finding at a time. (1) Done: a client rolled back every tick while another player only turned their camera, because the predictor compared inputs. It now compares the hash of each predicted tick with the host's, and the simulation keeps only the names of the controls held in the tick before. The user called limiting what the client sends a band-aid. Hashing costs about a quarter of a tick (66 on 240 microseconds with 100 walkers; copying the state 86). (2) Done: scripts of the simulation get an approved list of `math` and `vector` (src/sim/script_math), with Jolt's trigonometry; removing a function from the library is not enough, because the compiler calls builtins directly. If the calls get expensive, the user is open to patching Luau. (3) and (4) done with the user 2026-12-24, with buffering settled: see below. Still to go through: knockback (an upward push on the ground is lost), `sim:give` with a place does nothing to a walking object, lists in values, projectiles.
- **Script errors, decided by the user 2026-12-24:** a Lua error in a kind's script aborts the program under every configuration, on hosts and clients. They rejected turning a kind off (it would have to be synchronized) and any list of scripts that may not be turned off: "we're sort of optimizing for a hypothetical, and we should probably just see how hard it is to make these scripts reliable." A bad request from a client is the client's fault instead, and is ignored: a kind declares `requests` with their types, and the script checks the meaning.
- **Buffered turns, settled by the user 2026-12-24** after I had wrongly taken an answer as a yes to immediate changes: changes stay buffered to the end of the tick, and a script sets values only on its own object (an error otherwise) and messages the others. A script sees its own values and motion at once, and all else as at the start of the tick. Why: every script reads the same world, a big fight can later be split over threads, and going from buffered to immediate is easier than back.
- The host saves at least once a minute while there are players (`game::kSaveTicks`), so a crash loses little. `session::kBuild` and recordings are 26 since the hit shapes. `ObjectTold` became `RequestMade`, `send_to_object` became `send_request`.
- `sim:use` and `used` stay as they are, agreed 2026-12-24: they say what can be used, work on held objects (which get no turns or messages), and have a checked shape. The user expects more that a kind can tell about its objects (tooltip, inventory category); wait for real cases (`ideas.md`).
- The user wants load tests eventually: many monsters interacting, against targets for CPU use and quality.
- **Collision view, asked for by the user 2026-12-24:** it must match the simulation 100%, need no authoring and not be able to go out of date: "literally just rendering collision geometry on the screen". Built and committed that day: the debug view `collisions` (`src/client/collision_view`, `sim/collisions`, `sim/queries`; colours in docs/simulation.md). All tests of the physics world go through `sim::Queries`, which lint checks. Never add shapes to the view by hand; give them to Jolt.
- **Hits go through shapes, agreed with the user and built 2026-12-24.** The user: no one-off hit tests, shapes should "exist within the Jolt physics box, and we can just have their physics off". The values `hit_from`, `hit_to` and `hit_radius` on an object are the source; Jolt gets a body made from them each tick, never added to its world (`src/sim/hit_shapes`); `sim:find_hits` says what it touches, `sim:get_touches` what the body itself touched. How it works is in docs/simulation.md under Hits. Only objects with a body can have one, so a projectile or a trap needs more.
- The swing sweeps a capsule along the arc and ends at the first wall. Reach kept at 2.5 m to the middle of a target; the height it covers went from 1.5 m to 1.15 m above and below, and it follows a slope. The user has not judged the feel yet.
- The drawn blade was deleted at the user's wish, so a swing shows nothing unless the collision view is on. If that annoys, draw the hit shape as a solid block. The real sword is later art, always visible, and apart from the hit shape, which stays more generous.
- Landing on a baddie counts when the capsules touch (`landed_on`), no longer up to 40 cm early. It still vanishes in one instant, which the user finds odd.
- **One debug view at a time, decided by the user 2026-12-24:** the setting `screen.debug_view` (off, wireframe, collisions; the first real use of `settings::Choice`) replaced `screen.wires` and the option `--show-collisions`; it has no key, by the user's word the same day: "bindings are another category where we should just probably not have non-user facing instances", while settings that players will not see are fine for now and get hidden before shipping. New debug views are new choices there. Tests stay on screen for a second; a quarter was too short for the user. Wanted fairly soon: messages on the screen that stack and vanish (bzr's "spew box") (`ideas.md`).
