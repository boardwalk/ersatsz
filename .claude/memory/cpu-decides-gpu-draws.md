---
name: cpu-decides-gpu-draws
description: User's steer on 2026-12-11, refined 2026-12-21 — don't grow shader logic early while drawing grey boxes; put work on the GPU when it returns more than it costs, balanced against keeping CPU budget to run the simulation and feed the GPU on a shared-power APU
metadata:
  type: feedback
---

Said by the user on 2026-12-11, about the cutaway shader I had written: "hopefully, we're not trying to do too much in the shader here. I've noticed we sometimes have a tendency to dump a lot of logic in shaders, and some is okay and obviously needed if you're doing things, for example, per pixel. But we shouldn't be afraid to send needed data to the GPU via the CPU where needed. I have a lot of plans for our GPU budget, such as very distant rendering of the world. And so I'd just like to preserve that until we need it." They added that they were not saying the shader was too expensive ("I don't actually know. I'm just commentating").

**Why:** GPU time is earmarked for later features, and shader logic is harder to reason about than data prepared on the CPU.

**How to apply:** when a rendering effect can be decided per object, per room or per frame, decide it on the CPU and hand the renderer plain data (which meshes, in what order, how faded). Reach for per-pixel shader logic only when the decision really differs pixel to pixel, and say what it costs. My own note: the per-sample shading I enabled for the cutaway (the shader runs four times per pixel) is exactly the kind of cost this is about.

**2026-12-13, on fixing the popping between sizes of land block:** "I'm not entirely against doing things in the shader, especially if it's the way people typically do it." So the blend between block sizes is in the vertex shader (`render::FarForm`: each vertex carries a second height, normal and colour, and the shader turns it into that with distance from what the camera looks at). My reading: the rule still stands as a default, and a standard technique that genuinely needs per-vertex or per-pixel work each frame is a fine exception; say so when making one.

**Refined by the user on 2026-12-21**, when the GPU scene was chosen (see [[gpu-scene]]): "What I was afraid of there is putting too much logic in a shader too early when we were drawing something quite simple. These shaders tend to grow in complexity over time. And it seemed pretty early in the process to be doing something so complicated when we were essentially drawing gray boxes. My refining of that rule would be that if it returns more than it costs, then fine, put something on the GPU. But that has to be balanced with having budget on the CPU to keep both the simulation and the GPU fed. This is especially difficult because we're on a APU, which shares a power budget. But a lot of devices are on a APU, so this is just something we'll have to deal with."

**How to apply now:** weigh what a GPU step returns against what it costs, in both budgets: CPU time spent rebuilding what has not changed takes power from the GPU on an APU (bzr measured this on the same Strix Halo). Culling and drawing what stands still belong on the GPU; game decisions still do not. Measure with the profile build ([[profiling]]) before and after.
