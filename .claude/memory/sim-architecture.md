---
name: sim-architecture
description: "The simulation architecture agreed in outline on 2026-12-11: partitions as deterministic state machines that interact only by next-tick messages, with inputs as the journal. Nothing of it is built yet."
metadata:
  type: project
---

The user and I worked this out in discussion on 2026-12-11. I proposed most of it; the user replied "pretty much everything you describe is what I'm thinking" and, after the follow-up on border latency, "this sounds good". No point was confirmed one by one, and none of it is implemented: `src/sim` is a placeholder. Treat it as the agreed starting design, and re-confirm a point with the user before building heavily on it.

**The design**
- The world is split into partitions. Each is a deterministic state machine: its state, plus this tick's inputs and inbox, produces the next state and an outbox.
- A partition never reads or writes another partition's memory. Anything crossing a border (an entity moving over, a hit on something next door, what a neighbour can perceive) is a message delivered on the next tick. That rule is what makes partitions independent within a tick, so they can step on separate threads with identical results, provided inboxes are merged in a fixed order.
- Messages can be addressed to any partition, not only neighbours, so a distant or wide effect still arrives one tick later. Only effects that really propagate hop by hop travel one partition per tick.
- Moving entities lose no time at a border: the old partition steps them on one tick and the new one on the next.
- To make borders indistinguishable from anywhere else, the same rule applies inside a partition: entities read last tick's state, and effects on other entities land on the next tick. The known hard case is solid bodies blocking each other, which needs a separation pass.
- Each partition keeps read-only copies of neighbours' entities in a band along its borders. The band must be at least as wide as the longest direct reach in the game (perception range, non-projectile attack range), which sets a minimum partition size.
- Rollback is per partition and by snapshot: a partition is small enough to copy whole. The journal is the log of inputs and messages, not an undo log of state changes; a per-partition journal could be added behind save/restore later if one partition grows too big to copy.
- Clients simulate only the partitions near them. The server forwards messages arriving from outside that set, and sends a partition's state when it comes into view (so the scheme is not purely shared inputs at scale).
- The server decides which tick each input lands on; clients run slightly ahead so inputs arrive in time, and a late input is applied at the server's current tick. The server then never rolls back and its state is always final. This was my recommendation; the user had earlier thought the server might need to roll back too, and did not single this point out when agreeing.
- A client that must rewind can rewind its whole small neighbourhood together, which avoids cascade bookkeeping.
- Client-only state (GUI layout, camera, menus) is its own state machine with its own input log that never goes on the wire. Recording both logs gives the whole-session replay the user wants for testing.
- One partition snapshot serves as rollback point, save to disk, what the server sends when a region comes into view, and how an idle region is put to sleep. A save game is a snapshot plus the inputs since. Durable saves need a versioned format; raw copies are only safe between identical builds.

**Inside a partition (my recommendation, not specifically confirmed):** plain data in one place, fixed-capacity arrays, handles (index plus generation) instead of pointers, one step function as the only writer, fixed iteration order. No ECS library; one would be worth it only with many freely combined entity types.

**The budget the user accepted:** a client re-runs its own neighbourhood several ticks inside one frame. The user's view is that this is manageable because the simulation will be fairly simple and ticks do not render. It limits crowd density near a player, not world size.

**Scale and stance, stated by the user on 2026-12-11:** roughly "a few dozen players in the area". After I listed reasons the design might not work (rollbacks from border messages, per-frame rollback cost, physics across borders), the user said not to worry: go "whole hog for a fully synchronized simulation", and where that does not work "find ways to fake it and make it close enough". Tricks they named: keep interaction at partition edges small, by game rules if necessary, and coalesce rollbacks on the client. They expect Jolt to be used mostly for collision detection with few or no dynamic bodies. So: do not re-raise feasibility doubts as blockers; note a concrete cost when it bears on a decision and carry on.

**Still open:** the numeric model. The skeleton uses floats with contraction off, and CI showed x86 and ARM agree on a trivial case, but floats versus fixed point has not been decided. Partition shape and size are also undecided.

See [[engine-direction]] for the decisions around this and [[design-direction]] for the game it serves.
