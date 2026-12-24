# Issues

Known problems: things that are wrong, slow, missing or risky, and that someone would want fixed. Add new ones as they are found. When one is fixed, remove it here and say so in the commit.

Decisions and explanations belong in the code and the commits, and things that might be worth building in `ideas.md`.

## Sites and the planner

- **Sites are read on the main thread.** A site is read from the disk the first time a character comes within two columns of it, a client needs to see it (2.2 km), or a search looks near it. The tick waits for the disk, as it does for the objects of a column, and making each site takes another 0.2 ms. Reading ahead would solve both.
- **Every player's whole record is read to list characters and to find trails.** The menu's list of characters and the planner's trails both scan all `player/N` records, which also hold each character and what it holds. A small record for each purpose would avoid that.
- **A site stays in memory until the host stops,** like the objects of an unloaded column.
- **A saved site is skipped silently if its dungeon can no longer be made,** for example after the rules change. Before 2026-12-20 the whole world failed to open.
- **On flat land, dungeons appear in plain sight.** There is nothing to hide them, so a tower is visible from everywhere nearby. The planner waits until the player is underground while there is something left to do nearby. A player who walks past everything gets a dungeon 400 to 550 m in front of them: 4 times in a walk of 4.2 km (2026-12-22). It fades in. Accepted for now (2026-12-16), because later changes to the shape of the land should give more hidden places.
- **Near the coast on the map's land, sites go into the sea.** The sea counts as ground and is perfectly level, so it is found first. In 8 of 8 tests on the coast, the site was in the sea (2026-12-22). The flat land has no sea.
- **Searching for spots in hills is slow.** On the map's land it takes about 0.15 s after an hour of walking, on another thread (2026-12-22), compared to 3 ms on flat land. Nearly all of that time is for checking whether 64 places were visible from where players have been. If a player is outdoors with one thing left to do, the search runs again every ten seconds and its result is not used.
- **A group shares the content near it.** Two unexplored places are two for the whole group, whatever its size. If groups run out of things to do, the planner should provide more for more players.
- **Sites are searched for one at a time for all players,** so that two do not get the same ground. With a dozen players, they would wait for each other.
- **A site can be placed on top of a player.** The search prefers places that no present player would notice, but uses others if there are none. Nothing keeps a site away from players.
- **A new character waits for its first sites.** It starts where something can be placed nearby, and that has to be there when the player first looks. So the host's tick waits for the planner: a few ms on flat land, and well under a second on the map's land.
- **Only sites can be placed on the land.** Since 2026-12-20 they can be changed and removed, but only by a script (`sim:send_to_world`), and a site can only be changed into another dungeon at the same place.
- **A character looks for a usable object in every tick,** so that the client can show which one `use` would use. Like the site script below, it checks everything nearby each time.
- **A baddie's turn takes longer with more baddies near it,** because each one looks at everything within reach. Measured in release on 2026-12-24: 5.7 microseconds a tick for each of 50 baddies standing together, and 8.9 for each of 100. Their movement is about 2.5 of that. Since then a turn remembers its own object, which saves about 0.4 for each.
- **Hashing the simulation is slow.** The host hashes every tick, and a client hashes every tick that it predicts or repeats. `sim/hash.h` works one byte at a time. Since 2026-12-24 nothing is copied first, which took a tick with 100 baddies and a host 100 ms away from 4.04 ms to 3.75.
- **The site script checks everything near it in every tick,** to find the characters. That matters on a remote client, which simulates about nine ticks for each one that it receives. Every script that only needs characters has this cost.
- **A site only remembers who was inside while it is awake.** If a character is taken out of a dungeon and is later put directly at its exit, which only an admin can do, that counts as completing it.
- **A held key survives its lock.** When a site is changed or removed, its doors and the keys on the ground are removed too, but not a key that a character holds. A new version of the site has the same number and the same lock numbers, so the old key opens the new door.

