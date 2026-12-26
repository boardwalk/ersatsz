---
name: models-and-animation
description: 2026-12-25/26: characters and baddies are drawn as box bodies on bones, animated with ozz (src/animation), including attacks and death; the steps agreed with the user, what is left out on purpose, where the mannequin comes from
metadata:
  type: project
---

It began with the user's remark that the collision view is needed to see projectiles and swings. They skipped placeholder art ("It's not urgent to be able to play without the collision view") and chose a library that can do what we may need later, "like Ozz animation", with the parts we do not need left out, such as skinning.

**Steps, agreed 2026-12-25:**
1. ozz, a glTF reader (cgltf), and a box body that stands, runs, jumps and falls, for characters and baddies. Built the same day; how it works is in docs/render.md, Bodies.
2. The melee attack, the ranged attack and death, with the upper body apart so that one can attack while running. Built 2026-12-26.
3. A weapon in the hand, and drawn projectiles, as boxes by the user's choice ("Boxes sound fine to me"). Built 2026-12-26: a model in a look has `attached` boxes, each on a bone by name, and objects without a body are blended between ticks (`LyingObjects`). A projectile is a cube because a look cannot tilt; a long one would need that. Drawing a weapon and equipping one are separate; what equipping means belongs with progression, which is designed in one go later.

Skinning comes later, when a real character replaces the boxes, since nearly all ready-made characters are skinned.

**Left out on purpose:** state graphs, foot placement, root motion, a conversion step for models. How long a clip fades is our own code.

**Scripts choose what plays, agreed 2026-12-26.** The user, about step 1, where C++ chose between standing, steps, jump and fall: "Like we're getting dangerously close to encoding too much game into the engine." So a kind has `get_animations(self, motion)`, and the engine only plays, fades and mixes. They were "a little hesitant about calling a function for every tick for every object", since most are at rest: the answer is remembered until a value or a part of the motion that it read changes. Measured: 536 calls in 880 frames with a bot, jumps and a few baddies, and none while running steadily.

**Attacks keep time with their ticks:** the clip is shown at a second that the script works out (`at`), so the cut goes with the hit shape and the arm is up when the projectile leaves. The timing of the attacks was not changed for the clips. In `Sword_Attack` the hand cuts from right to left between 0.33 and 0.47 s, so the sweep of the hit shape was turned round to go the same way. Dead baddies are still grey. Since the same day a player's character plays its death too (see [[combat-and-characters]]). Lying bodies are not tilted with the ground, so on a ramp they sink into it.

**Reviewed 2026-12-26.** The review's final list held one finding, and its notes nine more marked as nits: read the notes as well. Fixed: limbs and weapons at portals, the arm that rose again after a shot and a strike, running on the spot against a wall, the jump pose at the top of a ramp. Left, as they need a second model or matter little: a changed model file keeps the old pose (can crash), `matrix` nodes and transforms above the root joint are ignored in glTF files, a missing model draws nothing, a missing bone's name is logged only for the first model, a finished replay in a window can look smeared.

**The mannequin** (`assets/models/mannequin.glb`, 7.6 MB, 43 clips, CC0) is the current free Standard pack of Quaternius' Universal Animation Library, as the glTF for Unreal and Godot without root motion. itch.io refused my script, so it came from the copy in the GitHub repository NafisRayan/Animate-Rigged-Humanoid-No-Blender, commit 5821923, which has the pack's own licence file. The user, 2026-12-26: models go in Git LFS and are published (`FETCHED_ASSETS` in build.py), like `world.map`, and not in packages: "if I git clone, and then I fetch the LFS files, and then publish, everything is in place." CI has only the pointers, which is enough: its checks use the small game, and a pointer counts as a file that is there, so nothing is downloaded.

The user played both steps on 2026-12-26: "looks like it's as intended in motion", and of the attacks and death, "they look good".

**Measured:** loading takes 80 ms, once; a body costs about 0.015 ms a frame. The speed of the feet in the clips, at the file's own size: walk 0.92, jog 5.9, sprint 8.9 m/s. The jog was left out 2026-12-26, after the user felt that running "is slower than my movement speed": the feet matched, but there were only 2.4 long steps a second at 6 m/s, and walk mixed with sprint makes 2.9. In `Jump_Start` the feet leave the ground at 0.17 s. `Jump_Land` is a deep crouch of over a second, so it is not used.

**How to look at it without a window:** `--headless --scene made --frames N --screenshot`. A bot's levels have no baddies; for those, copy the scripts and models to the scratchpad, take `for_bot` out of `spawner.luau`, and use `--game`.

See [[combat-and-characters]], [[draw-between-ticks]], [[assets-and-downloads]].
