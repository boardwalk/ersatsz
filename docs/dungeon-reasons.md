# Reasons for dungeons

This plan is on hold. Players would know the story after a dungeon or two, so rooms and choices come first, and are measured ([measuring-dungeons.md](measuring-dungeons.md)). The crypt stays as it is, to compare with. The plan is only partly built. The crypt below has its four sections and all its rooms, doors, keys and chests, but the rooms are plain and only have the usual baddies. The three facts are not in the code yet. [dungeons.md](dungeons.md) describes what is built.

Every dungeon has a history of three facts:

1. **Origin:** what it was made as.
2. **Event:** what has happened to it since.
3. **Use:** what it is used as now.

A good history has facts that lead to each other. A fact is only worth having if a player can see it or play it.

## How the facts work together

Each fact does its own part of the work, in this order:

1. **The origin makes the plan.** It says which sections there are, which rooms are in them, and which rooms may be next to each other. It gives every room its first purpose.
2. **The event changes the plan.** It adds ways, closes others, and marks rooms as damaged or emptied.
3. **The use takes over rooms.** It asks for rooms by what they are like, never by name: "a large room near the way in", "dead ends for stores". So a hideout works in a crypt or in a prison, and a new use does not have to know every origin.

If a use does not find the rooms that it needs, it cannot be chosen for that dungeon. A room that no use takes keeps its first purpose.

Each section has one origin. Places of different origins can be joined, but are never blended.

## Sizes

About 10 minutes for perfect play is the middle. Small dungeons can be as short as those without a reason are now, and large ones could take an hour. The large ones should be recognisable from outside, so that players know what they are in for.

## By hand and by rule

The first crypt has a plan made by hand, and only its layout is random. Once it is good to play, rules can make the plan too. What makes it a crypt should stay the same: the order of the sections, the rooms that each must have, and which rooms may be next to each other. The seed can choose the rest: how many galleries and tombs there are, which tombs have what, where the shortcuts are, and which sections are left out of a small one.

## The first one: a crypt, robbed, now a hideout for bandits

The dead were buried here, the important ones deepest. Robbers dug in from the side and emptied the upper tombs, but could not open the sealed door to the lower ones. Bandits found the tunnel and moved in. They did get the sealed door open, met what was behind it, shut it again and piled up a barricade.

So the living are above and the dead are below, and the barricade between them tells players what is coming.

### Sections

| Section | As a crypt | Since then | Now | Rooms |
|---|---|---|---|---|
| Way in | stairs, entrance hall, chapel, caretaker's room | | lookout, camp in the chapel, leader in the caretaker's room | 5 |
| Galleries | long galleries with small tombs along them | tombs emptied, a wall broken through, a floor fallen in | stores and beds in the tombs, barricade at the end | 9 |
| Lower tombs | larger tombs, each closed | untouched | nobody dares to go in | 8 |
| Great tomb | a hall before it, and the tomb | untouched | | 3 |

### Which rooms go where

- The chapel is the largest room of the way in, and the caretaker's room opens off it.
- Galleries are straight. Small tombs open off them, and are always dead ends.
- The robbers' tunnel joins a gallery to the way in. It can only be opened or climbed from the gallery's side, so it is a shortcut back.
- The great tomb is the lowest room and the last one. The hall before it is straight, so players see its door from the far end.

### Doors and keys

- **The sealed door** is between the galleries and the lower tombs. The leader of the bandits has its key.
- **The door of the great tomb** has its key in one of the lower tombs, in a closed coffin.
- A bind point is just behind the sealed door. Whoever dies below comes back there, and does not need the first key again.

### Situations

- **The camp:** several bandits together in one large room. All other fights are with one or two.
- **Closed coffins:** each has coins in it, and opening it wakes its owner. Players choose how many to open. Coffins above are open and empty.
- **The fallen floor:** a gallery that has to be crossed by jumping.

### Time

For someone who plays perfectly. The first line is measured: the time that a bot takes through every passage, jumps included. The others are guesses.

| | Seconds |
|---|---|
| Walking through 25 rooms | 270 |
| 35 fights of 3 seconds | 105 |
| The fight in the great tomb | 60 |
| Total | 435 |

That is about 7 minutes, not 10. The rest should come from rooms that are worth more time, not from more rooms.