## Several players on one screen

- **A leaving player's pane stays until the host confirms,** which takes a round trip to a remote host.
- **Players who are far apart cost as much as separate games.** Players share land tiles that they both see, and all of them share the meshes of sites. So two players side by side cost little more than one, but each player who goes far away needs another 940 MB for land.
- **Only one player at a time can use the menu,** and nobody can play while the settings are open. The interface and the readout are for the whole screen. Players have nothing in their own part.
- **The split of the screen is fixed:** two halves side by side, or four quarters. With three players, the third gets the whole lower half.
- **The settings panel takes the input of every player** while one of them has it open, because it is a modal window. Only the join window is limited to its player's device. The other characters stand still. Found in a review on 2026-12-18, and the user decided to leave it for now.
- **Only one player at a time can open their inventory.** Until they close it, the others cannot open theirs or the menu, not even with F1.
- **A new player can start inside a wall.** They are put to the right of, left of or behind the first player, away from other characters, but walls are not checked.

## Playing on a remote host

- **The client predicts at most two seconds ahead.** With `--away`, a delay of more than about 900 ms each way is too long: input arrives late, and the client keeps correcting itself. The user saw this at one second each way on 2026-12-18. Everything else was as expected, and two players on one client stayed in step, because they are predicted together.
- **Waiting for a remote host is visible.** A joining player sees nothing until the reply arrives, a character that was put somewhere stands still, and nothing is drawn while the first player joins. A second player's button to join is ignored while the first one is waiting.
- **A correction could undo a portal.** The client detects a portal by a change in the character's count of portals, so a corrected prediction could look like another one, and cut the camera. Not seen yet.
- **A line of players is simulated by every client in it.** A client simulates the awake columns of its players and all awake columns connected to them. Players up to three columns apart are connected, and so is a whole chain of them. To avoid this, each column would need copies of its neighbours, as in the first design. It has not caused a problem yet.
- **A column is sent again completely if anything enters it from a part that the client does not hold,** such as a message to an object or a character from a portal. That is simple and correct, but a whole column is sent for one message.
- **Messages to distant objects are not tested,** because nothing sends any yet. Only a character going through a portal tests that path.
- **Everyone's camera is sent to everyone nearby.** A client receives the camera of every player whose character it holds, whenever it changes, so that a recording can be watched from any of them. That is over 20 bytes a tick for each moving player. Nothing uses it yet, and it could be sent less often.
- **Two players who joined separately have trouble meeting.** A new character starts next to the player who has been there longest, but a saved character returns to its old place, and nothing shows where other players are. The user noticed this with two clients on 2026-12-18: "something we also need to rectify eventually".
- **One person cannot play two clients at once,** which testing this needs. A bot for the client's player was suggested, but the user doubted that they could stay close to it. To be considered again.
- **A client that crashes or loses its network stays for ten seconds.** One that quits normally is removed at once (2026-12-18, from the review).
- **Missing ticks are sent again as separate messages,** 8 to 40 in each tick. They should be combined when the traffic is reduced.
- **Nothing notices different builds or scripts.** For the release: the build number (`session::kBuild`) is left alone until then, by decision. The maps are not compared, and neither are the scripts of kinds, which each side reads from its own `assets/kinds`. A client with different scripts gets out of step without an explanation.
- **If the host is silent, the world stops.** The client predicts for two seconds and waits, and after ten seconds the readout says so. It does not return to the menu, and does not join again when the host is back, although the host has removed its players by then. Seen on 2026-12-19 with a relay that sent nothing for 14 s.
- **Characters from other machines are drawn simply.** They move in straight lines from tick to tick, have no shadow, and jump when a prediction was wrong. Nothing smooths the correction.
- **Messages are large.** Measured through a relay, with one packet each way in every tick:
  - 2026-12-19: a client sent 242 bytes a tick (14.5 kB/s). That was the inputs of the last three ticks (32 bytes each), its camera (47 to 57), its progress (35) and the packet itself (53). A host sent each client 178 bytes a tick (10.7 kB/s) for one moving character, and 33 to 45 for each other one, mostly for its camera. The name of every field is sent every time.
  - 2026-12-20: with compression and a dictionary of empty messages (`net/compression.h`, `session::build_wire_dictionary`), this is 127 bytes a tick from a client (7.6 kB/s) and 123 to it (7.4 kB/s). Clients now only receive the parts near their players, so the traffic no longer grows with distant players: 7.7 kB/s for each client with one player, 6.7 with four and 7.1 with eight. Before, it was 12.5 with four. A client sends 7 bytes more than before, 134.
  - A dictionary made from real traffic gave 94 and 105 bytes. More than a third of that gain came from knowing the positions in those sessions. With the same traffic at another place and time, it gave 113 and 125.
  - No dictionary helps with new data: the twelve numbers of each camera (over 20 bytes a player), the hash (8 bytes) and the tick numbers.
  - Still to do: let the build make that dictionary from a session, send one message a tick from a client, and put two ticks into a packet, because the packet's own 53 bytes are nearly half of it.
