---
name: play-modes-architecture
description: "2026-12-18: one binary for local, remote, server and split-screen play; the user's answers on characters, hosting, Steam, scale, the store, migrations and secrets; the approved 7-step plan and what is built of it"
metadata:
  type: project
---

On 2026-12-18 the user opened the architecture subproject: local play with
data kept locally, remote play on a server (optional), split screen for N
players in either, one binary for all modes unless there is a good reason
to split. It needs a way to persist data and a way to talk between peers.
Authentication and encryption may be deferred but must not be made hard.
A Windows build probably comes after this subproject.

**The user's decisions (their answers to my questions, 2026-12-18):**
- Local and server characters are separate. A server never accepts
  character or world data from a client. Open: a client on a server also
  keeping its player's data locally, to resume without a server ("a
  database location setting being set or unset").
- Other players can join a player's own game if the player allows it: an
  old-school LAN-style mode that falls out of the architecture. No weight
  on NAT traversal.
- Steam is not assumed; fitting it roughly is a secondary nicety.
- A whole world fits in one process; the simulation must use many cores;
  local memory and clocks may be assumed. A couple dozen players at least.
- Store: if it is a key-value store of our own binary records, use a fast
  key-value store (RocksDB "or something in that general family"), not
  SQLite. Player state is flushed lazily; no waiting on fsync; crash safe
  means recent data may be lost but never corrupted.
- Split screen: generic N (2 or 4, limit later). Players can wander apart.
  Client and server each simulate a set of neighbourhoods based on the
  players resident.
- Old data need not be kept for a while, but how migrations will work
  should be known.
- Secrets stay outside simulated state as long as possible; a server deals
  information out on a need-to-know basis; where the line is, is open. The
  server seeds a client's random numbers periodically so players cannot
  predict ahead.

**The plan (mine; the user approved it 2026-12-18: "Your plan matches my thoughts. Let's get started"):** there is
always a host that owns the world, kept data and store, and the client only
talks to it by messages: in memory for local play, over the network for
remote; server is the same binary with no window. Kept records (versioned,
numbered fields, survive builds) are kept apart from simulation snapshots
(raw, one build only). Store API: ordered keys, atomic batches, prefix
scans, sites keyed by sector. A `Link` interface with an in-memory link
(made-up delay and loss) first; real transport chosen later. Handshake with
a build check, one framing layer, identity given by the host at the
handshake. See [[sim-architecture]], [[world-as-pipeline]],
[[engine-direction]], [[discuss-before-reworking]].

**Added after the user's answers, part of what they approved:** a local
client reads the host's partitions directly and runs no simulation of its
own; only a remote client predicts and rolls back. The host is the only
source of anything unpredictable (inputs, seeds, placed sites, secrets), as
events it stamps with a tick. Identity is a key pair the client keeps.
Transport leans to our own UDP with a Noise handshake, decided at step 6.
Store: I recommended LMDB over RocksDB (write-behind store, so speed is not
the constraint; crash safety without fsync; two C files); the user did not
object, and its flags and Windows behaviour are unchecked. Migrations:
numbered fields, a version per record kind upgraded on read, a store-wide
format number with ordered steps at open, newer stores refused, and until
old data matters a mismatch starts a fresh store.

**Order:** 1 split host from client in process; 2 partitions fixed to
sector columns with hand-off, several characters, inputs per player; 3 the
store, places and players moved onto it; 4 split screen; 5 in-memory link
with delay and rollback; 6 real transport, server mode, joining a player's
game; 7 encryption and accounts.

