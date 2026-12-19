# Issues

A running list of what is known to be wrong, slow or unfinished. Add to it
as things are found; take an entry out when it is fixed, saying so in the
commit.

## The world as players come to it

- **Placing a site gets slower as the world fills.** Every search checks
  the new site against every site in the world, not only those near it, and
  what the simulation is given near the character (`Places::near`) goes
  through every site too. Measured 2026-12-16, one player on level land:
  16 ms a site with 200 sites in the world, 33 ms with 400. That would be
  about 0.8 s a site at 10,000 sites and 8 s at 100,000, counting every
  player's. Fix: index sites by area.
- **A journey that finds nothing stays stuck.** If no site can be found,
  that player gets no more for the rest of the session, and nothing tells
  them. Not seen on level land.
- **More than one player works only by sharing a store, one game at a
  time.** Other players' trails are read once, when the game starts, and
  each game has the whole world in memory: two games at once on one store
  would each place a site under the same number, and the later would write
  over the earlier. The server is meant to replace this.
- **Every site in the world is read and made when the world is opened,**
  dungeon and all, though each is kept by itself now (`site/N` in the
  store). Reading only those near a player needs the sites found by where
  they are, which is the same index the first entry here wants.
- **On level land, sites get more and more noticed.** With nothing to hide
  behind, a tower is in sight from everywhere near. In a ten-minute bot run
  sites 3 to 5 were placed where they would be noticed for 79, 156 and
  265 s. The ranking falls back to the least noticed, as meant, but on
  level land it is hardly choosing. Accepted for now (2026-12-16): where a
  tower cannot go unnoticed it fades in, and changes to the land's shape
  over time are expected to give more places out of sight.
- **Only the next site counts, and nothing shows which one that is.** Two
  sites ahead are placed and both towers can be in sight, but only the
  one the player is going to counts as done, and only by coming out of
  its portal. Doing the other first counts for nothing and is not
  remembered. Found 2026-12-16 when the count would not go up in play.
  The direction (2026-12-16): placed content offers things to do rather
  than an order to do them in, so the journey should count whichever site
  is finished; strict order is only for quests that need it. Later.

## Several players on one screen

- **A player who leaves is in until the host says they have,** which a
  host some way off takes the way there and back to do: their pane stays
  that long.

- **Three and four players have not been played.** The user played two,
  with a keyboard and a gamepad, on 2026-12-18.
- **No picture of two panes is checked.** The checks that drew two
  players from made-up device events went with the recordings that held
  such events (2026-12-19).
- **Every device is a player of its own.** Someone playing alone cannot
  go from the keyboard to a gamepad and back as they could: the other
  device asks to join as a second player. Chosen without being asked
  about; the first player has whichever device is used first.
- **Players far apart each cost what one does.** Seats share the land's
  tiles where their cameras draw the same ones, and all share the meshes
  of what is placed; two players side by side cost little more than one,
  but each that goes far off has its own 940 MB of land.
- **One player chooses at a time,** and while the settings are open nobody
  plays: the interface is one for the whole screen, and so is the readout.
  There is nothing drawn for each player in their own part.
- **The screen is halves side by side for two, and quarters for four;**
  of three, the third has the whole lower half. Chosen so that no part of
  the picture is left undrawn, not asked about; which way two are split
  is not a setting yet.
- **The settings panel takes every player's keys and buttons** while one
  of them has it open, since it is a modal window and only the join
  window is kept to its own player's device. The others' characters stand
  still. Found in review 2026-12-18; the user said to leave it for now.
- **Sites are looked for one at a time for all the players,** so that no
  two are found on the same ground. A dozen players each wanting sites
  ahead would wait on each other.
- **A site can be placed where a player stands.** Looking prefers what
  nobody who is in would notice, and falls back to what they would; and
  nothing keeps it off a player, the one it is for or another.
- **A new player is put beside the first without looking at what is
  there:** to their right, their left or behind them, clear of the other
  characters but not of walls. In a narrow place they may start in one.

## Playing on a host somewhere else