- **A lost tick arrives a round trip late,** and one that is lost twice arrives two round trips late, because the host only sends a tick again when it is overdue. With 20% loss, a client can fall a second behind. Sending each tick together with the previous one would cover single losses without waiting.
- **A site is made several times:** when the message is read, by each of a remote client's two simulations, and by the host. They could share one.
- **Late inputs are combined.** The next tick uses the newest direction and all pressed buttons. No press is lost, but a press and a release that arrive together count as one tick.
- **The client's lead is counted in ticks, not in time.** It keeps two spare ticks, and drops one after a second with more. This has not been tested on a real network, where the clocks of two machines also drift apart.

## Accounts and the menu

- **Logging in and naming a character need a keyboard.** With only a gamepad, a player can choose a remembered account and an existing character. There is no keyboard on the screen. The user chose this for the first version (2026-12-19).
- **While someone types their login, the keyboard player's character stands still,** as with the settings panel.
- **A remembered account can be used by anyone at that machine,** until its password changes. Remembering is off by default. Nothing in the window can forget an account.
- **Character names only allow the letters a to z,** 2 to 16 of them, with single spaces, hyphens or apostrophes between them. Many real names are not possible. Names on a host must differ in more than capitals. Account names are shown in lower case.
- **Characters cannot be renamed, deleted or moved to another account,** except with the store tool. The number of characters for an account is not limited.
- **A new account's first character starts at a random place,** unless someone is already playing. See above about players meeting.
- **The menu is empty behind its windows,** apart from the colour of the sky. So is the window that asks who plays first.
- **The menu does not say why a game could not start,** for example because a port is in use. It only refers to the log.
- **The proof of a password is enough to log in.** Anyone who gets it can log in to that host until the password changes. It is useless on other hosts and for other names, and finding the password from it takes many slow guesses. `logins.txt` has it for remembered accounts, readable only by the user. A method that proves the password without sending the proof is for later.
- **Accounts depend on the host's key.** Passwords are combined with the key in `identity.key`, next to the world's folder. If a world is moved without it or the key is made again, every password must be set again with the store tool.
- **A false host can collect proofs on the first visit.** See the transport's first connection below.
- **Someone who guesses passwords also locks out the owner.** After two wrong attempts for an account, all attempts are refused for a second, then two, up to a minute. After five wrong attempts, a client is refused until it connects again. The client in the host's own program is never limited.
- **Anyone can make any number of accounts** on a host that accepts clients.
- **A running host can overwrite changes from the store tool** when the account next gets a character.
- **Cancelling after naming a character still creates it,** if the host had not answered yet. It leaves at once, but its name is taken.
- **An account that may not fly may not return to the start either** (R, or the gamepad's back button), because both move a character freely.
- **A client without players receives the level but nothing else:** no simulation, cameras or sites.

## What a client sees

- **Sites pop into view at 2 km.** A client gets a whole site within 256 m of its players (and keeps it to 384 m), and only the outside up to 2 km (and keeps it to 2.2 km). From high ground a tower could be seen from further away. The outside is about a twentieth of the memory of the whole, but still 5 MB, mostly for the tower.
- **A site seen through a portal depends on the player's distance to it.** A portal to a distant place would show only the outside of a site there, or nothing. All portals now lead from a dungeon to its own entrance.
- **A client makes a site again each time it needs one,** which takes 0.2 ms on the main thread. The client's stage makes the same dungeon a second time for drawing.

## The transport

- **The first connection to a host trusts whoever answers.** Packets are sealed, both sides have keys (Noise XX, 2026-12-18), and a client remembers the key of every host. But nothing confirms the key the first time. If a host's key changes, its line in `hosts.txt` has to be deleted by hand.
- **Refusals are not sealed.** Someone who sees a client's hello can refuse it before the host answers. Each hello also costs the host three key computations before the sender has proved its address, for up to 256 unfinished connections. A cheap cookie should come first.
- **A client's key is a plain file** (`identity.key`, also for a host), readable only by the user. Whoever can read it can use it. A client without a window or `--keep` gets a new key every time.
- **Keys come from `std::random_device`,** which uses the system's source on Linux. This should be checked on Windows.
- **There is no congestion control.** A connection sends up to 16 packets a tick, about 1 MB/s, whether they arrive or not.
- **Lost packets are detected only by time:** after twice the round trip and four ticks. So the stream resumes slowly after a loss. Detecting losses from later packets was tried, but sent too much twice when one tick has many packets.
- **IPv4 only.**
- **Sockets are read once a tick, on the thread of the simulation.**

## Game rules in the general code

On 2026-12-18 the user asked for the game's own rules to be separate from simulating and replicating. Since 2026-12-19 the code for sessions (`src/session`, and the client's connections and tape) uses only `src/game/seam.h` from the game, and `build.py lint` checks this. These places are not separate yet:

