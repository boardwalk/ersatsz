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

**Why:** this sets what "good" means for level, camera, and controller decisions that the code alone does not show.
**How to apply:** judge level-kit, camera, and movement choices against both halves (precise grid platforming and room for melee combat), with combat taking priority where they conflict (my reading of "weighted heavier"). Raise camera and visibility consequences when they bear on a decision, without starting that work unasked. See [[project-overview]].