- **The client looks at most two seconds ahead of what it is told.**
  With `--away`, more than about 900 ms each way is past that: what is
  asked comes late and the client goes back all the time. The user
  played it at a second each way on 2026-12-18 and saw this; they
  found it otherwise as expected, two players of one client being in
  step with each other since both are looked ahead to together.
- **While a host some way off has not answered,** a player who joins
  sees nothing of theirs for the way there and back, one put down
  somewhere is drawn standing there, and the first player's joining
  holds the program without drawing. A second player who presses to
  join while the first is still waiting is not heard.
- **Going back over ticks can undo a portal,** and the seat takes a
  change in how many a character has been through for going through
  one. Not seen; it would be a wrong camera cut.
- **A client that follows is told of every character in the world,** and
  simulates them all. Telling it only of those near its own players is
  for when there are many.
- **Not played between two machines.** The user played it on one, with
  windows: a host with no window (`--serve`) and two clients (`--join`)
  over the machine's own address, on 2026-12-18, and saw nothing wrong;
  one pair of hands plays one client at a time. `--open` has not been
  run by anyone beyond what it shares with `--serve`.
- **Two players who did not come in together are hard to bring
  together.** A new character comes in beside whoever has been in
  longest, but one that was kept comes back where it was, and nothing
  shows a player where the others are. The user found this playing two
  clients on 2026-12-18: "something we also need to rectify eventually".
- **One person cannot play two clients at once,** which is what testing
  this needs. A bot for the client's own player was offered and set
  aside by the user, who doubted they could keep near one: to come back
  to.
- **A client whose program is killed, or whose network goes, is waited
  for ten seconds;** one that quits says goodbye and is gone at once
  (2026-12-18, from the review).
- **The ticks a client has not said it has are told again a few at a
  time,** eight to forty a tick, each one message. To be bundled when
  what is sent is cut down.
- **Two builds are told apart by a number changed by hand**
  (`remote::kBuild`). Nothing changes it when the simulation or what is
  sent changes, and nothing compares the maps the two ends have.
- **When the host is not heard from, the world stops** and only the
  readout says why. A client does not look for the host again.
- **A session played with no window keeps its own time,** since nothing
  else does.
- **A character played on another machine is drawn plainly:** straight
  from where one tick left it to the next, with no shadow under it, and
  it jumps when the client had guessed it wrong.
- **What goes as bytes is not small.** With one character, about 650
  bytes a tick both ways at a sixth of a second there and back: a tick
  told is some 80 bytes, with every field's name in it, and each is told
  again until the client says it has it. To be bundled and cut down with
  the transport.
- **A site is made again by everything that is told of it:** by what
  reads the bytes, and by each of a far client's two simulations, as
  well as by the host. Each could take the one made already.
- **Something asked that comes too late is taken with the next:** where
  the latest said to go, with every button any of them held. A press is
  not lost, but a tap and a release that come together are one tick's
  press.
- **How far ahead a client keeps is counted in ticks told, not time.**
  It keeps two ticks to spare and gives up one after a second of having
  more; untried on a real network, where the two machines' clocks also
  drift.
- **Other players' characters jump when a guess was wrong.** They are
  drawn where the client last looked ahead to; nothing smooths the
  correction yet.

## Accounts

- **Everyone who plays in a world that is kept has an account, and plays
  that account's characters, each with a name** (2026-12-19, the user:
  "the MMORPG model of an account with multiple characters"; the twist
  is several players on one client). Each seat says who it is and then
  chooses or names a character, in a window as it joins; the first as
  the game begins. Nobody has done it in a window yet: there was no
  display where it was built. It was driven by what the interface would
  ask and looked at in pictures: an account made, remembered, chosen
  again by a second player, a character being played refused, a new one
  named and in.
- **Logging in and naming a character need the keyboard.** A player with
  only a gamepad can choose an account that is remembered here and a
  character it has, and no more: there is no keyboard on the screen.
  The user chose this for a first version (2026-12-19).
- **While someone types who they are, the keyboard is theirs:** a player
  who plays with it stands still until they are done, as with the
  settings panel.
- **A password is asked for even when playing alone,** on one's own
  machine, where it keeps nobody out who can read the folder. The user
  chose one rule everywhere over none there (2026-12-19).
