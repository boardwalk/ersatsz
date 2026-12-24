---
name: combat-and-characters
description: "2026-12-23: start of combat; a player's character is now a real object, saved in one player record with what it holds; my proposal for abilities (hurt by message, actions declared as data) waits for the user's answers"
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

**Built the same day (uncommitted when written; the user had not asked for a commit)**

- A player's character is a `sim::Object` of kind `character` in `Objects`, with its id chosen by the host (`sim::is_character(id)`: below `IdAllocator::kFirstId`). Scripts read and set its values like any object's. A turn that gives or destroys a character is not applied: only the host adds and removes one.
- Its body and `Controller` are still in the partition, as for walking objects. It has no `walks` value: a character always has a body.
- `sim::CharacterObjects{character, held_objects}` is a character out of the simulation. `Simulation::add_character(CharacterObjects)`, `remove_character` and `copy_character` use it, and so do the `CharacterAdded` change and the host's `ActivePlayer::kept`.
- The store's `player/N` is one record: the fields of `places::Player`, then `character` and `held_objects`. `holding/N` and `places::Player::feet` are gone: the position is the character object's.
- `Simulation::get_objects()` includes characters. Column contents for storage never do.
- A script `assets/kinds/character.luau` with a `step` would get a turn each tick with no more C++, and could read messages sent to the character. None exists yet.
- World format 15, `session::kBuild` and recordings 23, `CHECK_CHECKSUM` `260de6858de41804` (debug and release agree).

**My proposal, not yet answered by the user** (they answered only the two points above)

- Nobody central drives combat. The attacker's turn works out who is hit and sends `hurt`; the victim's next turn decides what that means. I recommended a message over a direct change, because a turn is dropped whole when an earlier turn changed the same object, and lost damage does not matter.
- Movement stays in C++ for now (`src/sim/character.cpp`, 197 lines behind `sim::Body`), as the baddie's does through `self:go`. Port it when platforming is tuned.
- Actions that scripts answer: declared in one plain data file that the client and the simulation both read, carried in `sim::Input` as flags, bound by name (`swing`) now and by slot later.
- Still missing for a swing: `facing` readable by scripts, actions in `Input` and in the bindings and editor, and something drawn (a swing as state over several ticks).
- Order I proposed: character values and turn (now possible), declared actions, then swing.

**How to apply:** ask for the user's answers on those points before building actions or the swing. See [[things-and-partitions]], [[key-bindings]], [[modes-and-commands]], [[objects-and-inventory]], [[discuss-before-reworking]].