**Step 1 built 2026-12-18.** `src/game` became
`src/host`: `host::Host` (was `game::Game`) with one client and one player.
`host/link.h` has what is asked (`Input`, `Place`) and told (`Welcome` with
the level and the start, `Placed` a site, `Going` the journey's state), and
`Link`, two queues in memory. The stage owns the host, sends an `Input` and
calls `tick()`, reads `host.partition()` directly, and builds its own lists
of portals and locks and its status lines from what it is told. `Place` is
flying's put-down and go-back; the stage has the host `hear()` at once.
Left while flying, a pending `Place` is kept by the host's destructor.
Committed the same day. Checked against the build before: kept files and pictures identical for
world-scene bot runs and eight replayed recordings; quitting while flying
was not exercised. Not yet done: messages as bytes, more than one client,
the host owned by the program and not the stage.

**Players colliding, decided by the user 2026-12-18:** player characters
collide with each other. Whether that is always on is a gameplay decision
for later (it may be on only in a PVP mode). The one requirement now: the
simulation must be able to turn it on or off within a step, like any other
gameplay logic. My plan for it, which they did not object to: every
character collides against where each other character was at the end of
the last tick, inside a partition and across borders alike (one code path,
up to 0.1 m of overlap each for one tick when running head on; not yet
run). Doorway blocking, standing on or shoving another player: noted by
the user, to be tuned once split screen is playable.

**Step 2 built and committed 2026-12-18.** `sim::Partition` is now
`sim::Simulation`: partitions, one for each column of sectors that has a
character over it, measured from the column's corner at sea level, made
when a character comes over a column and dropped when the last leaves.
(I first made them single sectors, cubes, to keep the arithmetic bit for
bit; the user asked what that implied and chose columns: characters are
seldom stacked, so cubes gain no threads and add borders. They accept
that precision falls with height, and noted rightly that it cannot desync
anything, since every machine measures a column from the same origin.)
Characters have ids (`sim::CharacterId`), are added and removed, and
`step` takes `sim::Inputs` by id and `sim::Rules`. A character that ends
a tick over another column, on foot or by a portal, is handed to that
column's partition at the end of the tick. What changes is the characters
and what has been done to the locks: keys taken and doors opened are the
world's ([[world-is-the-world]]), in the snapshot and the hash, changed as
a tick begins by the characters in id order, kept by the host in
`locks.txt` beside `places.txt` (`world::Unlocked`); a player keeps only
the keys held, and the player file is version 3 with no doors. The ground
follows from where the characters are. `Rules::characters_collide`: each
character comes up against every other as it stood when the tick began,
over its own column or one next to it, through stand-in Jolt characters
with our ids; one stops another and does not shove it (the user: fine for
now, not baked in). Jolt gives virtual characters ids from a global
counter unless told: ours are set, or saved contacts would differ from
run to run. Checked: with cubes, a 30,000-frame bot run of the world
scene matched the old build bit for bit for 10,615 ticks, then differed
only because the bot no longer jumps after a portal (the ground there is
gathered at the end of the tick now); with columns and world locks the
same run and the first dungeon's wander are still bit for bit the same,
and the headless land walk, at 2.7 km up, comes out 67 m not 71 m from
coarser heights. The headless check has two more runs (two together, the
second through the door the first opened; two meeting across a sector
line), and `CHECK_CHECKSUM` is `9fcbd3995e69a6cf`. The host still has one
player and gives no rules. Not done: stepping partitions on several
threads.

**Step 3 built and committed 2026-12-18.** The user said
"Let's start on step 3" after I asked about LMDB by name.
- LMDB 1.0.2 is pinned in `tools/libraries.py` (`vendor/lmdb`, two C files). LMDB
  1.0.0 came out 2026-06-30, later than I knew of; the 0.9 line ends at
  0.9.36 and has another file format. I chose 1.0 so as not to change
  format later, and told the user; they did not object.
- From `lmdb.h` itself: `MDB_NOSYNC` can corrupt the file if the machine
  stops, unless the filesystem keeps writes in order; `MDB_NOMETASYNC`
  keeps the file whole and may undo the last commit. So the store opens
  with `MDB_NOMETASYNC | MDB_NOTLS` and never `MDB_NOSYNC`, and nothing
  that ticks waits because a thread of the store's own does the writing.
  On Windows the file is reserved, not filled, to the map's size (read in
  `mdb.c`, not run).
- `src/store`: `store::Store` (open, `write(Batch)` taken at once and
  written behind, `flush`, `get` and `scan` by prefix, which wait for what
  was given), keys 1 to 500 bytes, map of 64 GiB; `store/dump.h` shows a
  store as text and loads one.
- `src/record` is CBOR (see the decision below): `record::Value` (nothing,
  truth, whole, real of 4 or 8 bytes, text, bytes, list, map by name),
  `record/cbor.h` (our own codec, written deterministically, checked
  against RFC 8949's examples and once against Python's cbor2),
  `record/text.h` (the RFC's diagnostic notation, both ways, exact), and
  `record/fields.h`: a struct lists its fields once in a `describe`
  function, or gives `encode`/`decode` for another shape. `world/encoding.h`
  has those for the world's things.
- `ersatsz-store dump|load|get|put|erase FOLDER ...` (tools/store, not
  shipped) looks into any store and changes it as text.
- The host keeps the world in the folder `world` of where things are kept:
  `world/format` (1), `world/unlocked`, `site/NNNNNNNNNN`,
  `player/NNNNNNNNNN`. A site is written once, when placed. A store of
  another format is renamed `world-format-N` and a new one begun. The text
  formats are gone; a recording (format 3) holds the world as a dump.
  The user: the existing kept data "doesn't matter".
- `ersatsz-storecheck` is in `build.py check` (31 checks, 0.7 s): it also
  stops a copy of itself dead while it writes, and a planted fault that
  wrote a batch key by key was caught every time.
- Checked: a 30,000-frame bot run of the world scene kept in the store
  ends where, and on the picture, the run kept in text files did; the
  world resumes from the store; a recording made by hand from a dump
  replays (no display here, so the client's own recording was not run).
- Not done: reading only the sites near a player; steps that bring an old
  format over; LMDB's licence in the package (with the others, in
  `issues.md`).

**The user's concerns about the format of kept data, 2026-12-18** (said
before the second half of step 3, on seeing my own protobuf-like `record`
encoding): the existing kept data does not matter and need not be brought
over. They are worried that data will not be observable, "a binary blob,
which is the LMDB, and ... binary blobs inside the binary blob"; they want
it thought through "quite deeply": whether to build tooling to convert
text to binary and back, or use "an existing library and format that fits
our needs so we don't need to invent something"; and they expect to need
"Any types" eventually. My recommendation in reply:
CBOR (RFC 8949), self-describing, with field names as text, written by a
small codec of our own for a strict subset, a general value type for Any,
and one tool that dumps and loads the store as text.