- **Remembering is per machine and for whoever is at it:** an account
  that was remembered is anyone's who sits down there, on that host,
  until its password is changed. It is asked for with a box that starts
  unticked, and nothing forgets one but a password that has stopped
  being right; there is nothing in the window to forget one with.
- **Who the first player is, said where the game was started
  (`--login`, `--character`), is never remembered;** and with a window
  and no password remembered, the window asks.
- **A character's name is two to sixteen letters,** with a space, a
  hyphen or an apostrophe between two of them, and no two on a host are
  the same but for capitals. Only the letters a to z: the names of most
  of the world's people are not names here yet. An account's name is
  shown as it is kept, in small letters.
- **A character cannot be renamed, deleted or given to another
  account,** but by hand with the store tool; and an account has as
  many as it likes.
- **An account can be in twice at once,** from two seats or two
  machines, as two of its characters.
- **A new account's first character comes into the world where chance
  puts it,** unless someone is already in: see players being hard to
  bring together, under the network.
- **The menu comes back only from before anyone has joined:** going
  back from saying who the first player is. Once someone is in, leaving
  a game is closing the window. The menu has nothing behind it but the
  sky's colour, and neither has the window that asks who plays first.
- **When playing or hosting cannot begin, the menu says only that it
  could not,** and to look where the game was started for why: a port
  that is taken, for one.
- **With no window the password is a line of what the program is given
  to read** (`--headless --login NAME`), which is for running it from
  something else; the store tool reads a new password the same way.
- **What a client sends of a password lets whoever has it log in to that
  host** until the password is changed: it is the password worked on
  slowly with the host's realm and the name, not the password, so it is
  no use on another host or for another name and gives the password up
  only to someone who works through guesses as slowly; but it is all the
  host asks for. It is what `logins.txt` keeps of an account that asked
  to be remembered, for the machine's owner alone to read. A way of
  showing one knows it without sending it is for later.
- **A host that is met for the first time, and is not the host, is told
  it** like the real one: see the transport's first meeting.
- **Five wrong tries and a client is refused until it comes again;**
  nothing counts tries by account or by where they come from, and the
  client in the host's own program may try for ever.
- **Anyone can make an account,** as many as they like, on a host that
  lets clients in.
- **What the store tool changes of an account while a host has the
  world open, the host may write over** when the account next gains a
  character.
- **Whoever runs the host may do everything there,** as may anyone
  sitting at that machine, whatever their account is let do: flying and
  being put somewhere are asked of the account only on other machines.
  They have their own accounts' characters and no others, like anyone;
  but they can read and change what is kept.
- **A character that was named and then backed out of before the host
  answered is made all the same,** and leaves at once: it is the
  account's, and its name is taken.
- **A level on its own keeps no accounts:** whoever joins one is in at
  once as a new character with no name, and may do anything there.
- **An account that may not fly may not go back to its start either**
  (R, or a gamepad's back button): both are being put somewhere.
- **Following the simulation needs no account:** anyone who finds a host
  can see all that happens in its world, and how every player looks at
  it.
- **Every client is told of every character and every camera,** however
  far off: nothing is kept to those nearby yet (the user, 2026-12-19:
  to be put right soon).

## The transport

- **A host met for the first time is taken for whoever answers.** Every
  packet is sealed and each end knows the other by its key (Noise XX,
  2026-12-18), and a client remembers the key of each host it has met;
  but the first time, nothing says the key is the right host's. When a
  host's key changes, its line is taken out of `hosts.txt` by hand.
- **A refusal is not sealed:** someone who sees a client's hello can
  answer it with one before the host does. And each hello costs the host
  three workings of keys before the sender has shown it is there, up to
  256 unfinished at once: a cookie that costs nothing would come first.
- **A client's keys are a file anyone who can read it can use,** kept
  for its owner only (`identity.key`; a host's is `host.key` with its
  world). A client with no window and no `--keep` is someone new every
  time.
- **The keys come from `std::random_device`,** which is the machine's own
  source on Linux; to be looked at on Windows.
- **Monocypher's licence is not in what players get.** It is in the
  public domain where that can be, and two-clause BSD elsewhere.
- **Nothing holds back for a crowded network:** a connection sends up to
  sixteen packets a tick, about a megabyte a second, whatever becomes
  of them.
- **A packet is taken for lost by time alone,** twice as long as answers
  take and four ticks more. What is lost of the stream is slow to go
  again; counting later packets was tried and sent a great deal twice
  when many packets go in one tick.
- **IPv4 only, and sockets as POSIX has them only.** The Windows build
  needs its own.
- **Sockets are asked once a tick, on the thread that ticks.**
- **The check opens two sockets on this machine.** A machine that
  forbids that fails it.

## Game rules in the machinery

The user asked on 2026-12-18 for what is specific to the game to be kept
apart from what simulates and replicates, with only a few things assumed
about the game; these are the places where it is not, to restructure
once the network steps are done.

- **`host::Host` is two things.** What any host does (clients, seats,
  hearing, when what is asked is taken, telling ticks and telling them
  again) and this game's rules (journeys, looking for sites, where a new
  player stands, flying, starting a level again, what is kept) are one
  class with one set of members.
