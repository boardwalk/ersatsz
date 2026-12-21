# Issues

A running list of what is known to be wrong, slow, missing or risky: each
entry is something someone would want put right. Add to it as things are
found; take an entry out when it is fixed, saying so in the commit.

Not here: what was decided and how things work, which the code and the
commits say; what has and has not been tried; and things that might be
worth building, which are in `ideas.md`.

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
- **Someone playing alone cannot go from the keyboard to a gamepad and
  back:** every device is a player of its own, so the other device asks
  to join as a second player. The first player has whichever device is
  used first.
- **Players far apart each cost what one does.** Seats share the land's
  tiles where their cameras draw the same ones, and all share the meshes
  of what is placed; two players side by side cost little more than one,
  but each that goes far off has its own 940 MB of land.
- **One player chooses at a time,** and while the settings are open nobody
  plays: the interface is one for the whole screen, and so is the readout.
  There is nothing drawn for each player in their own part.
- **How the screen is shared out cannot be chosen:** halves side by side
  for two, quarters for four, and of three the third has the whole lower
  half.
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
- **Players strung out across the land are all one client's to
  simulate.** A client holds the columns its players' characters make
  awake, and every column joined to those by others that are awake: two
  players three columns apart are joined, and so is a whole line of
  them, each within three of the next. Keeping a client to its own
  surroundings needs each column to keep copies of what is beside it,
  as was first drawn up; not seen to cost anything yet.
- **A column is sent whole again when anything comes into it from a
  part the client does not hold:** something said to a thing there from
  far off, a character through a portal. Right, and simple, but all
  that is over the column goes for one message.
- **Nothing says anything to a thing far off yet,** so that way across
  is checked only by a character through a portal.
- **A crowd's cameras all go to each of the crowd.** A client is told how
  the player of every character it holds looks at the world, each tick
  it changes, so that a recording can be played from where any of them
  looked: over twenty bytes a tick for each that moves. Nothing plays a
  recording from another player's place yet; when something does, they
  could be told less often than every tick.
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
  (`session::kBuild`). Nothing changes it when the simulation or what is
  sent changes, and nothing compares the maps the two ends have, nor the
  rules of the kinds of thing, which each end reads from its own
  `assets/kinds`: a client with other scripts than its host no longer
  stands as the host does, and nothing says so.
- **When the host is not heard from, the world stops** and only the
  readout says why. A client does not look for the host again.
- **A session played with no window keeps its own time,** since nothing
  else does.
- **A character played on another machine is drawn plainly:** straight
  from where one tick left it to the next, with no shadow under it, and
  it jumps when the client had guessed it wrong.
- **What goes as bytes is not small.** Measured 2026-12-19 through a
  relay, a packet each way each tick: a client sends 242 bytes a tick
  (14.5 kB/s) whatever happens, the last three ticks' inputs as three
  things of 32 bytes, its camera (47 to 57) though it has not moved, how
  far it has got (35), and 53 of the packet's own; a host sends each
  client 178 bytes a tick (10.7 kB/s) for one character moving, and 33
  to 45 more for each other that moves, most of it their camera. Every
  field's name is in everything. A tick is told once unless it is lost
  (it was told seven times over at a tenth of a second there and back).
  Since 2026-12-20 a packet's frames go packed with a dictionary of one
  empty thing of each kind (`net/pack.h`, `session::wire_dictionary`),
  which makes the names cost little: 127 bytes a tick from a client (7.6
  kB/s) and 123 to it (7.4). A dictionary made from real traffic took the
  same sessions to about 94 and 105 bytes a packet when tried by hand,
  but more than a third of that gain was it knowing where those
  sessions' characters stood: with the same traffic moved elsewhere and
  later it is about 113 and 125. What no dictionary shortens is what is
  new each tick: each camera's twelve numbers (over twenty bytes a
  player), the hash (8), the ticks. Still to do: that dictionary, made
  by the build from a session it plays; one thing a tick from a client;
  and two ticks to a packet, whose own 53 bytes are
  now near half of it. Since a client is told only of the part of the
  simulation its players reach, and only the cameras of those in it
  (2026-12-20),
  what a host sends each client no longer grows with the players there
  are when they are apart: 7.7 kB/s with one, 6.7 each with four, 7.1
  each with eight, where four had been 12.5 each. What a client sends is
  134 bytes a tick, seven more than it was.
