# The simulation

`src/sim` holds all shared game state and the one function that changes it, `Simulation::step`. The same state and inputs give the same next state, bit for bit, on every machine. Nothing here may read the clock, draw, or use random numbers.

The C library's `sin`, `exp`, `pow` and others are not the same on every machine: their last bit depends on the library and on the processor. So C++ code here may not use them, and `sim/script_math.cpp` has a list of what scripts may use of `math` and `vector`:

- Everything on the list gives the same result everywhere. The trigonometric functions are Jolt's, which work in 32-bit floats, and the rest is plain arithmetic and `sqrt`.
- Scripts must be compiled with `ScriptMath::make_bytecode`. Otherwise Luau's compiler calls its own `math.sin` directly, even if the library has another one or none.
- The operator `^` cannot be removed from the language, so `ersatsz-luaucheck` reports it in the kinds.
- `ersatsz-scriptcheck` prints a checksum of the results, which must be the same on every machine.

The camera and the interface are outside the simulation, and run on each client for each frame. Everything else that decides what happens is inside it: the C++ code keeps objects, bodies and turns, and the scripts in `assets/kinds` hold the game's rules. No C++ code reads a control by name.

## Input

- A player's input for a tick is the state of their controls: the name of each one that is not at rest, with a value of up to three parts from -1 to 1 (`sim/input.h`). A held button is 1, and a stick is its push to the right and forward.
- The names are those of the client's bound actions, such as `move`, `jump`, `use` and `slot_1`. The simulation gives them no meaning. The script of the character reads them (`sim:get_control`, `sim:is_held`, `sim:is_pressed`).
- Of the tick before, only the names of the controls that were held are kept, which is all that `sim:is_pressed` needs. The old values must not become part of the state, or every turn of a camera would look like a wrong prediction.
- `camera` says where the player looks: the camera's yaw and pitch, and the turning that was the player's own, in half turns. The character's script uses it to turn the stick's push into a direction on the ground.
- The input has no objects or other arguments. A choice that a player makes in a panel, such as using or dropping a held object, goes to the host as a request (`game::AskCharacter`). The host checks it and passes it to the character, whose script reads it in its next turn.
- If an input arrives late, it is combined with the next one, and a control that was released in between still counts for a tick. If none arrives, the host repeats the last one for half a second.

## Partitions

- The world is divided into columns of sectors. Each column with a character in it has a partition, which steps on its own.
- A partition measures positions as floats from its own origin: the lowest corner of its column, at sea level. So the result does not depend on where in the world it is.
- During a tick, a partition never reads what is changing in another. Characters and objects see each other as they were when the tick began.
- A character that ends a tick over another column moves to that column's partition, which steps it in the next tick.

## Objects

- An object has an id that is never reused, a kind, an owner, a position and named values. The simulation stores values without interpreting them, apart from those named below.
- `box` makes an object solid, and `walks` gives it a body like a character's. `facing` is the way a body faces, which a portal turns, and `portals_used` counts the portals it went through. Nothing collides with a character whose `flying` is true.
- `hit_from`, `hit_to` and `hit_radius` give an object with a body a hit shape: a capsule around the line between two offsets from its feet. It pushes nothing. See Hits below.
- An object either lies in the world, and belongs to the partition there, or is held by another object.
- A player's character is an object of the kind `character`, with an id that the host chose. Scripts can read its values like any other object's. It always has a body, which a player's input moves. Only the host adds and removes it: a turn that gives or destroys a character is not applied.
- Objects are never lost. One is made with an owner, given to another owner, or destroyed along with everything it holds. Nothing else ends it.
- Anything that must not be lost or duplicated has to be an object and be given. Messages may go unread, so nothing may depend on them arriving.

## Turns

