# The simulation

`src/sim` holds all shared game state and the one function that changes it, `Simulation::step`. The same state and inputs give the same next state, bit for bit, on every machine. Nothing here may read the clock, draw, or use random numbers.

The C library's `sin`, `exp`, `pow` and others are not the same on every machine: their last bit depends on the library and on the processor. So C++ code here may not use them, and `script/approved_libraries.cpp` lists every function of Luau that scripts may use. Nothing else exists for them:

- Everything on the list gives the same result everywhere. The trigonometric functions are Jolt's, which work in 32-bit floats, and the rest is plain arithmetic and `sqrt`.
- Scripts must be compiled with `ApprovedLibraries::make_bytecode`. Otherwise Luau's compiler calls its own `math.sin` directly, even if the library has another one or none.
- The operator `^` cannot be removed from the language, so `ersatsz-luaucheck` reports it in the kinds.
- `ersatsz-scriptcheck` prints a checksum of the results, which must be the same on every machine.

Scripts that must do the same everywhere, which are those of kinds and dungeons and the planner, may keep nothing between calls. Only the values of objects are saved, sent and rolled back, and each thread loads the scripts for itself. Each script is compiled only once for all of them (`src/script/compiled_scripts.h`). The engine enforces this (`src/script/kept_state.h`), and stops the game with the line of the script:

- While a file loads, it can fill its tables as it likes. Then every table that it leads to becomes read-only, and so are the globals.
- A function may not set a variable from outside it, such as one of the file or of a function around it. This is found in the source when the script loads. A function that counts something for the one around it has to return the count, or keep it in a table made in the same call.
- There are no buffers, which cannot be made read-only, and no coroutines, `setfenv` or `newproxy`.

The scripts of the interface are each client's own, and may keep what they like.

The camera and the interface are outside the simulation, and run on each client for each frame. Everything else that decides what happens is inside it: the C++ code keeps objects, bodies and turns, and the scripts in `assets/kinds` hold the game's rules. No C++ code reads a control by name.

## Input

- A player's input for a tick is the state of their controls: the name of each one that is not at rest, with a value of up to three parts from -1 to 1 (`sim/input.h`). A held button is 1, and a stick is its push to the right and forward.
- The names are those of the game's actions (`assets/actions.luau`), such as `move`, `jump`, `use` and `slot_1`. The simulation gives them no meaning. The script of the character reads them (`sim:get_control`, `sim:is_held`, `sim:is_pressed`).
- Of the tick before, only the names of the controls that were held are kept, which is all that `sim:is_pressed` needs. The old values must not become part of the state, or every turn of a camera would look like a wrong prediction.
- `camera` says where the player looks: the camera's yaw and pitch, and the turning that was the player's own, in half turns, because a control goes from -1 to 1. The character's script changes them to radians, and uses the yaw to turn the stick's push into a direction on the ground.
- The input has no objects or other arguments. A choice that a player makes in a panel, such as using or dropping a held object, goes to the host as a request (`game::AskCharacter`). The host checks it and passes it to the character, whose script reads it in its next turn.
- If an input arrives late, it is combined with the next one, and a control that was released in between still counts for a tick. If none arrives, the host repeats the last one for half a second.

## Partitions

- The world is divided into columns of sectors. Each column with a character in it has a partition, which steps on its own.
- A partition measures positions as floats from its own origin: the lowest corner of its column, at sea level. So the result does not depend on where in the world it is.
- During a tick, a partition never reads what is changing in another. Characters and objects see each other as they were when the tick began.
- A body that ends a tick over another column moves to that column's partition, which steps it in the next tick.
- When enough is awake, columns take their turns on several threads at once (`work::run_for_each`), and partitions finish their ticks that way too. A column's turns write only to its own list of changes, its own ids and its own bodies. The lists are joined in the order of the columns, so the result is exactly that of one thread. Each thread has its own script machine and its own scratch memory for the physics engine.

## Objects

- An object has an id that is never reused, a kind, an owner, a position, an orientation and named values. The simulation stores values without interpreting them, apart from those named below.
- **The orientation** says how the object is turned, in all three directions (`world::Orientation`, a quaternion). An object's own directions are x forward, y up and z to the right, and without a turn forward is east. Its body and its look are both described in these directions, and the engine turns them together.
  - `object.forward` is the way it points. `sim:set_orientation` turns the object whose turn it is, with or without a body. `sim:make_orientation` makes an orientation from yaw, pitch and roll, and `sim:make_orientation_along` one that points along a vector.
  - `sim:rotate` converts a vector from the object's own directions to the world's, and `sim:rotate_back` the other way.
  - A held object has none. `sim:make` takes one for the new object, and an object in a dungeon's script can have `angles`.