- **The player's character and portals are built into the partitions.** Keys, doors and baddies are objects with scripts (`assets/kinds`), and the character's rules are separate from the physics engine (`sim/character.*`, `sim/body.h`). But `sim/sim.cpp` still makes the character's body, steps it and moves it through portals, and the character's rules name keys and doors. A character owns objects by its id but is not an object itself, and the host adds and removes it.
- **The client's connections and tape are general code in the client's folder** (`client/host_connection.*`, `client/tape.*`), because they are made from the client's options.
- **The player's id is sent twice,** in the game's welcome and in the general message about the seat. The welcome also has the character's id twice, because it is the same as its number (2026-12-19).
- **`game::Host` does too much:** accounts, characters, sites, starting places, modes, the bot and saving.
- **The stage recognizes the game's answers indirectly.** It knows that a character was moved because it appears near the requested place. Joining and choosing a character each wait for a remote host in their own way.

## Portals

- **The camera can jump through a portal,** if it loses sight of the character through the doorway before its own eye is through. That happens when the character turns to the side right after going through, as the bot does. The camera can then be in the ground on the other side.
- **A character in a doorway has a faint seam** where its two halves meet, because their shading differs.
- **Only one doorway shows its view:** the nearest visible one within 100 m. Others are flat and have the colour of the sky, including a doorway seen through a doorway.
- **A doorway only shows what is already loaded.** All exits lead to a place near their own dungeon, so this is not visible yet. A portal to a distant place would show the land around the camera instead.

## Frame rate

