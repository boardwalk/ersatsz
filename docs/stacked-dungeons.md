# Stacked dungeons

A kind of dungeon that was built, played and taken out again on 2026-12-25, until it is clearer what makes a dungeon good. Commit `33ab073` is the last one that has it. `git show 33ab073:docs/stacked-dungeons.md` is the full plan, with how the generator worked.

## The idea

The present dungeons are boxes with long passages between them. They do go up and down, but nobody notices, because no room can be seen from another one.

A stacked dungeon is built around a **chasm**: one large space, several floors high, with an endless pit at the bottom. The rooms lie around it and on top of each other, and open into it. The way through crosses the chasm several times, on different floors.

## What was there

- `assets/dungeon/stacked.luau`: one dungeon made by hand, with eight rooms on four storeys.
- `assets/dungeon/chasm*.luau`: a generator for small ones. It started with the shape of the chasm, then added walkways, and a room wherever one ended.
- `assets/kinds/pit.luau`: the pit, deadly to everything that falls in.
- `assets/dungeon/goals.luau` and `assets/kinds/shared/door_locks.luau`: doors that need up to three keys, in any order.
- In `tools/measure`: pits, and jumps over them.

## What was decided

- In fewer than 40% of dungeons, the main way may need a jump over the pit.
- Whoever falls in dies, and a character goes back to its bind place.
- Baddies do not walk off an edge by themselves, but could be pushed.
- This kind goes beside the others and does not replace them. In the end, different kinds should be joined in one dungeon.

## What playing it showed

- It feels much more like a space than a set of connected rooms, and the camera copes with walkways overhead.
- All chasms feel like the same kind of place, whatever their shape.
- With one key, everybody goes straight for it, then for the door, and leaves.
- Several keys do not change that. They mean more fights and more running around, but nothing to decide.