- `travels` counts the times that a body went through a portal or was sent elsewhere. A portal also turns the body.
- `needs_ground` gives a lying object without a body the ground around it in the physics engine, which otherwise is only there near bodies. A projectile needs it. See Hits below.
- `leads_to`, a place, makes a lying object a portal to there. Forward is the way through its doorway, whatever its orientation. `exit_orientation` is that of the other side, and whatever goes through is turned by the difference. Without it, nothing is turned. The engine moves bodies through it and draws it, for any kind of object. `assets/kinds/portal.luau` only says that there is nothing else to draw.
- **A body** is what others bump into and what attacks hit. The kind says what it is. See Bodies below.
- An object either lies in the world, and belongs to the partition there, or is held by another object.
- A player's character is an object of the kind `character`, with an id that the host chose. Scripts can read its values like any other object's. It always has a body. Only the host adds and removes it: a turn that gives or destroys a character is not applied.
- Objects are never lost. One is made with an owner, given to another owner, or destroyed along with everything it holds. Besides scripts, only its time to disappear ends it.
- `decays_at` is the world time when an object that lies in the world disappears, with everything it holds. It is set when someone puts the object down, and removed when someone picks it up, so what players leave behind does not pile up. It is 10 minutes, unless the kind has a `get_decay_time` function, which can also return `math.huge` for an object that stays. An object can set it for itself, as the body of a baddie does. Without the value, which is how the world places things, an object stays while anyone is near, and is made again after nobody was for a while ([saved-world.md](saved-world.md), Forgetting).
- Anything that must not be lost or duplicated has to be an object and be given. Messages may go unread, so nothing may depend on them arriving.

## Bodies

The kind's `get_body` returns the object's body from its values, or nil for none, as `get_look` does for what it looks like (the type `Body` in `assets/types/sim.luau`). It can change at any time, and the new body counts from the next tick.

- **The shape** is a sphere, a capsule or a box, in the object's own directions.
- **The motion** says what moves it:
  - `still` is as solid as a wall, like a door or a chest, and is wherever its object is put.
  - `driven` goes at the velocity that its script sets, whatever is in the way. It carries whoever stands on it, like a lift.
  - `dynamic` is moved by forces, and by what it hits. It has a mass in kilograms.
- Friction, bounce and the pull of gravity are numbers. `locks_rotation` keeps physics from turning it, and `solid = false` lets it go through everything, as when an admin flies.
- **Forces.** `sim:push` gives any body near the object an impulse, which is a force times the time that it lasts. `sim:set_velocity` and `sim:set_angular_velocity` are for the object's own. `sim:make` takes a first velocity.
- **Contacts.** `sim:get_contacts` returns what the body touched since its last turn, how hard, and how fast both were before. The strength is an estimate by the physics engine, which is less exact when several things hit at once.
- `sim:cast` sends a ball or a ray, and returns the first solid thing in its way with its velocity.

How it works (`src/sim/moving_bodies.h`):

- **Every machine needs the same numbers for its bodies,** because the physics engine goes by them. So a body's number is saved in snapshots. A new body gets the lowest free one.
- **A snapshot has everything that the physics engine remembers:** each body's state, whether it sleeps, and how bodies press on each other. So a restored pile settles in exactly the same way (`checks/sim/physics_checks.cpp`). A saved world only has the objects, with their velocities.
- **Bodies in the next column** are copied into a partition for the length of a tick, if they are within 24 m of it. The copies have their real mass, so both sides feel a hit, and what happens to a copy is thrown away. A pile on the line between two columns is a little softer than elsewhere.
- **Long ticks are made in several steps** of the physics engine, of at most a 59th of a second.
- **A body that sleeps** wakes when something beside it changes, moves somewhere else or goes away: a door, another body, or the ground. The physics engine does not do that by itself (`wake_around`).

## Moving

`assets/kinds/shared/movement.luau` moves characters and baddies. Their bodies are ordinary dynamic ones, and the engine knows nothing about walking. So whatever hits them can knock them back, and they push what they run into. The numbers are at the top of the file, and `reload_scripts` changes them while the game runs.