- **What changes the simulation between ticks is named by the game's
  own things** (`host::Added` with keys, `Carried` locks, `Sited`), and
  the link's types, the host and `remote::Replica` each know all of
  them. The machinery could carry them as something the game makes and
  the game takes, without looking inside.
- **`remote::Replica` makes the game's world:** the level, the holes in
  its land, the places. It is the game's half of following, in the
  module that should only need "a thing that takes changes and ticks".
- **`remote::Ahead` assumes** that what is asked is asked of characters,
  one for each player; that the simulation can list them; that what was
  asked can be compared and two askings merged (`sim::merged`); and that
  a character goes on as it was last asked. Those are the few things it
  needs of a game, but it reaches them through the game's own types.
- **How long a character goes on as it was when nothing comes for it,**
  half a second, is in the host.
- **`sim::Simulation` is the game's simulation and the machine that
  steps it at once:** partitions, hand-off, gathering, snapshots and the
  hash are not apart from characters, keys, doors and portals.
- **A mode** (flying, so far) is a field of the simulation's character,
  a change the link names (`Moded`) and an ask of its own (`Mode`) that
  the host checks against the account.
- **What a level is made from is the game's, and kept apart:** a recipe
  is a kind and some numbers that only `host/level.cpp` reads. What
  reads bytes still knows that levels and sites are the two things made
  again on arrival.
- **The stage waits for the game's own answers by name:** a seat knows
  it was put somewhere by finding its character near where it asked,
  and joining and choosing each have their own way of waiting
  for a host that is some way off.

## Portals

- **The camera jumps through a portal when it loses sight of the
  character** through the doorway before its own eye gets there: the
  character turning off along the far side straight after going through,
  as the bot does. It is carried over where it is, which can be inside the
  ground on the far side.
- **A faint seam shows where the two halves of a character in a doorway
  meet,** from the shading either side.
- **Only one doorway at a time is seen through:** the nearest in sight,
  within 100 m. Any other doorway in sight is drawn as a flat panel of the
  sky's colour, and so is a doorway seen through a doorway.
- **What is seen through a doorway is only what is already loaded.** Every
  way out leads to the stone beside its own dungeon, close by, so this does
  not show yet; a portal that leads far would show the land round the
  camera, not round where it leads.
- **Haze through a doorway is measured from the camera carried through,**
  not from the doorway. It makes no difference at the haze's distance.

## Frame rate

- **The world scene keeps the graphics card busy about 11 ms a frame** in
  a 1280x720 window at twice the pixels (2560x1440): about 90 fps, short
  of the 120 Hz screen. The game's own work is about 1 ms of that, and
  presenting frames differently changes nothing. Measured 2026-12-16 on
  the Radeon 8060S, with a Sunshine stream running.
- **Some sessions run at a flat 20 fps for no known reason.** On
  2026-12-16 every session from 21:03 on held exactly 3 ticks a frame,
  inside a dungeon and out; the ones before held a flat 60. Those
  recordings replay at about 90 fps here, over the same stream. Seen in
  bzr too, possibly to do with focus. The readout at the top left of the window now says whether
  a frame waits on the graphics card or on the screen: look there the
  next time.