- **A tick that is lost is a round trip late, and one lost twice, two.**
  The host tells a tick again only when it is overdue. With a fifth of
  everything lost a client falls a second behind at the worst. Telling
  each tick with the one before it would cover one loss at no wait.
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

- **Logging in and naming a character need the keyboard.** A player with
  only a gamepad can choose an account that is remembered here and a
  character it has, and no more: there is no keyboard on the screen.
  The user chose this for a first version (2026-12-19).
- **While someone types who they are, the keyboard is theirs:** a player
  who plays with it stands still until they are done, as with the
  settings panel.
- **Remembering is per machine and for whoever is at it:** an account
  that was remembered is anyone's who sits down there, on that host,
  until its password is changed. It is asked for with a box that starts
  unticked, and nothing forgets one but a password that has stopped
  being right; there is nothing in the window to forget one with.
- **A character's name is two to sixteen letters,** with a space, a
  hyphen or an apostrophe between two of them, and no two on a host are
  the same but for capitals. Only the letters a to z: the names of most
  of the world's people are not names here yet. An account's name is
  shown as it is kept, in small letters.
- **A character cannot be renamed, deleted or given to another
  account,** but by hand with the store tool; and an account has as
  many as it likes.
- **A new account's first character comes into the world where chance
  puts it,** unless someone is already in: see players being hard to
  bring together, under the network.
- **A client whose host has gone stays where it is.** With nothing heard
  from the host it looks ahead for two seconds and then stops, and after
  ten the host is taken for gone: the readout says "host: not heard
  from", and nothing else happens. It is not taken back to the menu, and
  it does not join again when the host can be reached, though the host
  has let its players go by then. Seen 2026-12-19 with a relay that
  passed nothing for 14 s.
- **The menu comes back only from before anyone has joined:** going
  back from saying who the first player is. Once someone is in, leaving
  a game is closing the window. The menu has nothing behind it but the
  sky's colour, and neither has the window that asks who plays first.
- **When playing or hosting cannot begin, the menu says only that it
  could not,** and to look where the game was started for why: a port
  that is taken, for one.
- **What a client sends of a password lets whoever has it log in to that
  host** until the password is changed: it is the password worked on
  slowly with the name, the host's realm and the key the host showed, not
  the password, so it is no use on another host, even one that says the
  same realm, or for another name, and gives the password up only to
  someone who works through guesses as slowly; but it is all the host
  asks for. It is what `logins.txt` keeps of an account that asked to be
  remembered, for the machine's owner alone to read. A way of showing one
  knows it without sending it is for later.