- **The legs are a spring.** On the ground, the capsule hangs 0.55 m above the feet, and a ball that is sent down finds what is there. So steps of one cell and the seams of the ground never touch the body. The spring is solved for the end of the turn, which keeps it stable at every tick rate, and it pushes back on what it stands on, up to a limit. In the air the capsule goes down to the feet, or a short jump would still get onto a ledge. For one who jumps while running up steps, that waits until the feet are clear of the step, or the body would be thrown out of it.
- **Standing up.** A character that comes out of a tilted portal is tilted too (the value `tilted`). Its rotation is free then, and `movement.luau` turns it around its middle until it is upright, at 6 radians a second. It keeps its speed and falls, but can do nothing else. Whoever is dead or flying is put upright at once.
- **It stays on the ground** where that drops away, as at the top of a ramp, even in a sprint. A real body would fly off. The feet look as far down as the steepest ground can drop in a turn, so this does not depend on the tick rate.
- **Grip** is the most that it can change its speed along the ground. The speed is relative to the ground, so a lift or a platform carries it.
- **Hits** take the grip away, and it comes back within 0.8 seconds. Without that, it would cancel a knock at once. Only what the other did counts, so running into something heavy does not do it.
- **Attacks** knock too. A `hurt` message can have a `knock` in kg m/s, which counts like a hit by a body.
- **Pushing** is limited to 600 N, whatever the grip. A crate of 60 kg slides along, and one of 200 kg stops soon after the first bump.
- The feet go through dynamic bodies lighter than 15 kg, because one cannot stand on a small ball.
- Its own gravity is three to four times the real one, so the body's `gravity` is 0 and the script pulls it down.
- The dead are lying bodies that only the physics engine moves.

## Turns

- The script of a kind (`assets/kinds`) gets a turn each tick for every awake object of that kind that lies in the world. Held objects get no turns. Each partition also has a script, `partition`, which runs before its objects' and handles the host's messages.
- In a turn, a script can read any object in its own column or the eight around it. It sees its own object's values and motion as they are now, and all else as it was when the tick began, whatever the order of the turns.
- A script sets values only on its own object. To change something about another object, it sends a message, and that object's script decides what to do in its next turn. It can also give and destroy other objects, and make new ones, within the same area.
- The changes that a turn asks for are applied when the tick ends, either all of them or none. None are applied if an object it changes is gone, or was changed by an earlier turn in the same tick. The script is not told, and sees the result in its next turn.
- Bodies move after all turns, so every turn sees them where they were when the tick began. A script asks for a velocity or a push, and sees the result in its next turn.
- One object uses another with `sim:use`. The used object gets a turn of its own for its `use` function, right then. The object decides what happens, which may be nothing, as when nobody has the key of a door. Its changes are applied before those of all other turns, so that using something does not fail because the object also changed itself. That turn has no body, so it cannot move or test what is in the way: the body may be in a column whose turns another thread is taking. Objects made in it get their ids from the user's column.
- A character uses the object that lights up, which `character.luau` chooses each tick by a score. Straight ahead, it is the distance as a share of the object's reach, and to the side up to twice as much. The lowest wins. Objects behind the character do not count, unless they are at its feet. The reach comes from the kind's `get_use_reach`, which returns nil when it is no use to use the object, as for an empty body.
- `assets/kinds/character.luau` is the script of a player's character. It moves, finds the object in front that `use` would use, puts held objects down, and decides what each skill slot does.
- Harm goes by message. An attack sends `hurt`, with an amount of `damage`, to what it touches, and each kind decides in its next turn what that does to it.
- A body can go anywhere in the world with `sim:travel`, when the tick ends. It takes the same way as a character in a portal, so clients follow it there. `sim:set_position` is for places close by.
- A player's choices in a panel, such as dropping an object, are requests. The kind declares each one in `requests`, with the types of its values, and reads them with `sim:get_requests`. They come from other machines, which may send anything, so the host ignores all others and logs it once for each client. The script still has to check that a request makes sense, for example that the character holds the object.
- An error in a script stops the program in every build, on the host and on clients, and the log says where it was. Scripts are part of the game, so an error is a bug, and the game cannot go on without what the script should have done. Numbers that are not finite and kinds that do not exist are errors too, where a script passes them to `sim`. Asking about an object that is gone is not an error: its fields are nil. If what a function returned is wrong, the message names the script, the function and the field (`src/script/reader.h`). A script that runs for ten seconds without ending stops it too, and the log says at which line it was (`src/script/watchdog.h`).
- The host reads the scripts of kinds, dungeons and the planner from files once, all together (`script::read_scripts`), when it makes its world. Everything that runs that world is given this set, and nothing reads a script from a file by itself, so all of them run the same version. `game::WorldInfo`, the first message to a client, has them all except the planner, so a client runs the host's scripts and not its own files. Recordings have them too, because they keep the messages.
- **New scripts can replace them while the world runs** (`src/game/host_scripts.cpp`, and [running.md](running.md) for how to do it). The host numbers each set it reads. It loads the new one and sends it to all clients at once (`ScriptsComing`), and a second later the change `ScriptsSwitched` makes everyone use it from the same tick. A client that does not have the scripts by then waits with that tick and those after it. Objects keep their values, so a script has to cope with the values that an older one left. The planner is replaced at the same time and begins its turns again. The scripts that make ground are replaced too, and every place is made again with them ([world.md](world.md)).
- `script::Machine` runs all of them, with the same functions. An error in one ends the program, on every machine that runs it. Only the host runs the planner.
- Kinds share scripts in `assets/kinds/shared`, with `require("@game/kinds/shared/NAME")`. A path always starts from `@game`, which stands for `assets`, so it means the same file in every script. `.luaurc` says the same to the type checker and to editors.