- **The world takes the GPU about 11 ms a frame** in a 1280x720 window with double pixel density (2560x1440), about 90 fps on a 120 Hz screen. The game's own work takes about 1 ms, and other ways of presenting frames made no difference. Measured on 2026-12-16 on the Radeon 8060S, with a Sunshine stream running.
- **Some sessions run at exactly 20 fps for an unknown reason.** On 2026-12-16 every session from 21:03 on had exactly 3 ticks a frame, in dungeons and outdoors, and earlier ones had 60 fps. The recordings of those sessions replay at about 90 fps with the same stream. bzr had this too, possibly because of window focus. On 2026-12-20 two bot sessions, started from a shell outside the desktop and never focused, took 50 ms for every frame on the 120 Hz screen, of which the main thread worked 1.2 ms and waited 49. The readout now shows whether a frame waits for the GPU or the screen, so look there next time.
- **Uploading a site's meshes takes about 26 ms in one frame.** A site has about 2.4 million vertices, 110 MB on the GPU. The meshes are made in the background, but copied all at once (`upload_meshes` in renderer.cpp, `render.meshes` in the log). The copy should be spread over several frames, or the site should have fewer vertices.
- **Every batch of land tiles delays its frame by 5 to 9 ms,** each time the camera has moved by a block. The renderer waits for the GPU to finish everything before it writes a mesh, although new tiles are not in use yet. Measured on 2026-12-20 in a window.
- **A site exists in the simulation before it is visible.** Its meshes take about 150 ms to make. Until then the entrance, rooms and portals are not drawn, but a character can already fall in.
- **New ground on the map's land takes 2 to 9 ms of a tick,** and cutting the land for a new site takes the host 3 to 12 ms. Work in a tick cannot be spread over time. The flat land that the game uses now has neither cost.
- **Background work has no priorities.** It runs in the order it was requested, so a site that nobody will see for a minute can delay tiles under the camera. This has not been a visible problem yet.

## The picture

- **HDR has not been judged by eye.** Built on 2026-12-17. With `screen.hdr` and the desktop's HDR on, the screen gets HDR10, with white at 203 nits times the desktop's white. The reported maximum brightness is that white times SDL's headroom (1572 nits here). In bzr, KWin dimmed white to 0.71 if the frames did not reach the reported maximum, and bzr's last version still reported it. Compare the white of the interface with HDR on and off. If it is dimmer with HDR, report the brightness of white instead (`send_hdr_metadata` in renderer.cpp).
- **Light brighter than white has no designed look.** Nothing in the world is that bright yet. `present.slang` bends each channel towards the screen's maximum, as a placeholder. FSR 3 combines frames in a compressed form of the light, as AMD requires for HDR, so the bright edges that bzr had with multisampling should not appear. Neither has been seen.
- **The render scale is set by hand.** Next: measure the GPU time and choose the scale from it, with `render_scale = 0` for automatic as the default. Use FSR 4 when AMD releases it for Linux.
- **The 8-bit picture is not dithered,** so smooth gradients could show bands. None seen yet.

## Recordings

- **A replay only shows the panes of the session.** Recordings have every player's camera, but there is no way to choose another one yet.
- **Recordings are large:** about 9 kB for each second of movement (450 kB for 3000 frames alone in the first dungeon, with 90 bytes a tick from the host and 40 for the camera, mostly field names). Twenty are kept. On a remote host with losses, repeated ticks are recorded too: 570 kB for 520 frames with 5% loss. A shorter format and compression are for later (the user, 2026-12-19).

## The log

- **The last lines of a log reach its file late.** The file is written in blocks of a few thousand bytes, and at once only after an error or in a crash. A host without a window logs its address and key, but they are not in the file until more has been logged (`--log -` shows them at once). If the program is killed, the last lines are lost.
- **Some messages are not in the log.** SDL writes to the terminal.
- **The game cannot show its log.** It has to be read as a file.

## Simulation

