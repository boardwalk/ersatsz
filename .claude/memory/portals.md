---
name: portals
description: 2026-12-16: portals become doorways you see through (fast travel, not a loading screen); one-way, two-sided, 2x3 m; fixed-facing chosen over camera-facing after trying both; plan in 3 steps, all built (step 3 with the camera rework)
metadata:
  type: project
---

On 2026-12-16 the user asked for portals you can see through, to show where they lead: "a hole in space that is hanging there", in place of the gold dais. The inspiration's portals "gave you no indication of where you would end up ... a glorified loading screen"; this game should feel like a real, solid place. Portals will be "one of our fast travel mechanisms" and used a lot. No effects yet; warping, glow or particles noted for later in `issues.md`.

Their answers:
- **One-way, always.** A way back is another portal placed to return, maybe not nearby. Taking a portal should have some cost, so players "can't just jump back and forth willy-nilly".
- **Two-sided:** seen into and gone through from either side.
- **Fixed facing or facing the camera is undecided:** "we'll have to try and see what looks right." Facing the camera would give a full 360 view walking round it.
- **2 m by 3 m** to start; to change when styled.

**Plan I gave (agreed by their answers):** 1) walk-through doorways drawn as dark panels; 2) see through: render the destination from the camera carried through the portal into an image of its own, the doorway sampling it (not stencil: leaves the dungeon cut alone, makes warping easy), one live view per frame, destination land and sites built ahead within ~100 m; 3) the camera crosses on its own, the character drawn on both sides while halfway; later effects, portal-in-portal, several views. Cost to watch: a second draw of the world per visible doorway, against the GPU budget kept for distant land ([[cpu-decides-gpu-draws]]).

**Step 1 built 2026-12-16 (uncommitted when written):** `world::Portal` is `at` (middle of the doorway's foot), `facing` (quarter turns), `to`, `turn` (quarter turns); `through`, `goes_through`, `portal_reach`, `quarter_turned` in `world/level.h`. Offset from `at` comes out at the same offset from `to`, turned. The sim checks after each tick whether the character's middle crossed the doorway (across its plane within 2x3 m), keeps velocity and facing turned, and measures from the new sector. Made dungeons: a stone slab where the gold was with a fixed doorway facing the approach; the bot's circuit has a place 1 m beyond. The headless course has two. See [[seeing-into-spaces]] for the existing view cut.

**Step 2 built 2026-12-16 (uncommitted when written):** `render::Scene::doorway_view` is a `DoorwayView{camera, view}` drawn first into an image of its own; doorways (`View::doorways`) sample it at their own pixel (`fragment_window`). The through view is a cut whose place is everything beyond the doorway's plane (`Cut::beyond`), so lines of sight start at the doorway whatever the carried camera is inside, and where the plane is in something solid it shows cut. A plain box cut was not enough: a carried camera inside the ground showed dark where it should show the world. The stage picks the nearest doorway in sight within 100 m. A `--turning` client option made every doorway turn to face the camera, to compare; after trying it the user chose fixed-facing doorways (2026-12-16) and the option was removed. At the user's word the turning kind was then removed everywhere (world model, sim, checks, course): no keeping support for what isn't used soon. Picture check `doorway` in `build.py`. Open points in `issues.md` under Portals.

**Step 3 built 2026-12-16 as step 7 of the camera rework (uncommitted when written):** the camera lines up straight behind the way through a doorway the character heads into (pitch held so the eye is 0.5 to 2.5 m up); the stage finds which portal was crossed itself (back_through each, `world::back_through` added); the camera follows the character carried back until its eye goes through the hole (`FollowCamera::carry`) or it loses sight of the character through the doorway (then carried at once). Copies of the character drawn in the doorway on the other side; the through view starts at the panel's near face. Details in docs/camera.md; open points in issues.md.