**Decided by the user 2026-12-18: "Let's do CBOR."** They had said they
were not against a schema format, since this is "basically a single
writer project" and the schema would always be in the repo; they do not
hate protobuf but find its code generation "kind of gross" and full of
"Googleisms". I set out FlatBuffers, Cap'n Proto, protobuf and Avro as
the schema formats with a text form, and "the C++ struct is the schema"
as a third kind, and recommended CBOR with each struct's fields described
once in C++; they chose that over FlatBuffers. Of the tool that dumps a
store, loads one, and gets or puts one key: "sounds excellent. We should
definitely have that." My choices within it, put to them and not
objected to: our own codec, and field names as text.

**Step 4, split screen: the user's answers, 2026-12-18.**
- Joining: "Players are going to want to play their own character, and
  they will want to drop in and drop out." After pushing a button to join,
  a player selects an existing character or creates a new one, on "a
  character select screen of sorts ... something simple you create with
  our UI framework. It would be a pretty good test of that functionality."
  A character that has already joined cannot be selected, "or at least
  your selection would be rejected and you would be given a chance to
  choose again."
- A brand-new second player comes into the world beside player 1 (my
  recommendation, which they chose); a kept one comes back where they were.
- Not asked, my defaults: every device is its own player and joins with a
  button (Start on a gamepad, Enter on the keyboard); the game still
  starts with one player in, `--player N`'s character, whose devices are
  whichever is used first; two players side by side, more in quarters, as
  a setting; characters are the kept players, shown by number until they
  have names; characters are solid to each other in the host.
- My build order within the step: (a) the host holds several players,
  who join, leave and are listed over the link; (b) the renderer draws
  several panes, each with its own targets and FSR history; (c) the
  client has a seat for each player, routes devices, and has the
  character select.

**Step 4 (a) built and committed 2026-12-18: the host holds
several players.** `host/link.h`: a client's players are in seats (a
number the client picks). Asked: `List`, `Join{seat, character?}` (a
number, or none for a new character; a number nothing is kept under makes
a new one with it), `Leave{seat}`, `Input{seat, input}`, `Place{seat,
feet}`. Told: `World{level}` first, `Characters`, `Welcome{seat, number,
character, start}`, `Refused{seat}`, `Placed{site}`, `Going{seat, ...}`.
`open_world` no longer reads a player: the level is the map's land, the
same for everyone, and `Host` has players join (`Host::Playing`: the kept
player, its journey, seat, sim character, input, bot, site search). A new
character comes in beside whoever has been in longest, or with nobody in
by the old rule; a kept one where it was. The host ticks with characters
solid to each other. The stage still has one seat (`kSeat`), joining
`--player N`. `ersatsz-hostcheck MAP` (17 checks, 0.13 s) is run by
`build.py check` on the small map that step generates
(`build/<config>/map/world.map`), level-only and in a kept world; a
planted fault letting a character be played twice was caught. A one-player
bot run keeps the same world record for record and ends on the same
picture as before. Next: (b) the renderer draws several panes (today one
`Scene`, one set of targets, one FSR context, `followed_` for the screen
and the doorway view); (c) seats in the client, devices, character
select.

**Step 4 (b) built 2026-12-18 (uncommitted when written): the renderer
draws panes.** `render::Picture` is `panes` (each a `Pane`: left, top,
width, height as shares of the picture, and a `Scene`), the overlay, the
render scale and the sharpening, which left `Scene`; `Renderer::draw`
takes a picture; `kMaxPanes` is 4. In `renderer.cpp` each pane has a
`PaneState`: its rectangle, its world's size, its own `Fsr3` (started
when first laid out), its screen and doorway targets and its present
sets; views are numbered `pane * kViewsPerPane + (kScreenView | kDoorwayView)` for the
per-frame globals, sets and `followed_`; `lay_out` makes a pane's images
again when its size or its world's changes; `present.slang` is told the
pane's corner and is drawn once a pane under a scissor. One pane gives
the same pictures as before (all references match, view check clean);
two and four panes were drawn with a temporary switch, validation clean.
The client still draws one pane.

**Step 4 (c) built 2026-12-18 (uncommitted when written, with (b)): seats,
devices and the character select.**
- `client/level_stage.cpp`: `Shared` (host, link, level, portals, locks,
  the piece meshes every seat draws, the `view::LandPool`, the seats), a
  `Seat` per player (camera, devices, flying, its own land round its
  focus, `before_tick`/`after_tick`), and `LevelStage`, which routes
  events by device (`Device`: 0 the keyboard and mouse, a gamepad its SDL
  id plus one), lays the panes out (one; two side by side; quarters) and
  takes what the host tells. `Stage::panes()` replaced `scene()`.
