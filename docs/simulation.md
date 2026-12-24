# The simulation

`src/sim` holds all shared game state and the one function that changes it, `Simulation::step`. The same state and inputs give the same next state, bit for bit, on every machine. Nothing here may read the clock, draw, or use random numbers.

## Partitions

- The world is divided into columns of sectors. Each column with a character in it has a partition, which steps on its own.
- A partition measures positions as floats from its own origin: the lowest corner of its column, at sea level. So the result does not depend on where in the world it is.
- During a tick, a partition never reads what is changing in another. Characters and objects see each other as they were when the tick began.
- A character that ends a tick over another column moves to that column's partition, which steps it in the next tick.

## Objects

- An object has an id that is never reused, a kind, an owner, a position and named values. The simulation stores values without interpreting them, apart from `box` and `walks`.
- An object either lies in the world, and belongs to the partition there, or is held by another object.
- A player's character is an object of the kind `character`, with an id that the host chose. Scripts can read and set its values like any other object's. It always has a body, which a player's input moves. Only the host adds and removes it: a turn that gives or destroys a character is not applied.
- Objects are never lost. One is made with an owner, given to another owner, or destroyed along with everything it holds. Nothing else ends it.
- Anything that must not be lost or duplicated has to be an object and be given. Messages may go unread, so nothing may depend on them arriving.

## Turns

- The script of a kind (`assets/kinds`) gets a turn each tick for every awake object of that kind that lies in the world. Held objects get no turns. Each partition also has a script, `partition`, which runs before its objects' and handles the host's messages.
- In a turn, a script can read any object in its own column or the eight around it, as it was when the tick began. It can ask for changes within the same area.
- The changes that a turn asks for are applied when the tick ends, either all of them or none. None are applied if an object it changes is gone, or was changed by an earlier turn in the same tick. The script is not told, and sees the result in its next turn.
- When a player uses an object, that object gets an extra turn, before all the others.

## Columns

- A column is awake while a player's character is in it or next to it, and for one tick when the host sends its partition a message.
- The objects of all other columns are not in the simulation. They are in a `ColumnStorage`, which is given a column's objects when it is unloaded and returns them when it wakes.
- Awake columns form groups of neighbours. Within a tick, one group cannot affect another, so a client can simulate only the groups that its players are in and still match the host. Messages and portals can cross between groups, but take effect in the next tick.
- When a character leaves the game, it leaves the simulation with the objects it holds. Whoever removed it keeps them. A column's stored contents never include a character.

## Ids

`IdAllocator` gives each partition its own range of ids, between ticks and in a fixed order. So a partition can make objects without asking anyone, and every machine gives them the same ids. A client does not allocate ids. It is sent the ranges that the host allocates.
