# Drawing

`src/render` draws with Vulkan. Its input is a `Picture` (`src/render/scene.h`), and meshes and instances that it keeps between frames (`src/render/renderer.h`). Nothing in the input depends on Vulkan. `docs/gpu-scene.md` has the reasons for this design, and measurements.

## A frame

1. New meshes, changed instances and new glyphs are copied to the graphics card.
2. `cull.slang` goes through all instances, and makes a list of draws for each view and each group of instances. It leaves out what the view cannot see.
3. For each pane, the view through a doorway is drawn first, if there is one. Then the scene is drawn, and shows that image inside the doorway. Both use `mesh.slang`.
4. `fsr3.slang` scales each scene up to the size of its pane. It combines several frames, which also removes jagged edges.
5. `overlay.slang` draws the interface into an image of its own.
6. `present.slang` puts the scenes and the interface together, and converts the colours for the screen.

`read_pixels()` repeats the last step, always without HDR.

## Views and groups

- An instance has a mask of the views it is drawn in, and each view has a bit.
- Instances are in one of five groups. Scenery is the pieces and the ground, and the only group that the debug view `wireframe` shows. Doorways show the view behind them, or the background. Lines and LinesOnTop are meshes made of lines instead of triangles (`render::make_edges`), in the instance's plain colour. LinesOnTop is visible through everything. Others is everything else.
- Positions are relative to an origin in whole metres. Instances and scenes have one each, so the numbers stay small far away from the start of the world.

## Culling

`cull.slang` runs three passes over the slots of the instances, in groups of 64:

1. `count` counts the draws that each group has for each list.
2. `scan` turns the counts into the place where each group's part of a list starts.
3. `write` writes the draws there.

So a list is in the order of the slots, and the same instances are drawn in the same order in every frame.

An instance is left out if its box is outside one side of the camera's view, or on the near side of the doorway it is seen through. The box is made wider by the sideways shift of the ground's far form, and lower by the curve of the world. Nothing is left out for being too near or too far.

## The ground

Ground is drawn in several block sizes, and changes from one to the next with distance. Each size is a ring. A mesh for a ring stores its shape in the next size too, which is its far form. `docs/land-drawing.md` explains how these meshes are made.

## Text

The interface is blended in linear light. Fonts are made to look right when blended in sRGB, and in linear light the same glyph is heavier if it is light on dark, and thinner if it is dark on light. `adjust_coverage()` in `overlay.slang` corrects this from the brightness of the text. It assumes a background of the opposite brightness, where the difference is easiest to see. Shadows and glows are not corrected.

## Bodies

Characters and baddies are drawn as models with bones, with a box for each bone. This is part of the client, and the simulation knows nothing about it: its capsules still decide what collides, and an animation never moves a character or decides a hit.

- A look names a model file, a colour and a height (`assets/kinds/shared/looks.luau`). `src/animation/model.cpp` reads the file, which is a binary glTF, and passes its clips to ozz-animation, which samples and blends them. The boxes come from the file's mesh: each is as large as the part of the mesh that its bone moves. Small bones, such as fingers, are part of the box of the bone they hang from.
- The script of the kind chooses what the model plays, in `get_animations` ([simulation.md](simulation.md), Looks). The engine has no idea what standing or attacking is.
- `src/animation/body.cpp` plays it, and fades from one clip to the next in about a tenth of a second.
- Animations can lie on top of each other. One that is only for a bone, and all that hang from it, leaves the rest to the ones below, so a character can attack while its legs run.
- Steps keep pace with how fast the body really moves, so that feet do not slide, and a character that pushes against a wall stands still (`src/client/looks.cpp`). The script lists clips from slow to fast, with the speed of the feet in each, and a speed in between mixes two of them. So these clips must all start with the same foot.
- A look can attach boxes to a bone, by its name in the file. The weapons in the hands of characters and baddies are such boxes (`looks.luau`). They are only drawn: the hit shape decides what an attack hits, and each weapon is about as long as that reaches.
- `src/client/bodies.cpp` keeps a body for each character, and moves them once a frame.

The mannequin and its clips are from Quaternius' Universal Animation Library (`assets/models/mannequin.txt`). The file is in Git LFS, and packages do not have it: the game downloads it (`assets/fetched.txt`). Run `uv run build.py publish` after changing it. It has many more clips than the game plays.

## Movement between frames

The simulation runs at 60 ticks a second, or at the rate of the world, and everything that moves is drawn between its last two ticks: characters, and objects without a body, such as projectiles (`src/client/lying_objects.cpp`). A move faster than 120 m/s, which is 2 m in a tick at 60, is a jump, and is not blended.

FSR 3 needs to know how far each pixel moved. The renderer keeps the camera of the last frame for each view, and an instance that moves has its transform from the last frame. When a camera jumps, such as through a portal, FSR 3 starts again.

The passes of FSR 3 run in the order of the entry points in `fsr3.slang`. They find the motion and depth of the nearest neighbour of each pixel, make mip pyramids of the luma and the farthest depth, find where the shading changed or something came into view, and then add the frame to the ones before it.

## Colours and HDR

- Scenes are drawn in linear light, where 1 is white and more is brighter.
- Without HDR, white is the brightest, and the swapchain's format converts to sRGB.
- With HDR, the picture is sent as HDR10. White is as bright as the desktop's white, and brighter light uses what the screen has left.
- Light above white is bent towards the brightest the screen can show. This is simple for now, since nothing in the world is brighter than white yet.
- HDR is used if it is on in the settings and on the desktop, and if the screen supports HDR10. The log has a line whenever this changes.

## Differences between machines

- The first format in `kWorldFormats` that the graphics card supports is used for scenes.
- Vulkan 1.3 is required. `create_device()` lists the other features.
- A Mac has no Vulkan. The app contains a loader and the KosmicKrisp driver, and builds use the ones from Homebrew. That driver cannot draw the debug view `wireframe`.