- **An account is the host's key's as well as its world's.** A password
  is worked with the key the host shows (`identity.key`, beside the
  world's folder). A world moved without it, or a host whose key is made
  again, knows nobody's password any more: each has to be given again
  with the store tool.
- **A host that is met for the first time, and is not the host, is told
  it** like the real one: see the transport's first meeting.
- **Someone who keeps guessing at an account keeps its owner waiting.**
  After a second wrong try for an account nothing is looked at for it for
  a second, then two, up to a minute, whoever asks: the owner is told to
  try again in a minute like the guesser. Five wrong tries and a client
  is refused until it comes again; the client in the host's own program
  may try for ever and never waits.
- **Anyone can make an account,** as many as they like, on a host that
  lets clients in.
- **What the store tool changes of an account while a host has the
  world open, the host may write over** when the account next gains a
  character.
- **A character that was named and then backed out of before the host
  answered is made all the same,** and leaves at once: it is the
  account's, and its name is taken.
- **An account that may not fly may not go back to its start either**
  (R, or a gamepad's back button): both are being put somewhere.
- **Following the simulation needs no account,** but a client with no
  player is told nothing of what is in the world: not the simulation,
  not how anyone looks at it, and since 2026-12-20 no site either. It is
  still told the level, which is the land's recipe.
- **A site pops into view two kilometres off.** A client is shown a site
  whole while a character of its players is within 256 m of it (kept to
  384 m), and only what is seen of it from outside, about a twentieth
  of the whole in memory, as far as 2 km (kept to 2.2 km); nothing
  further off, though a tower can be seen from further on high ground.
  The outside is still 5 MB a site, most of it the tower.
- **What a client is shown of the sites is looked at for every site in
  the world** whenever one of its characters has gone eight metres, or
  any site has changed. It wants the same index by area as the search
  for a site does (the first entry of this file).
- **A site through a portal is shown by how far it is, not by what is
  seen.** A portal that led somewhere far off would show a site at its
  far side from outside only, or not at all. The only portals there are
  lead out of a dungeon to its own way out.
- **A client's own simulation makes each site again whenever it comes to
  hold a part the site is over,** and forgets it when it holds none:
  0.2 ms a site, on the main thread. A client's stage makes the same
  dungeon once more to show it.
- **A site is the only kind of thing that can be put on the land.** What
  is placed can be changed and taken away since 2026-12-20, each by its
  own number, and only a rule of the simulation asks for it
  (`sim:world`); but a site can be changed only to another dungeon in
  the same place.
- **A rule can ask for a site only along a character's way.** Since
  2026-12-20 the thing that stands for a site (`assets/kinds/site.luau`)
  sees who goes into its dungeon and who comes out, and asks the world
  for the next site; the host no longer watches where characters are.
  But which sites are a player's, and how far along they are, is still
  kept by the host, so the rule cannot say where the next one goes: it
  says whose way, and the host knows where that has got to. Nothing can
  ask for a site near a place yet.
- **The first sites of a way are placed by the host, with no rule
  asking.** A new character's start is chosen where two sites can be
  placed ahead, before the character is in the simulation, so that they
  are there when the player first looks; and a character that comes in
  with fewer than two ahead has them looked for as it joins.
- **A site's rule looks at everything near it every tick** to find the
  characters, keys and doors among them. For two sites that is about a
  microsecond a simulated tick, too little to show in a local run
  (0.015 ms a tick with the rule or without). It shows on a client some
  way from its host, which simulates about nine ticks for each one it
  is told: 0.125 to 0.133 ms at 80 ms. Every rule that wants only the
  characters pays the same.
- **A site remembers who was in it only while it is awake.** A character
  taken out of a dungeon and put straight at its way out some time
  later, as only an admin can be, counts as having come through.
- **A key that someone holds outlives its lock.** When a site is changed
  or taken away its keys and doors that lie go with it, and a key in a
  character's hand is left: a site made again has locks of the same
  ids, so such a key opens the new door.
- **A journey passes over a site that has been taken away** as if the
  player had been through it, and says nothing of it.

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

## Game rules in the machinery

The user asked on 2026-12-18 for what is specific to the game to be kept
apart from what simulates and replicates, with only a few things assumed
about the game. Since 2026-12-19 the machinery of a session
(`src/session`, and the client's ways to a host and its tape) reads one
thing of the game's, `src/game/seam.h`, and `build.py lint` fails if it
names anything else. These are the places where the line is still not
clean.

- **The player's character and portals are still built into the
  partitions.** Since 2026-12-19 keys, doors and baddies are things with
  rules in scripts (`assets/kinds`), on machinery that knows none of them
  (`sim/things.*`), and the character's rule is apart from the physics
  engine (`sim/character.*` behind `sim/body.h`). But `sim/sim.cpp` still
  makes the character's body, steps it and carries it through portals
  itself, and the character's rule names keys and doors by their kinds. A
  character owns things, by its id, and is not itself among them: it is
  taken out and destroyed by the host, not by a turn.
- **The client's ways to a host and its tape are machinery kept in the
  client's folder** (`client/reach.*`, `client/tape.*`), since they are
  made from what the client is started with.
- **A welcome says which thing in the simulation is the player's, and so
  does being seated:** the game's message and the machinery's each carry
  it. And since a character's id in the simulation is its number
  (2026-12-19), a welcome says that number twice.
- **The game's half of a host is one class** (`game::Host`): accounts,
  who plays as what, journeys and sites, where a new player stands,
  modes, the bot and keeping the world. It is all the game's, but it is
  a great deal in one place.
- **The stage waits for the game's own answers by name:** a seat knows
  it was put somewhere by finding its character near where it asked,
  and joining and choosing each have their own way of waiting for a host
  that is some way off.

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
  next time. Seen again 2026-12-20: two sessions with a bot, begun from
  a shell outside the desktop and so never given the keyboard, each ran
  at 50 ms a frame from first to last on the 120 Hz screen, the main
  thread working 1.2 ms of each and waiting 49.
- **Giving the graphics card a site's meshes takes one frame some 26
  ms.** A site is about 2.4 million corners, 110 MB as the card has
  them. Making them is done aside now, but they are copied into the
  card's memory in one piece as the next frame is drawn
  (`put_meshes` in renderer.cpp; `render.meshes` in the log). To be
  copied over several frames before the site is first drawn, or the
  site made of fewer corners.
- **Every batch of land tiles holds its frame up 5 to 9 ms.** Before
  any mesh is written, the renderer waits until the graphics card has
  finished everything it was given, though tiles that are new are not
  drawn from yet. It happens each time the camera has gone a block
  further. Measured 2026-12-20 in a window.
- **A site is in the simulation some frames before it is seen.** Its
  meshes take about 150 ms to make aside, and until they are made the
  cutting, the rooms and the portals are not drawn or looked into,
  though a character can already fall into them.
- **On the map's land, a tick that brings new ground takes 2 to 9 ms,**
  and the host's cutting the land for a new site 3 to 12. Both are
  inside the simulation's tick, where work cannot be spread by the
  clock. The level land the game uses now does neither.
- **Nothing puts work that matters now before work that can wait.** Work
  aside is done in the order it was asked for, so a site nobody will
  see for a minute is made before tiles under the camera. Not seen to
  matter yet.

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

- **Every player's camera is in what every client is told,** so it is in
  every recording, but there is no way yet to choose to see as another
  player does: a replay shows the panes the session had.
- **A recording is about 9 kB a second of play while the character
  moves** (450 kB for 3000 frames alone in the first dungeon: 90 bytes a
  tick of what the host told and 40 of the camera, most of both the
  names of their fields), where one of device events was next to
  nothing; twenty are kept. On a host some way off that loses some of
  what it sends, every tick told again is kept too: 570 kB for 520
  frames at one in twenty lost. A terser way of writing what goes
  between machines, and packing it, are for later (the user,
  2026-12-19).

## The log

- **A log's last lines are not in its file until later.** The file is
  written as files are, a few thousand bytes at a time, and at once only
  after an error. A host with no window says its address and its key in
  its log, and they are not there to read until much more has been said or
  the host stops (`--log -` shows them); and a program that dies without
  ending loses what it had not yet written.
- **Not everything goes to the log.** SDL still writes what it has to say
  to the terminal; the programs that check and the tools print as they
  did, which is their result.
- **Nothing in the game shows the log.** It is read as a file.

## Simulation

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
- **Characters are solid to each other, and to the things that walk, and
  none can shove another.** Whether one should, or should stand on
  another, has not been tried by anyone playing.
- **Baddies come from one line in the host:** one for each new character,
  a few metres from where it begins on the land (`Host::put_baddie`), to
  show that a scripted thing works. Nothing puts them where a site's
  content would, and a level on its own has none.
- **A thing has one of two bodies or none:** a still box, or one that
  walks, which is a character's capsule moved by the character's own rule
  and no faster than a run. Nothing says how a kind looks either: the
  client draws whatever walks as a red character, with no shadow, and keys
  and doors as it always drew them.
- **How far things are stepped and seen is by whole columns of sectors,**
  not by distance: everything over the nine columns round a character has
  its turn, and a rule may look as far as those reach, 256 m to 512 m. The
  100 m or so that was talked of is not a limit anywhere.
- **Every thing in the world is gone through to draw a frame,** once for
  each pane, to find the keys and doors (`Simulation::things`); and the
  things of nine columns are gone through each tick for each partition, to
  find the still ones. Fine with a few sites; to be found by where they
  are when there are many.
- **The world hears nothing back from the things.** The host speaks to a
  partition (`game::Heard`), and reads what it wants from the simulation;
  there is no message from a thing to the world yet, since nothing needs
  one.
- **The rules of kinds are read from `assets/kinds` under the folder the
  game is run from.** Run from anywhere else there are no keys, doors or
  baddies, and one line on the terminal says so.
- **A thing that some turn changes every tick shuts out the turns after
  it.** A thing is changed by one turn in a tick, the first in the order
  they are taken (`sim/thing.h`), and a turn that comes after and would
  change it comes to nothing, all of it. That is what keeps two from
  having the same coins. But a thing whose own rule sets something on it
  each tick is then never changed by a character, whose turn is after the
  things'. Knowing what each turn read, and failing it only if that has
  changed, would put it right.
- **A thing that is held has no turn and hears nothing.** What is said to
  it goes unheard. Nothing held has anything to do yet.
- **The bot starts its way again when its player comes back.** Its way is
  the places of each site not yet done, from the first (`world::Journey`),
  and it goes straight for that one from wherever the character was
  kept: from inside a dungeon, that is into a wall, where it stays. Seen
  2026-12-19 reopening a kept world with `--bot`; in one unbroken session
  it went through three sites.
- **A key held by a character that is away is out of the world.** In a
  kept world the door it opens stays shut for everyone until its holder is
  back. A level on its own gives a leaver's keys back; a kept world does
  not, as it never did.
- **A column that has gone to rest stays in the host's memory until the
  host stops** (`game::Shelf`), beside its record in the store. It is not
  in the simulation, hashed or sent, but a host that runs long with
  players going far holds every column they have been near. Letting one
  go once the store has it needs the store to say that a batch was
  written, which it does not yet.
- **A column's record is read as the column wakes, inside the tick,** and
  reading the store waits for whatever is still being written to it. Not
  seen to take long yet. The way out is to tell ahead which columns will
  be wanted: a column wakes a sector away from the nearest character, so
  the columns just beyond those that are awake, the way a character is
  heading, can be read aside (`work::aside`) before they are needed. A
  column then wakes on the same tick as it does now, with what was read
  ahead, and the tick reads the store itself, waiting, only for one that
  was not foreseen: through a portal, or as a player comes in.
- **A column whose record cannot be read wakes with nothing,** with a line
  on the terminal, and is kept over as it then stands.
- **What is said to a thing at rest goes unheard,** and nothing tells the
  sender. Only the world, speaking to a partition by its place, wakes
  one.
- **The character sometimes stops dead on the made-up land,** on the
  ground, often going downhill, and stays exactly where it is until it
  jumps. Found 2026-12-18 in the headless check's walk, which it held for
  0.8 s. In a trial of 200 walks of 30 s it happened 4 to 7 times, at each
  of four heights from 174 m to 2,734 m: about once in 15 to 25 minutes of
  walking, and no likelier high up. Not tried on the land of the map or in
  a dungeon, and not looked into.
- **A world kept another way than the program keeps one is moved aside,
  not brought over.** There is a number for the way it is kept
  (`world/format`), and when it differs the store is renamed and a new one
  begun. Steps that bring an old world over are for when one matters.

## Checks

- **`ersatsz-viewcheck 40` takes 18 s** at `--size 480x270`, and over a minute at
  the default size: over the 10 s limit. It is run by hand, not by
  `build.py check`.
- **The simulation's checksum (`CHECK_CHECKSUM`) has only been checked on
  x86-64 Linux.**
- **The render checks are slow on software Vulkan.** With FSR 3 a
  headless run draws its last 8 frames, not one. On llvmpipe here (32
  threads) the seven take 5.6 s together, the doorway alone 5.4 s,
  against 1.1 s on the Radeon (2026-12-17). A machine with fewer threads
  would take longer.

## Packages

- **`build.py package` carries only the fonts' and FidelityFX's
  licences.** SDL, Luau, Jolt, LMDB, Zstandard, the Vulkan Memory Allocator, volk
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

- **The scripts of kinds are not checked at all** (`assets/kinds`): no
  types are written for a thing or for the simulation as a script sees
  them, and `ersatsz-luaucheck` does not read them. A mistake shows as a
  line on the terminal when the script runs.
- **A request's fields that are left out are not refused where it is
  asked,** only by the checker: the game takes what is missing as empty,
  nought or false. A name there is no request of, or a field of the wrong
  kind, stops the scripts with an error.
- **The types written for what the client says and what may be asked
  carry no words about each field** (`assets/interface/types/host.luau`):
  those are in `src/interface/facts.h` and `requests.h`.
- **The settings file has no type yet.** A hand-edited settings file is
  checked only by the settings module as it reads it.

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