- The script of a kind (`assets/kinds`) gets a turn each tick for every awake object of that kind that lies in the world. Held objects get no turns. Each partition also has a script, `partition`, which runs before its objects' and handles the host's messages.
- In a turn, a script can read any object in its own column or the eight around it. It sees its own object's values and motion as they are now, and all else as it was when the tick began, whatever the order of the turns.
- A script sets values only on its own object. To change something about another object, it sends a message, and that object's script decides what to do in its next turn. It can also give and destroy other objects, and make new ones, within the same area.
- The changes that a turn asks for are applied when the tick ends, either all of them or none. None are applied if an object it changes is gone, or was changed by an earlier turn in the same tick. The script is not told, and sees the result in its next turn.
- A script moves the body of its own object at once, so the move stays even if the turn's changes are not applied. Others see it from the next tick, and bodies collide with where others were when the tick began. `assets/kinds/shared/movement.luau` has walking, jumping and flying, for characters and for objects that walk. An object whose kind has no script does not move.
- One object uses another with `sim:use`. The used object gets a turn of its own for its `used` function, right then.
- `assets/kinds/character.luau` is the script of a player's character. It moves, finds the object in front that `use` would use, puts held objects down, and decides what each skill slot does.
- Harm goes by message. The swing sends `hurt` to what it touches, and each kind decides in its next turn what that does to it.
- A player's choices in a panel, such as dropping an object, are requests. The kind declares each one in `requests`, with the types of its values, and reads them with `sim:get_requests`. They come from other machines, which may send anything, so the host ignores all others and logs it once for each client. The script still has to check that a request makes sense, for example that the character holds the object.
- An error in a script stops the program in every build, on the host and on clients, and the log says where it was. Scripts are part of the game, so an error is a bug, and the game cannot go on without what the script should have done. Asking about an object that is gone is not an error: its fields are nil.
- Kinds share scripts in `assets/kinds/shared`, with `require("./shared/NAME")`.

## Hits

Whatever hurts goes through a shape in the physics engine, so that what hits is what the debug view shows.

- **Hit shapes.** A script sets the three `hit_` values on its own object. At the end of each tick, the physics engine's shape is made again from them, at the object's new position, so a snapshot needs nothing more. In its next turn the script calls `sim:find_hits`, which returns the characters and walking objects that the shape touches. They are all where they were when the tick began, so the order of the turns does not matter. Without the values there is no shape.
- **The swing** is a hit shape that `character.luau` sweeps across the front, one step a tick. Each step first measures how far the way is clear, and the blade ends there, so walls and doors stop it. On a slope it follows the ground. It remembers in `swing_hurt` what it has hurt, so one swing hurts each object once.
- **Landing.** `sim:get_touches` returns what the body touched in its last move, with the direction of each touch. A character sends `landed_on` to whatever is below it, and a baddie is destroyed by that.
- A script may still measure distances for other things, such as how far a baddie sees.

## Seeing what collides

The debug view `collisions` shows the outlines of everything that collides. Choose it with the setting `screen.debug_view`, which `--replay` uses too. The outlines come from the physics engine itself (`Simulation::get_collisions`), so nothing has to be set up for a new kind of object, and the view cannot differ from what the simulation uses. While it is on, movement is not blended between ticks: the picture shows the last tick.

| Colour | |
|---|---|
| Blue | the ground and pieces |
| Orange | solid objects, such as doors |
| Yellow | characters and walking objects |
| Cyan | for a second: hit shapes, such as the swing, at every place they were |
| Red | where a character touches something, with a line in the direction it is pushed |
| Pink | a test by a script, such as looking for the ground, up to what it hit |
| Purple | a test that hit nothing |
| White | for a second: something that disappeared, and what was near it, as they were in the tick before |

- Everything but the ground is visible through walls.
- Flying characters are missing, because nothing collides with them.
- The physics engine keeps characters 2 cm away from what they touch, so they float by that much.
- Tests stay for a second, but one that is repeated in every tick, such as for the ground, only shows the last. Only the ones made in a tick are shown, not the camera's. All tests go through `sim::Queries`, which remembers them, and lint fails if other code asks the physics engine directly.
- Distances that a script computes by itself are not shapes, so they are not shown, such as how far a baddie sees.

## Columns

- A column is awake while a player's character is in it or next to it, and for one tick when the host sends its partition a message.
- The objects of all other columns are not in the simulation. They are in a `ColumnStorage`, which is given a column's objects when it is unloaded and returns them when it wakes.
- Awake columns form groups of neighbours. Within a tick, one group cannot affect another, so a client can simulate only the groups that its players are in and still match the host. Messages and portals can cross between groups, but take effect in the next tick.
- When a character leaves the game, it leaves the simulation with the objects it holds. Whoever removed it keeps them. A column's stored contents never include a character.

## Ids

`IdAllocator` gives each partition its own range of ids, between ticks and in a fixed order. So a partition can make objects without asking anyone, and every machine gives them the same ids. A client does not allocate ids. It is sent the ranges that the host allocates.
