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
- **Doors** need their keys, or open from behind. They count as closed for baddies and for looking.
- **Pits** have no place to stand, so no way leads through one. A jump over one only counts if a press works for 0.2 s, because a mistake is deadly.
- **Baddies** only walk, and fall up to 5 m. They see 12 m. These numbers are copied from `baddie.luau`. A baddie *meets* a player who comes where it can see them and walk up to them. Its spawner is where it stands.

With `--walk`, a character follows the ways in the simulation, without baddies. A walk that ends early means that the map is wrong, or that the walker slipped: it sometimes does on the rim of a ramp, and it takes long jumps without a run-up. The last time, 993 of 1,000 walks arrived in the older kinds, and 77 of 100 in `chasm`.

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

- **Apart from the fastest** is the share of a player's time that they spend on another way than the hurried player. A stretch only counts if it lasts more than 5 seconds, and is more than 2 seconds away from the other way somewhere. If this is zero for everybody, the dungeon offers no choice.
- **Other ways out** are found by blocking the fastest way at one place after another. They have to be apart from it and from each other. One is **worth taking** if nothing else is at least as good at everything: time, baddies met, chests beside it, the hardest jump, jumps over a pit, and the time that a missed jump costs.
- **Jumps over a pit** counts those of the hurried player, and **cannot be done without one** the dungeons where every way has one.
- **Of other storeys, seen from a spot** is how much of what lies on other storeys can be seen, on average.
- **Way before the last room is seen** is the share of the hurried player's time that passes before the room with the exit, or its door, comes into view.
- **Shot safely** counts baddies that can be shot from within their sight, somewhere where they cannot come. Any baddie can be shot from further away than it sees. That is left out.
- **Worst missed jump** is the time that is lost by falling.
- **Rooms that it skips** are those that the hurried player never enters, and **with nothing to take** the share of them without a key or a chest. **Time** and **baddies for one of them** are what it costs to fetch a chest that they leave behind. Together they say how strongly the goal pulls, and what there is beside it.
- **Tasks to get out** lists what nobody gets out without, in order, and how many dungeons have the same list. "2 keys, door" means that the keys can be fetched in any order. A "baddie's key" is carried by one.
- **Spots with no way out** can be reached, but the exit can no longer be reached from them. There should be none.

## How rooms look

A look is made of views from all over a room, 2 m apart. Each view is how far one can see in 80 directions. To compare two rooms, the tool takes each view of the one, finds the most similar view of the other, however that is turned or mirrored, and takes the average difference. A difference of 1 means that distances differ by a factor of 2.

Rooms look alike below 0.15. On the present rooms, two of the same design differ by up to 0.15, mostly less than 0.06, and two of different designs almost always by more. The exception is right: the last room `dais` is a plain room with a small step. So only near copies count as alike, and a small change is enough for a room to look new.

- **Rooms that look new** are unlike every room before them, in the order that the fighter enters them.
- **Rooms like one of the last three** are the repeats that anyone notices.
- **Over ten dungeons in a row** is the share of rooms that still look new to someone who has played the ones before. It is an average over the seeds, ten at a time.
- **Time spent in passages** is separate, because passages all look much the same.

This is a floor, not something to have as much of as possible. It says nothing about what there is to do in a room, and it does not see colours, baddies or objects that are not solid.

## Pictures

    ersatsz-measure --page now.html
    ersatsz-measure --page after.html --before now.html

The first writes a web page that holds everything it shows. The second compares the dungeons with those in an older page, so make a page before a change to the generator and one after it.

- **Seen from above** has the first 20 seeds of a kind, with all their floors on top of each other. Enlarge one to see each floor, and its own measures.
- **Paths** colours each spot by how many of the five players come by. One dark line means that there is nothing to choose, and grey rooms are ones that nobody needs. One player can be shown alone.
- **Newness** colours each spot by how different its view is from all that was seen before it, inside the dungeon or also in the dungeons with lower seeds. Grey is a copy. This is for single views, so a corner can be new in a room that is not.
- **Measures** has the spread of each one. A comparison only uses the seeds that can be finished both before and after, because losing the hard ones would look like an improvement. It also counts how many seeds went up and down.

Not drawn yet: where baddies can reach the player, where they can be shot safely, and how open each spot is.

## Not measured yet

- Loops, going back over the same ground, and what can be seen from where.
- **Difficulty.** The tool shows where the baddies and hard jumps are, not how hard they are.
- If a reward is worth its risk, because coins cannot buy anything yet.