## Hits

Whatever hurts goes through a shape in the physics engine, so that what hits is what the debug view shows.

- **Hit shapes.** `sim:find_hits` returns the objects whose bodies a capsule touches. The script gives the capsule as a line between two offsets from its own feet, and a radius. It is tested in the physics engine, but pushes nothing and is not kept. The others are where they were when the tick began, so the order of the turns does not matter. A script can make several tests in a turn.
- **Melee attacks.** `assets/kinds/shared/melee_attack.luau` tests a hit shape at places in front of the attacker, for characters and baddies. The places are fixed, about 60 for each second in which the attack can hit, and each turn tests those that have come due. So they are the same at every tick rate: a character's swing has eight. Each test first measures how far the way is clear, and the shape ends there, so walls and doors stop it. A door has no health, so it is not hurt. On a slope it follows the ground. It remembers in `melee_attack_hurt` what it has hurt, so one attack hurts each object once.
- **Paths.** `sim:find_path_hit` finds the first thing that a ball hits on its way: ground, a wall, a portal or a body. It needs no body, so whatever flies can use it. The ball can have another size for bodies that can move than for the rest. It tests the whole way of a tick, so nothing is too thin or too fast to be hit. Characters are where they were when the tick began.
- **Ranged attacks.** `shared/ranged_attack.luau` makes a `projectile` object in the direction of the camera, a little higher. Its numbers come from a style, like those of a melee attack, so another attack of the same sort can have its own speed or range. The projectile moves itself, one path a turn, and is gone when it hits someone or its range ends. In the ground or a wall it stays for 3 seconds, so that the player sees where it went. It only hurts what it hits first. For bodies it is as wide as the hit shape of a melee attack, and for walls thinner, so that it does not catch on one beside the attacker. It points along its way, and the debug view `collisions` shows its path in both sizes. Portals stop it, because only bodies go through them.
- A script may still measure distances for other things, such as how far a baddie sees.

## Time

Scripts choose between two kinds of time. The question is whether something should go on without anyone there.

| | Goes on | For |
|---|---|---|
| **Awake time** | while the object gets turns | an enchantment, a cooldown, a lever that holds a door open |
| **World time** | always, also while the world is closed | respawning, crops, a shop's stock, day and night |

- **Scripts never count turns or ticks,** so that they do not depend on how often they run. Times in scripts are in seconds. A script stores the world time when something began or is due, and compares it with `sim:get_seconds_since`. That rounds away the error of subtracting two world times, which would otherwise cost a turn now and then.
- Something happens in the first turn after its time has come, not in an exact one. Whatever moves or grows goes on by `sim.turn_seconds`, the time that the turn covers.
- **Awake time** is for what has to pause while nobody is near. Nothing needs it yet. The script stores the seconds left, and takes off `sim.turn_seconds` in each turn. A character's stops when its player leaves, and that of other objects when nobody is near. Held objects get no turns, so whoever holds them has to count.
- **World time** is `sim:get_world_time()`, in seconds. Store the time when something is due, not how long is left, because a sleeping object cannot count. It is counted from the tick and the time of the last change of the tick rate (`src/sim/world_clock.h`), so every machine agrees on it.
- The host saves it with the date (`world/time`, `src/game/world_time.h`), and adds the time that has passed when it opens the world again. After a crash, that covers the time since the last save. Without a saved world, the time starts at zero.

