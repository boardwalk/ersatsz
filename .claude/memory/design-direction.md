---
name: design-direction
description: "Target design for ersatsz: grid-aligned Super Mario 3D Land-style platforming plus forgiving hack-and-slash combat, a seamless world with risk/reward dungeon descents; readability is a stated priority"
metadata:
  type: project
---

Stated by the user on 2026-12-09: the game is a platformer/action game. Level design is heading toward a grid-aligned, Super Mario 3D Land-style layout, but with more serious combat than that game ever had ("Dark Souls-ish even"). The user expects fine detail work in making platforming and combat work hand in hand.

The user flagged readability and visibility as needing special care: the player must be able to judge jump distances, and walls or ceilings must not obscure the view. They called this "a little farther on" — noted for later, not current work.

Their intended order as of 2026-12-09: first a representative level for tuning sizes and jump distances, then, once those are roughly locked, an actually interesting level that tests things further.

Updated by the user on 2026-12-10, after the metrics gym existed: action is weighted heavier than platforming. They observed that the gym has no goal, so nothing drives tuning in one direction, and that some gameplay is needed before the platforms mean anything. Their first idea for that gameplay: a foe that pursues the player "in a fairly dumb way" and can damage them, then a way to retaliate, probably melee with a simple weapon such as a sword, iterated from there. This was floated as a possible direction while asking for options, not yet a decision.

Decided 2026-12-10: build the foe first, then the sword. The first enemy uses a telegraphed strike (stop, wind up, lunge, recover). The user was explicit that this is one enemy's pattern, not a rule: enemies will vary in complexity, strikes will differ, and hordes or decidedly easy monsters may have no telegraph at all.

Combat ideas from the user, 2026-12-10 (they flagged some as "perhaps thinking too far forward"):
- The player's sword has light, medium and heavy attacks: heavier means a slower wind-up and more damage.
- The grunt and the player "should play by roughly the same rules"; the grunt may simply use heavy attacks. Whether the player lunges is open.
- Later: auto-attack that repeats the strength of your first attack on one enemy until it dies (the user doubts this works with a lunge on medium or heavy), and lock-on that retargets the next enemy when one dies. That is meant for simple crowds; dangerous enemies mixed into a crowd should still demand manual attacks or dodging.

Genre steer from the user, 2026-12-10, after playing the first sword build: aim at hack and slash / beat 'em up, not precision combat ("not particularly looking to make the game that tight"; they said I had been trending too precise). They raised health and stagger times themselves. Combat should not normally put anyone in the air: no upward knockback or launches "quite yet". Enemies must collide with each other rather than overlap.

Knockback removed at the user's request, 2026-12-10: being hit must not shove the player or interrupt their attack. Their words: it "gets in the way", is "more annoying than satisfying", and having to time attacks precisely to stagger an enemy first is "not the type of game I want to make". I removed the push from enemies too (my reading of "get rid of the knockback"; it also keeps repeat attacks in reach) and kept enemy stagger from medium and heavy hits, which they did not object to.

Attack input decided the same day: one button (pad square/X, left mouse). Tap is light, short hold medium, long hold heavy, and the chosen attack repeats until the player moves, which cancels it. Built so the hold time counts as the wind-up and the tier thresholds are the attacks' wind-up times (my choice, not stated by the user).

Dungeon-crawl framing floated by the user on 2026-12-10 while asking what to build next (a direction to brainstorm, not yet a decision): the canonical scenario is running across an overworld, finding an entrance to a subterranean area (cave, castle sewers and the like), and descending through rooms and levels with monsters and rewards. You go in prepared and descend carefully; stakes rise with depth; you either reach the bottom or find a way to restore yourself. It is a risk/reward trade-off: fail and you return to the beginning "for now", succeed and you get the big reward. They feel the prototype "needs a lot more before it adds up to something" and are unsure what to flesh out to prove the design.

Decided 2026-12-11: build the "descent slice" (a small hand-built dungeon in one level) to demonstrate three things, in the user's words: a general ability to build a dungeon, the trade-off between going deeper and not, and how the survival kit ties in. The overworld is not needed yet. The user also stated that there should be no real differentiation between dungeon and overworld: "it should all be seamless". My reading: one continuous world, no loading screens or separate dungeon mode, and leaving a dungeon means physically walking out.

Rules I chose for the first slice (mine, open to change): coins are carried until the player rests at a camp, which banks them, refills health and flask, and resets the level; death resets the level and loses carried coins; a room's gate opens when its enemies are dead; rooms are open-topped pits stepping downward, to avoid ceilings hiding the view.

What the grid is for, stated by the user on 2026-12-11 after seeing the first dungeon built from 1 m blocks in the new engine: they do not want a "Minecrafty" world where every spot is either empty or a block. The grid only orients what is placed: "the world is full of grid-aligned pieces, but those pieces are not necessarily blocks. though they can be." Anything placed is a whole number of grid units per edge, but its visuals and collision are arbitrarily shaped: "I want the grid to help us make sense of the 3D space rather than have it define the visuals and collision." Slopes are ramps, not stairs ("nobody actually does real stairs"). They also questioned whether a whole metre is too coarse ("a little chunky"), giving the example of two pieces placed half a metre apart so that a gap is deliberately impassable. They added "we're still trying to find what the shape of this world wants to be", so treat grid size and piece shapes as open to change. I answered by building a half-metre grid with box and ramp pieces ([[world-coordinates]]); the user had not yet reacted to that when this was written.

On 2026-12-11 the user decided to stop gray-boxing and build a custom engine ([[engine-direction]]). The design intent above stands; the Godot-specific rules and numbers were prototype choices and carry no weight in the new engine unless the user restates them. Multiplayer is now part of the picture: the user wants shared-input rollback netcode.

**Why:** this sets what "good" means for level, camera, and controller decisions that the code alone does not show.
**How to apply:** build world content as grid-aligned pieces with their own shapes, never as a voxel grid, and reach for ramps where height changes are meant to be walked. Judge level-kit, camera, and movement choices against both halves (precise grid platforming and room for melee combat), with combat taking priority where they conflict (my reading of "weighted heavier"). Tune combat forgiving and crowd-friendly rather than tight and punishing; the "Dark Souls-ish" wording above is superseded by the hack-and-slash steer where they differ. Keep attack behaviour per enemy rather than in a shared base that assumes a telegraph. Raise camera and visibility consequences when they bear on a decision, without starting that work unasked. See [[project-overview]].
