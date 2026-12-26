# Measuring dungeons

`ersatsz-measure` plays the generated dungeons as different kinds of player and measures how their ways differ. It is for comparing: two kinds of dungeon, or the same dungeons before and after a change to their rules or to the movement. It takes a few seconds, is run by hand, and has no score and no pass or fail.

    ersatsz-measure                          100 dungeons of every kind
    ersatsz-measure --kind crypt --seeds 20  20 crypts
    ersatsz-measure --kind crypt --seed 3    one crypt, with the way of each player
    ersatsz-measure --walk                   also follow every way in the real simulation

For each measure it shows the lowest, the typical and the highest value, each with a seed to go and play (`ersatsz --scene made:crypt:3`), and how many dungeons have a value that is not zero. Dungeons that cannot be finished are listed by seed.

## The map

A map has every place where a character can stand, half a metre apart, and every move between them: steps, jumps and falls. It is made from the finished dungeon, so it works for any kind.

- **The movement rules are not copied.** The tool first runs the game's scripts on small test courses, and records how fast a character runs, how high a ledge it walks up, how far it jumps and for how long the button works. So it follows a change to `movement.luau`. A new move, such as a dash, has to be added to the tool.
- **Jumps** go from edge to edge. Each has a time in which a press of the button works. Jumps with less than 0.1 s are left out, because nobody relies on them.
- **Doors** need their key, or open from behind. They count as closed for baddies and for looking.
- **Baddies** only walk and fall, and see 12 m. These numbers are copied from `baddie.luau`. A baddie *meets* a player who comes where it can see them and walk up to them. Its spawner is where it stands.

With `--walk`, a character follows the ways in the simulation, without baddies. A walk that ends early means that the map is wrong, or that the walker slipped: it sometimes does on the rim of a ramp. The last time, 993 of 1,000 walks arrived.

## The players

| Player | Wants |
|---|---|
| Hurried | the least time |
| Careful | the fewest baddies, then the easiest jumps |
| Shooter | the fewest baddies that cannot first be shot from a place where they cannot come |
| Greedy | every chest |
| Fighter | every baddie, always the nearest one next |

They all know the dungeon and make no mistakes, and fights take no time. So the times are the least that is possible, not what people need.

## The measures

- **Apart from the fastest** is the share of a player's time that they spend on another way than the hurried player. A stretch only counts if it takes more than 5 seconds to get back to the other way somewhere along it. If this is zero for everybody, the dungeon offers no choice.
- **Other ways out** go around one of the passages of the fastest way, and are apart from it. One is **worth taking** if nothing else is at least as good at everything: time, baddies met, chests beside it, the hardest jump, and the time that a missed jump costs.
- **Shot safely** counts baddies that can be shot from within their sight, somewhere where they cannot come. Any baddie can be shot from further away than it sees. That is left out.
- **Worst missed jump** is the time that is lost by falling.
- **Spots with no way out** can be reached, but the exit can no longer be reached from them. There should be none.

## Not measured yet

- **Variety:** how much rooms look alike, inside one dungeon and over ten in a row. It should be a floor, not something to have as much of as possible.
- Loops, going back over the same ground, and what can be seen from where.
- **Difficulty.** The tool shows where the baddies and hard jumps are, not how hard they are.
- If a reward is worth its risk, because coins cannot buy anything yet.