- **The physics test scene draws its bodies only as the last tick left
  them,** so above 60 fps they move in steps. It is one of the debugging
  scenes; the game's own scenes draw the character between ticks.

## The picture

- **HDR has not been judged by eye.** Built 2026-12-17: with `screen.hdr`
  on and the desktop's HDR on, the screen is sent HDR10, white at 203
  nits times the desktop's white, and told the frame's brightest is the
  white times the headroom SDL says (here 1572 nits). In bzr, KWin dimmed
  white to 0.71 when told a brightest the frame did not reach; bzr's last
  version told the brightest anyway. Compare the interface's white with
  HDR on and off; if HDR's is dimmer, tell the screen the white instead
  (`tell_brightness` in renderer.cpp).
- **Light past white has no chosen look.** Nothing in the world is
  brighter than white yet. `present.slang` bends what would be, channel
  by channel, toward the brightest the screen shows: a stand-in. FSR 3
  gathers frames in a squeezed form of the light, as AMD's HDR input
  asks, so the edges brightened by averaging past white that bzr saw with
  multisampling should not come back; not seen either way.
- **The render scale is set by hand.** Next: time the frame
  on the graphics card and choose the scale from that, with
  `render_scale = 0` meaning so and the default. FSR 4 when AMD ships it
  for Linux.
- **The 8-bit picture is not dithered,** so a smooth gradient could show
  bands. None seen yet.

## Recordings

- **A recording shows the world as it went, from where each player saw
  it to within a tick, and nothing else.** It holds what the client was
  told by its host, which has how every player's camera stood as each
  tick was asked for; nothing of their devices or the interface. Played
  again, each camera is moved between how it stood at the last two
  ticks, so it is a tick behind the frame it was seen in and no finer
  than a 256th of a metre: a fault that needs the camera exactly where
  it was on one frame may not show. The camera's own code is not run
  again, so a mend to it cannot be tried against an old recording. No
  window of the interface that was open is shown, and nothing can be
  done in a replay.
- **Every player's camera is in what every client is told,** so it is in
  every recording, but there is no way yet to choose to see as another
  player does: a replay shows the panes the session had.
- **Played by another build, a recording goes its own way,** as before.
  The readout says how many ticks came out other than as they did, since
  each tick told carries what the simulation came to; and with no window
  the program ends by saying so and failing.
- **A recording is about 9 kB a second of play while the character
  moves** (450 kB for 3000 frames alone in the first dungeon: 90 bytes a
  tick of what the host told and 40 of the camera, most of both the
  names of their fields), where one of device events was next to
  nothing; twenty are kept. On a host some way off that loses some of
  what it sends, every tick told again is kept too: 570 kB for 520
  frames at one in twenty lost. A terser way of writing what goes
  between machines, and packing it, are for later (the user,
  2026-12-19).
- **To be recorded, a client on its own host follows the host's
  simulation** as one on another machine does, so the host makes up what
  it would tell such a client every tick. A tick went from 0.004 ms to
  0.006 ms in the first dungeon.
- **Two players, a camera turned by hand, flying and leaving were played
  back only from made-up device events with no window** (2026-12-19),
  each picture all but the session's. No recording of a session in a
  window has been played.
- **Only the one check plays a recording:** the first dungeon is played
  again from a recording of its own run, which must come out as it went
  and match a picture of its own. Nothing checks one with a host some
  way off, or with more than one player.

## Simulation

- **Flying is a way of getting about while the game is made, and is left
  loose on purpose** (the user, 2026-12-19). It is a mode of the
  character in the simulation: it goes where it is pushed at one speed
  (`sim::kFlySpeed`), through anything, and nothing else about it is
  other than it was. So it takes keys it flies through and goes through
  portals; it stops flying wherever it is, inside the ground or not, going
  as fast as it was; and it is drawn and followed by the camera as any
  character is, which cannot move far enough out to see the whole land
  unless the camera's `farthest` setting is raised.

- **When a site is placed depends on the clock.** The search for the next
  site runs on another thread and is taken up at the first tick after it
  finishes, so the tick a new site appears on, and becomes solid, varies
  from run to run. Clients are told the tick, so they agree with their
  host, and a recording plays as its session went; but the same session
  played twice from the start would not place it at the same tick.