- **The tick on which a site appears depends on the clock.** The search runs on another thread, and its result is used in the first tick after it finishes. The host sends the tick, so clients and recordings agree with it, but playing the same session again from the start would give other ticks.
- **Delays of more than 0.25 s are dropped.** A frame runs at most 15 ticks, and the rest of the time is lost, so the world runs slower than the clock. That is harmless alone. In a shared game, a slow machine would have to catch up or be corrected, and nothing does that yet.
- **Partitions step one after another on one thread.** Each has all it needs to step alone: its own characters, and the others as they were when the tick began. To use several threads, each needs its own scratch memory for the physics engine, and the shapes of the ground, which are now made as they are collected, must allow for it.
- **Characters cannot push each other or walking objects.** They are solid to each other. Whether they should push, or stand on each other, has not been tried in play.
- **Baddies come from one spawner:** it is a few metres from where a world's first character starts (`make_spawner_message`). Sites have none, and neither do single levels.
- **A baddie does not show that it winds up, strikes or is hurt,** and it vanishes in one instant. Only the debug view `collisions` shows the strike.
- **`Simulation::get_objects` makes and sorts a new list of every object each time.** Drawing calls it several times a frame, and once more each tick. Measured 2026-12-24 with 100 baddies: about 0.1% of a tick, so it is untidy rather than slow.
- **A crowd of baddies is slow, mostly in their scripts.** Measured 2026-12-24 with 100 of them close together: 1.1 ms a tick, about 45% of it in looking for a target (each goes through the list from `find_near`, and every value it reads is a separate call that looks the object up again) and 45% in moving, mostly Jolt, though they stand still. Repeating ticks after a wrong prediction multiplies this. `find_near` stays as it is until more scripts show what they need from it (the user, 2026-12-24); looking less often or cheaper reads would help any script.
- **Nothing stops a script of a kind from keeping state in a variable of its own.** Only the values of an object are saved, sent and rolled back, so such a script would make machines differ, and a `look` would go out of date.
- **Nothing confirms that a bind point was used.** The user wants an animation or something like it one day (2026-12-24), and no saved value for it.
- **One can stand on a baddie's head,** where neither can hit the other: the swing passes above it, and it does not strike upwards (measured 2026-12-24).
- **A baddie walks home in a straight line,** so anything in the way can hold it up. Its spawner does not mind.
- **Objects have only two kinds of body:** a still box, or a walking capsule that moves like a character and never faster than a run. Kinds do not define their appearance either. The client draws everything that walks as a red character without a shadow, and has its own drawing for keys and doors.
- **The range of objects is counted in whole columns, not distance.** Everything in the nine columns around a character gets turns, and a script can look equally far, which is 256 to 512 m. The planned limit of about 100 m does not exist.
- **Drawing a frame goes through every object in the world,** once for each pane, to find the keys and doors (`Simulation::get_objects`). Each partition also goes through the objects of nine columns in every tick, to find the still ones. That is fine for a few sites, but they should be found by position when there are many.
- **An object that changes in every tick blocks later turns.** Only one turn can change an object in a tick, the first in the order (`sim/object.h`), and a later turn that tries is dropped completely. That prevents two objects from getting the same coins. Objects that a player uses go first, so they are not affected. But if the script of an object changes it in every tick, objects later in the order can never give or destroy it. A dropped turn also keeps the move that its body made. The solution is to record what each turn read, and drop it only if that changed.
- **Using an object can fail on a bad connection:** 2 of 40 times with 10% loss and packets out of order. The client shows the result and then takes it back. It never happens twice.
- **Only one object can be used in a tick.** If the host receives two uses for one tick, it takes the later one.
- **The nearest object is always the one that is used.** A door that cannot be opened prevents a player from taking a key slightly further away, until they turn or move.
- **A dropped object is hidden behind the character.** It lies 0.8 m in front, so the character is between it and the camera until one of them turns.
- **Dropping an object in the air does nothing, without a message.** If there is no ground within 64 m below, for example when flying high, the character keeps it.
- **Held objects get no turns and no messages.** Messages to them are lost. The character that holds one can use it.
- **A key held by an absent character is not in the world.** In a saved world, its door stays shut for everyone until that character returns. A single level puts the keys of a leaving player back.
- **Unloaded columns stay in the host's memory until it stops** (`game::ColumnStore`), as well as in the store. They are not simulated, hashed or sent, but a long-running host keeps every column that any player was near. To remove one, the store must report when a batch is written, which it does not do yet.
- **A column is read from the store inside the tick in which it wakes,** and that waits for pending writes. It has not been slow yet. The solution is to read ahead: a column wakes when a character is one sector away, so the columns beyond, in the direction of movement, can be read in the background (`work::start_task`). It would wake on the same tick as now, and the tick would only have to wait after a portal or when a player joins.
- **A column that cannot be read wakes up empty,** with a line in the log, and is then saved in that state.
- **Messages to objects at rest are lost,** and the sender is not told. Only the host can wake a partition, by sending it a message.
- **The character sometimes catches or gets stuck on the map's hills.** On 2026-12-23, random walks of 750 minutes there got stuck 3 or 4 times with a clear way ahead, mostly wedged against steep ground; the cause was not looked into. In about 9 hours of steady running, 754 ticks covered less than 85% of the distance they should have. That was 276 before Jolt's `mEnhancedInternalEdgeRemoval` was turned off, which was done because it made the character stop dead where two slopes join. The flat land has neither problem. Look at this again when hills come back.