- The first seat has whichever device is first pressed. On a device nobody
  plays with, (until 2026-12-22, when "Add a player" took its place: see [[key-bindings]]) Return or a gamepad's bottom button begins choosing (one
  chooser at a time): `Stage::joining()` gives the interface the facts
  `joining` and `characters`; `Stage::interface_may_take` lets only the
  chooser's device reach the interface meanwhile; the interface asks back
  with `host.request(what, value)` (`interface::Request`), which the client
  gives the stage as `Stage::request` and records in the frame
  (`RecordedFrame::requests`): `join N` (0 a new character) and
  `stay_out`. Holding Backspace or a gamepad's back button a second, or
  (until 2026-12-29) unplugging the gamepad, leaves; the last player cannot.
  Now a player without a gamepad stays, and gets the next one that is used.
- `assets/interface/join_panel.luau` is the window; `main.luau` runs it.
  The start button still opens the settings.
- Mesh sharing (found by a 4.9 GB allocation with four seats): one seat's
  land is about 940 MB of vertices; `view::add_view_meshes`, `LandPool`,
  `add_site_pieces`, `rebuild_land`, `release_land` have seats share the
  piece meshes and any land tile two of them draw.
- A new character is put to the right of, left of or behind the first
  player, clear of other characters (host).
- Checks: `join` and `split` pictures in `build.py check`, replayed from
  recordings `build.py` writes (`RECORDINGS`, `write_recording`); five
  more interface checks of the window. One player is unchanged, record
  for record and picture for picture. Not played by a person: no display.
- Reviewed (`/code-review high`, 15 findings, all real) and fixed the same
  day: a gamepad's back button goes back on release, so holding it only
  leaves; three panes fill the picture (third across the lower half); a
  flying player is put down before they leave; shared land tiles were
  being made twice at start-up (`bring_land`); the recording format is 4
  (requests in each frame); in a level on its own a joiner is put clear of
  the others, a leaver's keys lie again, and being put down with others
  in resets only one's own keys; a kept character that cannot be read is
  refused, not replaced; site searches run one at a time for the whole
  host and are told where everyone is; a leaver's search is not waited
  for; `Store::lost()` has the host give every site of the session again
  after a failed write. The user's answers the same day: flying is
  no-clip, so a flying character is out of the simulation (`host::Lift`,
  put back by `Place`; `Playing::lifted`); the settings panel taking
  every player's input is fine for now. Committed as 7821502. The user
  then played two players (keyboard and gamepad) and said that part is
  checked; three and four are untried.

**Step 5, begun 2026-12-18 ("Let's continue onto step 5").** My split,
told to the user, not yet answered when written:
(a) the host tells a follower every tick exactly; (b) the client looks
ahead of the host and rolls back, over a link with made-up delay and
loss; (c) the stage draws from that, behind an option.
- (a) built (uncommitted when written). `Host::connect()` gives another
  client a link; a player is known by its client and seat. Everything
  that changes the host's simulation between ticks goes through
  `add_character`, `remove_character`, `carry_locks` and
  `hole_new_sites`, which put it down as a `Change` (`Added`, `Removed`,
  `Carried`, `SiteAdded`). A client that asks `Follow` is told `FollowStarted`
  (snapshot, how many sites are in) and then `TickUpdate` each tick (tick,
  changes, inputs, rules, hash). `host::Replica` (host/replica.h) is a
  simulation fed by that alone. `sim::Simulation::placed()` gathers the
  ground again when something is placed, so ground follows from what is
  placed now and where the characters are (before, a site placed near a
  character was there only once it moved a chunk, which a rollback could
  not reproduce). hostcheck has followers, early and late, in every run:
  hash for hash with the host each tick.
- (a) committed as c91a03f. The user then asked for game specifics to
  be flagged where they are mixed into this machinery: see
  [[game-apart-from-netcode]]; the list is in issues.md under "Game
  rules in the machinery".
- (b) built 2026-12-18 (uncommitted when written). New module
  `src/remote`: `Replica` (moved from host; also `ready_for`, `change`,
  `step`, `match`), `Lag` (a link with a made-up way between its ends:
  delay and jitter in ticks, loss of `Input`, `FollowProgress` and `TickUpdate`
  only, seeded; everything else in order) and `Ahead` (two replicas: as
  told, and looked ahead; `hear()` takes ticks in order, compares each
  with its guess and goes back once if any was wrong; `tick(asked by
  seat)` stamps inputs with the tick they are for, sends the last three
  again, sends `FollowProgress{received, predicted}`; it gains or drops ticks from the
  host's `TickUpdate::ticks_early` to stay two ticks ahead of need, and stops
  looking ahead 120 ticks past what was told). Host: `Input::tick`
  (0 is the next tick, as a client in its own program asks), stamped
  inputs kept by tick, late ones merged (`sim::merge_inputs`), none means go
  on as last asked for half a second; `Follow{again}` keeps each
  client's unacknowledged `TickUpdate` and tells them all each tick, and
  drops a client that says nothing for ten seconds. Measured in the
  host check: alone at 3 ticks each way it keeps 5 ahead of the host
  and every one of 240 ticks comes out as looked ahead to, with no
  going back; with another player, jitter 2 and a fifth lost, 61 goings
  back in 600 ticks, never apart from the host.