### Tick rate

Each world has its own tick rate, which is saved with it. A new world runs at 60 ticks a second. Any whole number from 15 to 120 works (`src/timing/tick_rate.h`).

- `game::Host::set_tick_rate` changes it while the world runs. The host sends the change `ClockSet` between two ticks, like its other changes, so every machine changes at the same tick. A client that joins gets it before its first tick. An admin does it with the command `set_tick_rate` ([commands.md](commands.md)).
- While the world is closed, set it with `ersatsz-store put FOLDER world/tick_rate 30`.
- The simulation is the only one that keeps the rate. Everything else asks it each tick, such as the server's loop, the connections and the client's clock. A wait that was already counted in ticks, such as one for a lost packet, gets longer or shorter once.
- More ticks make movement and hits finer and cost more processor time. Everything takes the same time and goes as far at every rate, except for rounding to whole ticks. The results are not exactly the same.
- Code that means a time keeps it in seconds, and changes it to ticks with `TickRate::convert_to_ticks`. Only what is about the ticks themselves is counted in ticks, such as how many are spare or sent again.
- Nothing passes through walls in a long tick, because everything that moves is swept along its way: characters by the physics engine, and what flies by `sim:find_path_hit`. A script that moves something with `sim:set_position` alone has to do that too.
- A script that adds up a speed that changes should use the average over the turn, as `movement.luau` does. Otherwise a jump is higher or lower at another rate.
- Something that is tested along a way, such as a swing, should be tested at fixed places, with several in a long turn. See Melee attacks.

## Health, baddies and locks

The numbers are at the top of each script in `assets/kinds`.

- **Health** is the values `health` and `max_health` (`shared/health.luau`). A character has 50, and heals after 5 seconds without harm. The interface shows it in a label over the object ([interface.md](interface.md)).
- **Death.** A character without health falls down and lies there, for 4 seconds in all. It does nothing then, and baddies leave it alone. Others can walk over it, as over a dead baddie, and dead bodies pile up. After that it goes to its `bind_position` with full health and everything that it holds. That is where it first stood, until it uses a `bind_point`. There is one beside the entrance of each crypt, which the dungeon's script puts there (`assets/dungeon/outside.luau`).
- **A character's attacks** are a melee attack (`slot_1`) and a ranged attack (`slot_2`), each for 10 points. A melee attack takes 0.3 seconds. A projectile leaves after 0.15 seconds and goes up to 50 m, and the next one can start after 0.8. A melee attack cannot start until the projectile has left. A press up to 0.15 seconds before an attack ends starts the next one.
- **A baddie** goes after the nearest character and strikes about once a second for 5 points. It stands still while it winds up, so one can step aside. Three hits kill it, and it flinches at each, but not while it strikes. Its body then turns grey and lies there for 3 minutes of world time (`decays_at`), but does nothing. Others walk over it without a jump, because the capsule that they collide with lies mostly below the ground (`shared/health.luau`). A baddie carries 1 coin, and the first character to use its body gets it. It notices a character that it can see within 12 m: walls, floors and closed doors are in the way. A hit also draws its attention to the attacker, from any distance. It then sees that character up to 30 m away. When it loses sight, it goes to where it last saw them, and after 8 seconds it walks back home. It leaves alone whoever is more than 60 m from its home. It does not walk off an edge with a drop of more than 5 m.
- **Coins** are an object with an `amount`. A character has them in one pile: more coins join it (`shared/coins.luau`).
- **A chest** has 20 coins for the first character to use it, which go straight to their pile. It is full again 10 minutes later, in world time. An empty one has no lid.
- **A lock** makes a door, and has no look either (`lock.luau`). The door has the colour of its key, and uses it up. From its far side a door opens without one, so nobody is shut in when it comes back. A barred door has no key, and only opens from its far side.
- **A key place** makes a key for a door (`key_place.luau`). The key lies there, or a baddie that stands there carries it. That baddie is like any other, but has the key over its head, and whoever uses its body gets the key. A key names its door by id, so it opens that door and not the one that replaces it.
- **Keys and doors come back** in world time: a key 1 minute after someone takes it, while its lock is closed, with a new baddie if one carries it, and the door 10 minutes after it was opened, with a new key. A door waits while someone stands in the doorway. Players keep the keys they have, but the keys of a door that was opened are worth nothing.
- **Makers** are locks, key places and spawners. Each makes something, and makes it again some time after it is gone. `made.is_next_due` in `assets/kinds/shared/made.luau` does the waiting for all of them. The wait starts and ends only while a character is within 100 m, because further away the last one could be asleep. It looks at the time first and searches only when that is over, so a waiting object costs almost nothing. A script that only needs to look around now and then asks `timing.is_time_for` (`shared/timing.luau`).
- **A spawner** makes a baddie once a character is within 100 m, and another 5 minutes of world time after that one dies. It has no look, so only its marker shows it. Generated dungeons have them (see [dungeons.md](dungeons.md)), A bot only walks, so the engine sets `for_bot` on every object of its level. Then a spawner makes nothing, and a key place lets its key lie there.
- **A boulder trap** stands on some of the ramps between rooms. When someone is on the lower part of the ramp, it drops a `boulder` at the top, which rolls down: towards whoever comes up, or after whoever goes down. It is ready again a minute later. The boulder is an ordinary dynamic body of 200 kg, so the physics engine does all of the rolling and most of the knocking over. It takes 10 points from each one that it runs into at 2.5 m/s or more, and is gone after 12 seconds. All of it is in `assets/kinds/boulder_trap.luau` and `boulder.luau`.