- **Falling more than 0.25 s behind drops the rest.** A frame runs at most
  15 ticks, and time past that is not made up: the world runs slower than
  the clock. Alone that is harmless; shared, a machine behind the others'
  ticks would have to catch up or be put right, and nothing does that yet.
- **Partitions step one after another, on one thread.** Each has what it
  needs to step by itself: its own characters, and the others as they
  stood when the tick began. But the scratch memory the physics engine is
  given is shared, and the ground's shapes are made as they are gathered;
  stepping them on several threads needs scratch memory for each thread.
- **A partition measures heights from the sea,** being a whole column of
  sectors, so the higher the ground the coarser its arithmetic: steps of
  0.24 mm at the 2.7 km the headless check's made-up land stands at,
  against 0.015 mm near the sea. The same inputs there took the walk 67 m
  where they had taken it 71 m, by a ledge cleared or not. Nothing is
  wrong with either; content tuned finely will not behave to the bit the
  same at another height.
- **Nothing in the game makes characters solid to each other.** The
  simulation takes it as a rule with each tick (`sim::Rules`), and only
  the headless check sets it: the host has one player, and gives no rules.
  When they are solid, one stops another and cannot shove it; whether it
  should, or should stand on it, has not been tried by anyone playing.
- **The character sometimes stops dead on the made-up land,** on the
  ground, often going downhill, and stays exactly where it is until it
  jumps. Found 2026-12-18 in the headless check's walk, which it held for
  0.8 s. In a trial of 200 walks of 30 s it happened 4 to 7 times, at each
  of four heights from 174 m to 2,734 m: about once in 15 to 25 minutes of
  walking, and no likelier high up. Not tried on the land of the map or in
  a dungeon, and not looked into.
- **A dungeon that has been gone through stays gone through.** Doors and
  keys are the world's: a door once opened is open to everyone, for good,
  and its key lies there for no one. Nothing shuts a door or puts a key
  back, so the next player finds nothing to do there. Left as it is on
  purpose (2026-12-18): what the game makes of it is for later.
- **A world or a recording kept before 2026-12-18 is not read.** The
  world was text files then and is a store now (the folder `world` where
  things are kept; `ersatsz-store dump` shows it). The old files are left
  where they were and the world begins again; an old recording is refused,
  as is any made before 2026-12-19, when recordings came to hold what the
  host told and nothing of the players' devices.
  Decided so: nothing kept yet matters.
- **A world kept another way than the program keeps one is moved aside,
  not brought over.** There is a number for the way it is kept
  (`world/format`), and when it differs the store is renamed and a new one
  begun. Steps that bring an old world over are for when one matters.
- **A partition is made each time a character comes over a column of
  sectors with none in it,** and dropped when its last character leaves:
  0.04 ms on average and 1.1 ms at worst in the headless check
  (2026-12-18). A character going to and fro over a line makes one each
  time.

## Checks

- **`ersatsz-viewcheck 40` takes 18 s** at `--size 480x270`, and over a minute at
  the default size: over the 10 s limit. It is run by hand, not by
  `build.py check`.
- **`ersatsz-landcheck` takes 6.8 s** of wall time and 15.8 s of processor time.
- **About 1.6 s of the world check is the map checks** (valleys, ground,
  beds, what is stood on), which test terrain code that is parked while
  the land is level.
- **`CHECK_CHECKSUM` (`ed311261c726b2e0`) has only been checked on x86-64
  Linux.**

- **`build.py check` now runs its programs all at once** (debug 3.0 s,
  release 2.5 s, against 9.9 s and 9.1 s one at a time).
- **The render checks are slow on software Vulkan.** With FSR 3 a
  headless run draws its last 8 frames, not one. On llvmpipe here (32
  threads) the seven take 5.6 s together, the doorway alone 5.4 s,
  against 1.1 s on the Radeon (2026-12-17). A machine with fewer threads
  would take longer.

## Packages

