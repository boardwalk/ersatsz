# Work and frames

Some work takes longer than a frame should wait for. `src/work` has two ways to deal with it, and most slow work uses both.

## On another thread

Work that does not touch anything else runs in a task:

```cpp
work::Task<Mesh> mesh = work::start_task([pieces] { return make_mesh(pieces); });
...
if (mesh.is_ready()) { use(mesh.take()); }
```

The program has one group of threads for this, one fewer than the machine has processors. Destroying a task cancels it. If it is already running, that waits for it to finish, so a task may read anything that outlives it.

## A loop on several threads

Work that is the same for many independent items, in the middle of a tick or a frame, runs as a loop:

```cpp
work::run_for_each(columns.size(), [&](std::size_t index) { take_turns(columns[index]); });
```

The calling thread and the free threads of the same group each take the next index until none is left, and the call returns when all are done. The job must not throw, and must only write to what belongs to its own item. Only one loop runs at a time, and a loop started inside another runs on its own thread.

`work::get_lane()` is the number of the thread within the loop, below `work::kMaxLanes`, and 0 outside one. Memory that is kept for each lane needs no lock: the simulation keeps a script machine and the physics engine's scratch memory that way.

Starting a loop wakes the other threads, which is not free, so the caller decides whether there is enough to share.

## A little in each frame

Work that must be on the main thread, such as giving a mesh to the renderer, is split into items:

```cpp
const work::Kind kUploads("view.uploads");
...
while (!waiting.empty() && work::can_begin(kUploads)) {
    const work::ItemTimer timer(kUploads);
    upload(waiting.front());
    waiting.pop_front();
}
```

All kinds share one allowance of time in each frame. It is the length a frame should have, minus the longest time the main thread needed in the last few frames, minus a margin. It is always between 0.5 and 8 ms. `can_begin` returns false when an item would probably go over it, with two exceptions:

- The first item in a frame can always begin.
- A kind that had to wait for several frames in a row can begin one item.

Only what the player sees may be spread out like this, because it depends on the clock. Changes to the simulation must happen on the same tick on every machine: they can be prepared in a task, and the host then chooses the tick and sends it.

Without a window there is no allowance. Every item can begin, and code waits for its tasks, so that the same frame always looks the same.

## In the log

The tag `work` has a summary every five seconds. At the level `debug` it has the time for each kind. At `info` it has the longest frame, if that was much longer than it should have been, with what it was made of. The number of the frame is the one in the recording, so it can be played again.