- (b) committed as d5bfb76.
- (c) built 2026-12-18 (uncommitted when written). `client/host_connection.h` (was `reach.h`):
  `Reach` is the stage's way to its host (`ask`, `told`, `tick(asked by
  seat)`, `simulation()`, `at_once()`, `status()`); `reach_to(host,
  away)` gives `Near` (the host's own simulation, asks heard at once) or
  `Far` (a `remote::Lag` and `remote::Ahead` over `host.connect()`, the
  host ticking as the client does). The stage no longer has the host or
  a link. Joining is answered through what is told (`welcomed`,
  `refused`, `joining_` by seat); a `Seat` tolerates its character not
  being in the simulation (`placing_`, `arrived()`, `unseen_`), and
  `Welcome` says where the character is put (`feet`). Client option
  `--away D,J,L` (ms each way, ms more by chance, percent lost) for
  every dungeon-stage scene; the readout gains a `host:` line. Picture
  check `split_far` replays the two-player recording with `--away
  50,20,5`: three pixels from the near picture. Bot runs with `--away`
  go back constantly (the bot is the host's) and stay validation-clean.
  With the host near, the world run is still the same record for record.
- (c) committed as f999e3e. The user played `--away` with two players at
  a second each way and found it as expected once told that players of
  one client are looked ahead to together (no delay between panes) and
  that 1000 ms each way is past the 120-tick look-ahead limit. They do
  not want a second simulation in one process to show cross-client
  delay: "we'll just start a second client".

**Step 6, begun 2026-12-18.** My split: (a) everything asked and told as
bytes; (b) the transport; (c) a server with no window and a client that
joins one, drawing other clients' characters, noticing clients that go;
(d) a windowed player letting others join.
- (a) built (uncommitted when written). `host/wire.h`: `wire_of(Asked)`,
  `asked_of`, `wire_of(Told)`, and `Reading`, which reads what one
  client is told and makes the level and each site again; each thing is
  a CBOR list of its name and what it holds (`host/kept.h`,
  `sim/encoding.h`; an input is a list of three numbers, a snapshot's body
  is bytes). `host/level.h`: a `Recipe` (kind and numbers) for each
  kind of level, `make_level`; `World` carries the recipe, `Host` takes
  one, every stage's level is made from one, and `kWorldStart` is in
  host.h. `remote::Lag` takes a `Reading` and then carries everything
  as bytes, counting what crossed; `--away` always does. hostcheck:
  the first dungeon played wholly through bytes, a late client begun
  from a snapshot as bytes, and the world's far client through bytes.
- **Transport decided by the user 2026-12-18: our own, over UDP.** They
  had thought about it for ten years and still see no good alternative
  to something like ENet. Two kinds of sending, in order and never lost,
  and may be lost; they know protocols with several queues each ordered
  in itself and said "it doesn't sound like we need that right now".
  Encryption: Noise "sounds good" if still sound; leaving a space to
  add it later is fine; they asked what I think best. I proposed (same
  day, awaiting their answer): QUIC-like packets (connection id, packet
  number that is later the nonce, frames: acks, one reliable byte
  stream, datagrams), plain handshake with a build check now, and at
  step 7 Noise XX with X25519, ChaCha20-Poly1305 and BLAKE2b, sealing
  each packet with its number as the nonce, the server's key trusted on
  first use. 6(a) was not yet committed when written: they answered
  the transport question but did not say to commit.
- (a) committed as 1b6fb8d. The user agreed to the transport as I
  described it ("let's commit and go on as described").
- (b) built 2026-12-18 (uncommitted when written). `src/net`:
  `Datagrams` (send, receive; `Address` is IPv4 and port), `Udp`
  (`open_udp`, `address_of`; POSIX only), `Connection` (one end: `send`
  in order and never lost, as one stream of length-prefixed messages
  sent in pieces and again; `send_loose`; `take(packet, now)`,
  `packets(now)`; acks are the highest packet come and a mask of the 64
  before it; loss by time, 2 x RTT + 4 ticks; 16 packets a tick; packet
  = kind, connection id, number, frames, 16 bytes kept for the seal),
  `Server` and `Client` (`net/peer.h`: hello with protocol 1, a build
  number and a greeting, padded to 64 bytes; welcome with the
  connection id, or a refusal; gone after 600 ticks unheard).
  `ersatsz-netcheck` (in check): a made-up network losing a fifth,
  repeating a tenth, shuffling; a 200 KB message; refusals; going; and
  real loopback sockets. 14 checks, 7 ms.
- (c) to do: glue between `net::Connection` and `host::Link` both ends,
  a server with no window, `--join`, other clients' characters drawn,
  clients that go have their players leave, a build number.
- (b) committed as 81e3a28.
- (c) built 2026-12-18 (uncommitted when written). `remote/carry.h`:
  `Hosting` (a host's end: a `net::Server`, a link from `host.connect()`
  for each connection, `receive()` before the host's tick and `send()`
  after; `TickUpdate` goes loose, all else in order; a connection that goes
  is `host.disconnect(link)`, which has its players leave) and `Joining`
  (a client's end: a `net::Client`, a link, a `host::Reading`); `kBuild`
  and `kPort` 24642. `net::Server` and `Client` have `receive()` and
  `send()` apart. Client: `client/hosts.h` (`level_host`, `world_host`,
  `serve(host, port)`: 60 ticks a second until SIGINT or SIGTERM),
  `Reach` gained `goes_on()` (was `at_once()`), `wait()`, and a third
  kind, `Joined`, which has its own `physics::Runtime`; `Reaching{away,
  open}` replaces the makers' `away`; `make_joined_stage(JoinSetup)`.
  Options `--serve PORT`, `--open PORT`, `--join HOST[:PORT]`;
  `--player` is optional now (a joiner without it is a new character);
  a server keeps in `<own>/world`, as playing alone does (it had `<own>/server` until 2026-12-22: the user wants it flat under the game's folder, and more than one world is the player's to manage with `--keep`; joining keeps nothing of the world). A host claims the world (`files::Claim`, `world/open.lock`) and one that is open is refused; `ersatsz-store` does not claim. The stage draws every character in
  the simulation that is no seat's (`Shared::strangers`). hostcheck:
  two clients and a host joined only by the transport over a made-up
  network losing a tenth; one goes and its player leaves. Run by hand:
  a server and two headless clients on loopback, dungeon and world.
- For my own runs: start a server with `&` directly (not under
  `timeout`, which ignores SIGINT as a background job), keep its pid,
  `kill -INT` that pid; always `--settings - --keep SCRATCH` (the
  server reads the user's settings otherwise); never `pkill` by name.
- The user played (c) the same day: a windowless server and two windowed
  clients over loopback, "everything looks like it worked fine"; they
  have one pair of hands and want a better way to test. At their note,
  `--serve` and `--open` take `[ADDRESS:]PORT` (`client::Listening`,
  `listen_on`; `net::open_udp(Address)`), as `--join` takes
  `HOST[:PORT]`.
- Reviewed again at the user's asking (`/code-review high` over src/net,
  src/remote, src/host and the client's reach, hosts and stage), eight
  findings, all real, fixed 2026-12-18 (uncommitted when written):
  packets taken for lost are remembered ten seconds so a late answer
  counts, and the wait doubles on each loss up to 16 times; loose
  messages waiting are bounded at 8000 bytes, oldest dropped; a
  connection is not there (not in `came()`, nothing sent) until a packet
  of it comes from the hello's address, with up to 256 unshown kept 300
  ticks; both ends say goodbye (`Kind::Bye`, protocol 2), `went()` keeps
  a gone connection readable until asked, and `Hosting` hears the last
  asked before disconnecting; a client takes the welcome from any
  address by its greeting and holds the host to that; the host tells
  again 8 to 40 unsaid ticks a tick in rotation (`tell_again`) and tells
  `FollowStopped` when it gives up, at which `Ahead` asks to follow again;
  `Join` numbers are 1 to 9,999,999,999 and a client has at most 8
  seats, `Place` must be somewhere (`somewhere()`), stamped inputs are
  for at most 600 ticks ahead and 256 waiting; `Reaching::pace` paces a
  windowless game that lets others in; `Joined` sends what was last
  asked before its goodbye. netcheck 19 checks, hostcheck 47.
- The user's notes from playing two clients: players who did not come
  in together are hard to bring together ("something we also need to
  rectify eventually"); and one person cannot test two clients, with a
  client-side bot set aside ("I doubt I could keep up with the bot").
- (c) and the review's fixes committed as cc016a6. The user: who may do
  what (flying on a server) waits for accounts with flags: see
  [[permissions-with-accounts]].

**Step 7, begun 2026-12-18** ("continue on to step 7, which is, I
believe, the encryption step"). My split: (a) sealing; (b) accounts.
- (a) built (uncommitted when written). Monocypher 4.0.3 pinned in
  build.py (`vendor/monocypher`, one C file; CC0 or BSD-2; checked on
  monocypher.org that day: `crypto_aead_init_ietf` and one write is RFC
  8439). `net/noise.h`: `Key`, `KeyPair`, `make_key_pair`, `generate_random_key`,
  `written`/`key_of` (hex), `seal`/`unseal` (ChaCha20-Poly1305, nonce
  four noughts and a 64-bit number), `Handshake` (Noise_XX_25519_
  ChaChaPoly_BLAKE2b, HMAC-BLAKE2b by hand). Checked byte for byte
  against the cacophony library's published vector for that name (three
  messages, the handshake hash, two transport messages); snow's file has
  one too. Protocol 3: hello (160 bytes, carries message 1), welcome
  (message 2), `Kind::Finish` (message 3, resent until the host is
  heard), then packets sealed with the packet number as nonce and the
  17-byte head beside; the goodbye is a frame in a sealed packet; a
  packet is the connection's by its seal, from any address.
  `Server::key_of(id)`, `Client::host_key()`, `Refusal::Stranger` when a
  client told a key meets another. Client app: `kept_keys(file)`
  (hex, owner-only), `identity.key` and `hosts.txt` (trust on first use)
  in the folder `--keep` names or the game's own; a server's `host.key`
  is with its world. netcheck 28 checks.
- (b) accounts, decided by the user 2026-12-18: an account is a
  **username and password**, not a key ("people don't understand PK
  encryption, and I want people to actually be able to log into their
  account from new devices and not copy key files around"), so a
  password hash is needed; an account is made on first connect; a client
  lists and plays only the characters of the account it is connected
  as; several characters to an account (they half thought one, "more
  restrictive than useful"); the store tool changes an account's flags
  and resets its password, "probably all we need for now". The world in
  their game folder may go: "There's no progress worth keeping" (I
  proposed raising the world's format so it is moved aside, not deleting
  it myself). Not built when written.
- The user asked, before committing (a), whether the algorithms are
  good given "recent rumblings" about elliptic curves, and whether a
  better curve or something post-quantum is worth it if it is not "a
  whole bunch of gunky code or libraries". What a search found that day
  (secondary reports, not checked against the originals): an NSA
  advisory of 2026-12-02 whose inventory list flags curves other than
  P-384 and P-521; ePrint 2026/3187, an unreviewed subexponential
  classical ECDLP algorithm whose authors put the crossover far above
  deployed sizes; a Google estimate (March 2026) of under 500,000
  physical qubits for 256-bit ECDLP; RFC 10024 (August 2026) defining
  X25519MLKEM768 for TLS. I recommended keeping X25519 and adding
  ML-KEM-768 beside it in the handshake (a hybrid), as its own piece,
  since passwords will cross this channel; awaiting their answer.
- (a) committed as 7fba340. The user: skip the ML-KEM hybrid "for now and
  just do accounts"; and asked whether the password still crosses the
  channel if the client hashes it first (it does not: the client sends
  a slow hash, which is what I then built).
- (b) built 2026-12-18 (uncommitted when written). `src/account`
  (uses Monocypher): `normalize_name` (3 to 24 of letters, digits, - and _;
  kept in small letters), `make_proof(realm, name, password)` (Argon2id,
  32 MiB, 3 passes, salt = realm + name; done by the client),
  `hash_proof(proof)` (BLAKE2b; what the host keeps), `is_correct_proof`,
  `Account{name, kept, characters, flags}` under `account/NAME`, the
  realm under `world/realm`; world format 2. Host: `connect(trusted)`
  (the first client and `--away`'s are trusted, the transport's are
  not); told `Accounts{kept, realm}` after `World`; asked `Login{name,
  proof}`, told `LoggedIn{name, flags, characters}` or `Denied`; an
  unknown name makes the account; five denials a client; `List` and
  `Join` are the account's characters only, a new character becomes the
  account's; `Lift` and `Place` need the `admin` flag; `kBuild` 2.
  Client: `--login NAME`, password from `ERSATSZ_PASSWORD` or typed
  unseen on the terminal, the proof remembered in `logins.txt` by
  host:port and name; `Reach::may_fly()` and `usual_character()`; a
  joiner with no `--player` plays its account's first character.
  `ersatsz-store account FOLDER [NAME [flag|unflag WORD | password]]`.
  hostcheck 56 checks. No login window yet: the stage needs a first
  seat at once.
- (b) accounts committed as a2cefe3. The user then: taking passwords
  from the environment or the terminal is "a little gunky. we should
  build a UI to log in next. It probably makes sense to have a main menu
  of sorts. Where you can essentially connect to a server Or host a game
  like --open. Things like headless server runs can be left to command
  line arguments like we already have."
- The menu, built 2026-12-18. A window with
  nothing said of what to play begins at `client::MenuStage`
  (`menu_stage.cpp`, `--scene menu` to see it): requests `play`, `host`
  (words: port or address:port), `join_at`/`join_as`/`join_with`
  (words) then `join`, `cancel`, `quit`. `Stage` gained `over()`,
  `menu()` (fact `menu`: told, busy, last address, last name) and
  `request(what, value, text)`; `host.request` takes a third, words;
  recordings are format 5 and the menu is never recorded.
  `assets/interface/main_menu.luau`; `ui.field` has `secret`. Finding a
  host is a tick at a time (`client::Finding`, `find_host`), so the menu
  draws while it connects; `reach_joined` is that in a loop.
  `run()` plays the menu, then `chosen_stage` (`make_world_stage`, with
  `how.open` for hosting, or the joined stage); `joined.txt` keeps the
  last host and name. `ERSATSZ_PASSWORD` and the terminal prompt are
  gone: with no window the password is a line of standard input, and the
  store tool's `password` reads one too. interfacecheck 46 checks; a
  `menu` picture in check.
- The user tried the menu in a window 2026-12-19. Two notes, both
  fixed: a field lost what was typed when the
  focus left it (`ui.field` now keeps it; a toolkit fault, the gallery
  had it too); and nothing said a password was saved ("I wouldn't expect
  people to know that after they've connected once, they can just click
  join with an empty password field"). Now: the password field has a
  hint, `saved`, and nothing more (the user: the hint alone is enough)
  (`ui.field` has `hint`; `Stage::Menu::saved`, `client::login_kept`;
  the menu's fields tell the stage where and as whom as they are
  typed); a password that is typed is the one gone by, and replaces the
  saved one if it is right; a saved one that is refused is forgotten (a
  line `where name -` in logins.txt) and the menu says to type the new
  one.
- The menu's words, the user 2026-12-19: both pages' first field is
  labelled "Address" (not Port, not Host), the lines explaining the
  pages are gone, and a bad address to host on says "That's not a valid
  address." See [[plain-interface-words]]. All of the menu committed
  2026-12-19.

- Accounts per seat and named characters, 2026-12-19, asked for by the
  user after the menu ("the MMORPG model of an account with multiple
  characters... our twist is that you can do co-op on a single
  client"). Their decisions: everyone who plays has an account with a
  list of characters, "full stop", no guests and no characters of
  unsettled ownership; a password always, even alone on one's own
  machine; a character has a name, unique on the host, and the numbers
  are not shown; drop-in is choose an account then choose or make a
  character; "remember me" is a box the player ticks, so a guest need
  not fear the machine's owner; logging in needed a keyboard until
  2026-12-28 (see interface-toolkit). This replaces what the notes above say of
  `--player`, of the menu asking for a name and password, of the
  `saved` hint and of `ui.field`'s `hint` (removed, nothing used it).
  How it is built:
  - Host: `Login{seat,name,proof}` → `LoggedIn{seat,name,flags}` or
    `Denied{seat}`; `List{seat}` → `Characters{seat,...}`, each with a
    `name`; `Join{seat, character?, name}`; `Refused{seat, why}` (words
    `playing`, `name`, `taken`, or empty); `Welcome` has `name`. A
    client keeps a name per seat (`Client::accounts`) and the account's
    record is read each time, since two seats may be the same account's.
    Leaving forgets the seat's account. `Accounts.kept` is told to every
    client, the host's own too; a trusted client still logs in but may
    do everything and is not counted wrong tries. A host with no store
    has no accounts: `Join` with no number is a new unnamed character,
    one with a number is refused. `places::Player::name`;
    `account::normalize_character_name`, `is_same_name`. World store format 3,
    `remote::kBuild` 3. `host::kept_world` (what a recording holds)
    blanks accounts' `kept`, so played again any proof is taken.
  - Client: `user/logins.{h,cpp}`, logins.txt keyed by the host's
    realm (hex), rewritten whole; `client::Who{first, asks, replayed}`
    and `First{login, password, character}`; `Reach::runs_host()` in
    place of `may_fly`/`usual_character`; finding a host no longer logs
    in. `LevelStage` begins with no seat on a keeping host and a
    `Choosing` (pages accounts, login, characters, name; seat reserved;
    proof made on another thread, `proved()` polls each tick); `over()`
    when the first player backs out, and `run()` goes back to the menu.
    Facts `joining` (device, told, page, busy, account, name),
    `accounts`, `characters` (number done played playing name).
    Requests in `Stage::request`'s comment. `--login NAME` and
    `--character NAME` say the first player without asking; `--player`
    is gone. A recording blanks `login_with`; in a replay nothing is
    proved or remembered.
  - Checks: hostcheck 61, interfacecheck 51; the `join` picture is gone
    (a level on its own joins at once). Tried as programs: headless
    world with `--login`, a server and clients over loopback, saved and
    stale saved logins (a scratch helper wrote logins.txt), and the
    window's pages as pictures from made-up recordings, the live path
    with a scratch-only switch that was taken out again. Not tried by
    anyone in a real window when written.

**2026-12-30, no remembered keys:** the user was "skeptical that any of this trust on first use stuff is necessary in this context", after a "Connect anyway" button was built for servers that had been reset. So `hosts.txt`, `identity.key` and `world/host_key` are gone, and each end makes a new key at every start. Passwords depend only on the world's realm. They accepted that someone who redirects traffic could use a login. If it matters later: ship the public keys of our own servers with the game (docs/network.md). Do not bring trust on first use back.