- **`build.py package` carries only the fonts' and FidelityFX's
  licences.** SDL, Luau, Jolt, LMDB, the Vulkan Memory Allocator, volk
  and vk-bootstrap are built into the programs too, and their licences ask
  for their notices to go with them.

## Interface

- **A modal window is moved through with the D-pad, not the left stick.**
  The stick is taken while one is open, so the character stops, but it
  moves no focus.
- **The interface's scripts are read from `assets/interface` under the
  folder the game is run from,** as the map is. Run from anywhere else, the
  window shows an error where the readout would be.
- **Text does not wrap.** A line is drawn as given. The settings panel
  shows each setting's help in the lines its help was broken into in the
  code, so a long one makes the panel wider.
- **The settings panel moves every number by a free slider.** A setting
  that is a whole number, such as the most frames a second, moves through
  fractions, and none can be typed exactly. Settings say no step, and the
  panel has no field for a number.
- **The settings panel's arrows write the settings file at each step,**
  where a slider dragged by the mouse writes it once it is let go.

## Luau types

- **A misspelt field is not caught in a table assigned to a variable
  declared earlier** (`props = { widht = 3 }`). Luau lets a table carry
  fields its type does not have; the checker's ExtraField rule refuses them
  where Luau records the type a table is expected to be, which it does for
  arguments, typed locals, returns and nested tables, but not there.
- **Luau refuses a table written in place where an untagged union of
  table types with optional fields is expected:** `{ name = "x" }` for
  `{ name: string? } | { size: number? }`. Fields must match exactly, and
  without a tag Luau cannot tell which table to take the literal's field
  types from, so `name` stays `string`. A union tagged by a field such as
  `kind`, as the settings' types are, works; so does one whose fields are
  not optional.
- **Props types are written out whole, field by field.** Luau checked
  tables given against intersections of table types wrongly (it refused
  ones that fitted), so `ui.luau` repeats the common fields in each.
- **The toolkit's tests (`tests/interface`) are not type-checked,** on
  purpose: they build partial events and reach into node state.
- **A request's fields that are left out are not refused where it is
  asked,** only by the checker: the game takes what is missing as empty,
  nought or false. A name there is no request of, or a field of the wrong
  kind, stops the scripts with an error.
- **The types written for what the client says and what may be asked
  carry no words about each field** (`assets/interface/types/host.luau`):
  those are in `src/interface/facts.h` and `requests.h`.
- **The settings file has no type yet.** A hand-edited settings file is
  checked only by the settings module as it reads it.
- **No editor has been tried.** `assets/interface/.luaurc` and the files
  under `assets/interface/types` are what luau-lsp should read, but that
  is untested.

## Interface text

- **How heavy text looks was judged by eye from one picture**, on one
  screen: 0.1 px of added weight at 10 px to the em, none from 24 px, and
  the coverage adjusted by the text's brightness (overlay.slang's
  `as_usual`). To be looked at again with real interface text.
- **A glyph not made ahead is made on the drawing thread** the first time
  it is drawn, which costs a little time in that frame. Only printable
  ASCII and Latin-1 are made ahead.
- **The first glyph on each page of fields waits for the graphics card to
  go idle,** so that every frame's binding of the pages can change. Once a
  page, at most 8 times a session.
- **Glyphs past 8 pages are not drawn,** with one message. Unlikely with
  one face and Latin text.
- **A glow or a soft shadow reaches only as far as the fields do:** a
  quarter of an em from text smaller than 40 pixels to the em, an eighth
  from display text, which is 5 pixels at 40. A wider glow needs fields
  that reach further, which costs room on the pages.
- **Display text is made on the drawing thread,** none of it ahead, the
  first time each glyph is drawn at 40 pixels to the em or more.

## Not checked since the land was made level

- The buried part of a placed piece showing from under the ground.
- The ground beside a cutting hiding the character on its ramp, with the
  camera off to one side.

## Noted for later

- A tool for looking through a recording (the user, 2026-12-19): follow
  any player in range, pause and run it fast, and move the camera by
  hand if need be. What it needs is in every recording now; nothing of
  it is built.

- Portals you can see through (planned 2026-12-16) will want some effect
  eventually, such as warping, a glow or particles, so that they read as
  something special. None to begin with.
