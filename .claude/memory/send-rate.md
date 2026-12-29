---
name: send-rate
description: "2026-12-28: fewer packets from host to client: a send rate saved with the world (20 a second), ticks tell only changed inputs; the user's decisions, what their recordings showed, cameras for replays no longer sent; what is left (client to host)"
metadata:
  type: project
---

The user, 2026-12-27/28, wanted fewer packets, as a start on bandwidth and the CPU that goes with it. They assumed inputs change a couple of times a second.

**What their own recordings showed** (four sessions of 2026-12-27, one player): a button changed in 2 to 3% of ticks, any control but the camera in 24 to 27% (the stick), any input with the camera in 54 to 71%. So sending only on change gives about 1.5 times, not 10 to 60. A tick with nothing to tell was about 210 bytes before compression.

**Decided by the user 2026-12-28:**
- Up to 33 ms more delay on what other players do is acceptable.
- The rate must stay adjustable, like the tick rate, "then we always can reduce the latency later without re-architecting anything".
- Coarser steps of the stick and camera in the input are "off the table for now".
- Other players' cameras for replays are no longer sent: "Let's stop sending other players' cameras. I suppose when we implemented that, I didn't realize how crowds would scale." They had first taken these for the camera inside the input, which the simulation needs and which stays. This reverses their wish of 2026-12-20 for replays through another player's eyes ([[telling-clients-what-they-need]], [[frame-capture]]).

**Built 2026-12-28 (uncommitted when written):**
- A tick still has its own `TickUpdate`. `session::HostTransport::send` lets packets leave only at the host's send rate, by world time, with every tick since. Acknowledgements wait too. `net::Connection::make_packets(now, ticks)` allows 16 packets for each tick covered.
- The rate: `session::kDefaultSendRate` 20, from 5 to 120, `world/send_rate` (world format 39), `game::Host::set_send_rate`, the command `set_send_rate`. Only the host needs it.
- `TickUpdate.inputs` and `rules` have only what differs from the tick before for that client (`Client::told_inputs`); `session::Replica` keeps them, and the predictor reads them there. Empty fields are left out (`add_unless_empty` in record/fields.h), so a quiet tick is about 36 bytes.
- Measured on loopback, a bot playing the dungeon, through a counting relay: to a client 60 to 20 packets a second, 7.4 to 3.5 kB/s alone and 13.0 to 6.9 kB/s with four clients. From a client unchanged: 60 packets a second, 8.5 kB/s.
- Cameras, the same day: the host is never told where a camera is. `LookUpdate`, `TickUpdate.looks` and the server's passing them on are gone. `Look` and `Spot` moved from the game's seam to `src/client/look.h`. A client's tape has its own players' cameras (`Tape::add_looks`, the item `TapeLooks`), also for a game of one's own, and a replay shows only those.
- After that: to a client 2.3 kB/s alone and 3.0 kB/s with four (was 7.4 and 13.0 before any of this), from a client 6.5 kB/s (was 8.5).
- Not measured: how much further ahead a client predicts.

**How to apply:** what is left is in issues.md under "Playing on a remote host": the client's own 60 packets a second, and idle players still at 20. Do not propose coarser inputs. To measure again: a server with `--serve 127.0.0.1:P --scene dungeon --bot`, a Python UDP relay that counts each way, and `--headless --join` clients, all with `--settings - --keep SCRATCH`. See [[sharding]], [[play-modes-architecture]], [[tick-rate]], [[no-data-compatibility]].

**The client's side, 2026-12-29 (NET-14, NET-23, NET-26):** a client sends an input only when it changes, in the packets of three ticks, and a report when a tick arrives or after 0.1 s. The host keeps the last input until half a second without a report. Ids and packet numbers have 4 bytes, and so has a tick's hash. Measured as before: from a client 6.4 to 3.1 kB/s with a bot playing and 1.8 standing still (60 to 32 and 20 packets a second), to a client 2.3 to 1.9 kB/s.
