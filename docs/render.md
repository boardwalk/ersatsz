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
- Instances are in one of three groups. Scenery is the pieces and the ground, and the only group that `wires` shows. Doorways show the view behind them, or the background. Others is everything else.
- Positions are relative to an origin in whole metres. Instances and scenes have one each, so the numbers stay small far away from the start of the world.

## The ground

Ground is drawn in several block sizes, and changes from one to the next with distance. Each size is a ring. A mesh for a ring stores its shape in the next size too, which is its far form. `docs/land-drawing.md` explains how these meshes are made.

## Movement between frames

FSR 3 needs to know how far each pixel moved. The renderer keeps the camera of the last frame for each view, and an instance that moves has its transform from the last frame. When a camera jumps, such as through a portal, FSR 3 starts again.

## Colours and HDR

- Scenes are drawn in linear light, where 1 is white and more is brighter.
- Without HDR, white is the brightest, and the swapchain's format converts to sRGB.
- With HDR, the picture is sent as HDR10. White is as bright as the desktop's white, and brighter light uses what the screen has left.
- HDR is used if it is on in the settings and on the desktop, and if the screen supports HDR10. The log has a line whenever this changes.

## Differences between machines

- The first format in `kWorldFormats` that the graphics card supports is used for scenes.
- Vulkan 1.3 is required. `create_device()` lists the other features.
- A Mac has no Vulkan. The app contains a loader and the KosmicKrisp driver, and builds use the ones from Homebrew. That driver cannot draw `wires`.
