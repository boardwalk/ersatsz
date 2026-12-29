# Sessions: a host and its clients

The code in `src/session` runs the simulation on a host, and keeps the clients' own simulations in step with it. It does not know the rules of the game. It uses only `src/game/seam.h` and the two headers named there, and `build.py lint` checks that.

## The parts

| Class | What it does |
|---|---|
| `Server` | The host's side: its clients, their seated players, and the ticks. |
| `Game` | What a server needs from the game. `game::Host` implements it. |
| `Link` | Two queues of messages, one each way, between a host and one client. |
| `Replica` | A client's simulation, changed only by what the host sends. |
| `Predictor` | A client's simulation that runs ahead of the host, so that players see their input at once. |
| `HostTransport`, `ClientTransport` | Carry links over the network. |
| `LaggedLink` | Simulates a slow and lossy network between two ends of a link. |

A client may have several players on one machine. Each has a seat, which is a number that the client chooses.

A client in the host's own program uses the same messages as any other, but may draw straight from the host's simulation.

## Following

A client that needs its own simulation sends `Follow`. The host answers with `FollowStarted`, which has the current state, and then sends a `TickUpdate` for every tick.

A client only holds some parts of the simulation: those that its players' characters, and whatever is near them, can affect in a tick. In those parts it computes exactly what the host does. A client without players holds nothing.

A `TickUpdate` covers only the parts that the client holds. It is applied in this order:

1. `dropped_parts`: drop the parts that the client no longer holds.
2. `changes`: apply what was done since the last tick. First come changes to parts that the client held and still holds, then what the game itself adds for the parts now held, such as places. It may also tell clients of places that they will need soon (`PlaceComing`), which changes nothing in the simulation. If a change switches to scripts that the client does not have yet, the tick waits until they come.
3. `full_parts`: replace these parts completely. They are new to the client, or a change to them also involved a part that it does not hold.
4. `empty_parts`: start holding these parts, which have nothing in them yet.
5. `start_changes`: apply what the host changed as the tick began, such as columns that woke and ids that were granted.
6. Step the simulation with `inputs` and `rules`. The update has only the inputs and rules that differ from the tick before, and the client keeps the rest (`Replica`). A character that comes into the client's parts is told whole.
7. `full_parts_after`: replace these parts, because something entered them from a part that the client does not hold.
8. Compare with `hash`, which covers the parts held. A difference is always a bug.

Cameras are not part of the simulation, and the host is never told where they are. Only the camera's direction is, as part of a player's input. A client records its own players' cameras for its replays (`client::Tape`), so a recording cannot be replayed from another player's point of view.

Fields with nothing in them are left out, so a tick in which nothing changes is its number and its hash: about 36 bytes before compression.

## How often the host sends

Every tick still has its own `TickUpdate`, but packets leave for each client only 20 times a second (`session::kDefaultSendRate`), with all the ticks since the last ones. At 60 ticks a second, three ticks share a packet. Clients take turns, so that the work is spread over the ticks.

- A client's own characters feel the same, because it predicts them. It hears what others do up to one interval later, 33 ms at the usual rates, and corrects a wrong guess over that many more ticks.
- The rate is saved with the world (`world/send_rate`), and an admin changes it while the world runs with the command `set_send_rate` ([commands.md](commands.md)). Clients need not be told. At the tick rate or above, packets leave every tick.
- Acknowledgements and resent pieces wait for the same moment (`HostTransport::send`). So the round trip that each end measures includes the wait.
- Clients do not wait for a moment like this, because an input must arrive before its tick.

## Requests from strangers

Anyone can connect to a server, and some requests are slow, such as one that creates an account. So the server handles only two requests of each client in a tick, and the rest later (`Server::receive_from`). A client with more than 1,000 waiting is disconnected. Inputs and reports are always handled, and the host's own client has no limit.

## Crowds

Clients that held the same parts in the last tick, and hold the same now, need the same `TickUpdate`. They share one (`SharedUpdate`), which is worked out once and turned into bytes once. What the clients of a group have been told follows from the parts alone, so the host remembers the inputs of the last tick only once for everyone. A client that has something of its own to hear, such as a new place, gets a copy with that added. The number of ticks that a client is ahead goes into a small message of its own (`Lead`).

Compressing and sealing are still done for each client, since each has its own key.

## Lost messages

`Input`, `FollowProgress` and `TickUpdate` can be lost or arrive out of order, because each is soon out of date. Everything else arrives, in order.

- Clients send an input only when it changes, in the packets of three ticks in case one is lost. The host keeps using it until it gets another.
- Clients report the ticks they have in `FollowProgress`, with their current input, whenever a tick arrives and at least ten times a second. The host lets go of all controls after half a second without a report. The host sends a tick again if the report takes longer than the round trip it has measured and the time a tick may wait for its packet, with a little to spare. So when nothing is lost, every tick is sent once.
- The measured round trip rises to a slower reply at once, and falls slowly.
- If a client has been silent for a while, only its oldest missing tick is sent again, so that a broken connection is not flooded.
- After ten seconds of missing ticks, the host sends `FollowStopped`. The client then asks to follow again, and starts from the current state.

## Prediction

The predictor holds two replicas. The confirmed one has only ticks that the host sent. The predicted one is ahead of the host, and is the one to draw.

The client sends the input for each tick before the host reaches that tick, and steps its predicted simulation at once. It assumes that other characters keep doing what they last did, and that nothing else happens. The host never goes back.

The client keeps the hash of each tick that it predicts, and compares it with the hash in the host's update. If they differ, or the update has changes, it copies the confirmed simulation and steps every tick since then again. It does not compare the inputs, because a wrong guess often changes nothing: another player's camera turns all the time, but matters only while it steers them. If a wrong guess matters only later, the hash of that later tick differs.

So a client on the same machine as the host goes back too, by the few ticks that it is ahead. It happens whenever the host tells it something new, such as the parts that come into reach when its player crosses the border of a column, and usually changes nothing that anyone sees. The readout therefore only counts wrong guesses, where the host did nothing but use other inputs than the client expected.

The host reports in `ticks_early` how far ahead the client was. The client steps extra ticks if that is too little, and skips one if it has been more than enough for a while. If the host is silent for two seconds, the client stops and waits.

An input that arrives after its tick is used in the next one. If no input arrives, the character repeats its last one for half a second.

## Bytes

Each message is written as its name and its fields, in CBOR. Both ends must be the same build, so there is no support for older formats. Packets are compressed with a dictionary made from one empty message of each type, so it is always up to date.

Levels and places are not sent whole. The client rebuilds them from their recipes (`game::MessageRestorer`).
