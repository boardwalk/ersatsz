---
name: design-direction
description: "Target design for ersatsz: grid-aligned Super Mario 3D Land-style platforming plus more serious, Dark Souls-ish combat; readability is a stated priority"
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

**Why:** this sets what "good" means for level, camera, and controller decisions that the code alone does not show.
**How to apply:** judge level-kit, camera, and movement choices against both halves (precise grid platforming and room for melee combat), with combat taking priority where they conflict (my reading of "weighted heavier"). Tune combat forgiving and crowd-friendly rather than tight and punishing; the "Dark Souls-ish" wording above is superseded by the hack-and-slash steer where they differ. Keep attack behaviour per enemy rather than in a shared base that assumes a telegraph. Raise camera and visibility consequences when they bear on a decision, without starting that work unasked. See [[project-overview]].