## Looks

The `get_look` function of a kind says what its objects look like, as a list of parts: boxes with a size, a place and a colour, and at most one model with bones, which needs an object with a body (see [render.md](render.md), Bodies). Kinds that look alike share `assets/kinds/shared/looks.luau`.

- It is one of the `get_` functions of a kind, like `get_use_reach` and `get_decay_time`. They get the object's values, and cannot change them. Whoever asks notes which values the function read, and only calls it again when one of those has changed (`src/sim/answers.h`). So the result may depend on nothing else.
- The answers are kept in `sim::Kinds`, with the kinds that gave them, so new scripts start without any. Drawing asks the same `Kinds` as the simulation (`src/client/looks.cpp`), but only through these functions, which cannot change an object. The simulation and servers never call `get_look`.
- It says what to show, not how each frame looks. The client moves objects smoothly between ticks itself.
- `get_animations` says what the model of a look plays: a list, in which each animation covers the ones before it. An animation is a clip, or a list of clips for walking and running. A clip can be for only a part of the body, and can keep time with a value of the object, such as the start of an attack. It gets the object's values, the motion of its body (its speed, whether it is on the ground, and for how long it has not been) and the world time. Its answer is remembered in the same way, so nothing is called for an object at rest, or one that runs at the same speed. `assets/kinds/shared/animations.luau` has the rules for moving, attacking and dying.
- Held objects are not drawn. An object without a look only has a marker.

## Markers

The setting `debug.markers` draws crosses on the ground at places that nothing else shows: purple where a portal leads, and red at any object without a look, such as a spawner (`src/client/markers.cpp`). They do not collide. It is off by default, and separate from the debug view, so that a developer can leave it on while playing.

## Seeing what collides

The debug view `collisions` shows the outlines of everything that collides. Choose it with the setting `debug.debug_view`, which `--replay` uses too. The outlines come from the physics engine itself (`Simulation::get_collisions`), so nothing has to be set up for a new kind of object, and the view cannot differ from what the simulation uses. While it is on, movement is not blended between ticks: the picture shows the last tick.

To look closely, set `debug.game_speed` below 1: 0.1 runs the game at a tenth of the speed, and 0 pauses it. Ticks come less often but stay the same, so the same tests are made with the same results. Turning and zooming the camera and the interface keep their speed. It does nothing in a game that others can join, or on a server.

| Colour | |
|---|---|
| Blue | the ground and pieces |
| Orange | bodies that stand still, such as doors |
| Yellow | bodies that can move |
| Cyan | for a second: hit shapes, such as those of a melee attack, at every place that was tested |
| Red | where a character touches something, with a line in the direction it is pushed |
| Pink | a test by a script, such as looking for the ground, up to what it hit |
| Purple | a test that hit nothing |
| White | for a second: something that disappeared, and what was near it, as they were in the tick before |

- Everything but the ground is visible through walls.
- Characters that nothing collides with are missing.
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