## Checks

- **The simulation's checksum (`CHECK_CHECKSUM`) has only been checked on x86-64 Linux.**
- **The render checks are slow with software Vulkan.** With FSR 3, a run without a window draws its last 8 frames. On 2026-12-17, seven pictures took 5.6 s together with llvmpipe on 32 threads, of which the doorway took 5.4 s, compared to 1.1 s on the Radeon. Machines with fewer threads take longer.

## Interface

- **The left stick does not move the focus in a modal window.** Only the D-pad does. The character stops, because the window takes the stick.
- **Text does not wrap.** The settings panel shows each description with the line breaks from the code, so a long line makes the panel wider.
- **Sliders in the settings panel do not use steps.** A whole number, such as the highest frame rate, moves through fractions, and no exact number can be typed. Settings do not define a step, and the panel has no field for numbers.
- **The settings panel's arrows save the file at every step.** A slider moved with the mouse saves it once, when it is released.

## Luau types

- **The values of an object are not checked when another script reads them, or when an object is made.** A kind declares the values of its own objects, and nothing verifies them (`assets/types/sim.luau`). A key made without its `lock` is only noticed when the script runs.
- **Missing fields in a request are only found by the type checker.** The game treats them as empty, zero or false. An unknown request or a field of the wrong type stops the scripts with an error.
- **The generated types for facts and requests have no descriptions** (`assets/interface/types/host.luau`). Those are in `src/interface/facts.h` and `requests.h`.
- **The settings file has no type.** Only the settings code checks it, when it is read.

## Interface text

- **The weight of text was judged by eye from one picture** on one screen: 0.1 px of extra weight at 10 px to the em, none from 24 px, and a correction for the brightness of the text (`adjust_coverage` in overlay.slang). It should be checked again with the real interface.
- **Glyphs outside ASCII and Latin-1 are made on the drawing thread** the first time they are drawn, which takes a little time in that frame.
- **The first glyph on each glyph page waits for the GPU to be idle,** because every frame's bindings change. That happens at most 8 times in a session.
- **Glyphs beyond 8 pages are not drawn,** with one message in the log. That is unlikely with one font and Latin text.
- **Glows and soft shadows have a limited reach:** a quarter of an em for text below 40 px to the em, and an eighth for larger text, which is 5 px at 40. A wider glow needs larger distance fields, which take more room on the pages.
- **Large text is always made on the drawing thread,** the first time each glyph is drawn at 40 px to the em or more.
