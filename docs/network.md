# The network

The code in `src/net` connects a host with clients on other machines, over UDP. It moves messages, which are just bytes to it. `src/session/transport.h` puts the session's messages on it.

| File | What it has |
|---|---|
| `datagrams.h`, `udp.h` | Sending and receiving datagrams: the interface, and a UDP socket. |
| `peer.h` | `Server` and `Client`, which find each other and keep connections. |
| `connection.h` | One end of a connection: messages, acknowledgements and resending. |
| `noise.h` | Keys, sealing and the handshake. |
| `compression.h` | Compresses packets. |
| `bytes.h` | Reads and writes integers and bytes. |

Time is counted in ticks, and nothing here reads the clock. Waits are given in seconds, and changed to ticks with the tick rate. A client uses 60 ticks a second until the host has told it the rate, and follows when the rate changes.

## Connecting

It takes three datagrams, which carry the three messages of the handshake:

1. **Hello**, from the client: the protocol, the build, a random hello id and the first message. It is sent again until there is an answer.
2. **Welcome**, from the server: the hello id, the new connection's id and the second message. A server that will not accept the client sends **Refuse** with a reason instead. The same hello always gets the same answer.
3. **Finish**, from the client: the connection's id and the third message. It is sent again until a packet arrives from the server.

Only a client that finishes, from the address where it began, has shown that it receives datagrams there. Before that, the server reports no connection and sends nothing else. A hello is padded to be longer than any answer, so nobody can use a server to flood someone else by forging their address. Unfinished handshakes do not take a client's place, and only a limited number are kept. The server works on only a few in each tick and ignores the rest, because the key work takes much longer than sending a hello. So a flood of them cannot stop the world, but it can keep others from joining.

A connected end may change its address, for example when it moves to another network. The other end follows it, but only for a packet that is newer than all before. So nobody can take a connection over by sending a copy of an old packet.

An end that leaves says so in a few packets. An end that is silent for ten seconds counts as gone.

## Keys

The handshake is the Noise framework's XX pattern (`Noise_XX_25519_ChaChaPoly_BLAKE2b`, revision 34, noiseprotocol.org), using Monocypher.

Each end makes a new key pair when it starts. From the handshake, both get two shared keys, one for each direction. Someone who only listens in cannot get those keys. Both ends must agree on the protocol and the build, or the handshake fails.

Nothing proves to a client which server it talks to. So someone who can redirect a player's traffic could pose as the server and use the login that the player sends. Clients used to remember the key of each server, which did not protect the first visit either, and refused every server that was reset. That was removed on 2026-12-30. If it matters one day, the game can ship with the public keys of our own servers.

After that, every packet is sealed: nobody else can read, change or forge it. A packet belongs to its connection because of its seal, not its address, so an end whose address changes stays connected.

## Packets

A packet is a type, the connection's id and the packet's number, followed by frames and a 16-byte seal. Numbers go up and are never used twice, which the seal depends on. A packet that arrives twice is used once.

| Frame | Contents |
|---|---|
| 1, acknowledgement | The newest packet received, and a bit for each of the 64 before it. |
| 2, stream | A piece of the stream: its start, length and bytes. |
| 3, loose | One loose message. |
| 4, goodbye | Nothing. The other end has left. |

If compression makes the frames shorter, the packet is sent compressed. Packets are too small to compress well alone, so both ends start with the same dictionary of likely bytes. Each packet is compressed on its own, because any of them can be lost.

A message in the stream that needs more than one packet is compressed as a whole instead, before it is cut into pieces, because it has much more in it to refer to. The highest bit of its length says so. Its packets are then hardly compressed any further.

## Messages

- **In order:** all of these form one stream of bytes, with each message's length before it. Pieces are sent again until they are acknowledged, so every message arrives once and in order. A server breaks off with a client that sends a message of more than 64 kB, which the game never does. A client takes up to 16 MB.
- **Loose:** sent once in a single packet. It arrives once or not at all, in any order. If too many are waiting, the oldest are dropped.

## Resending

A packet counts as lost if it is not acknowledged within twice the average round trip and a few ticks. Later packets being acknowledged first does not count, because the packets of one tick often arrive out of order. Each loss doubles the wait, up to a limit, and an acknowledgement resets it.

Lost packets are remembered for a while, because a late acknowledgement still confirms their pieces and corrects the average.

A receiver keeps pieces that arrive early, within limits. A packet with a piece that it could not keep is not acknowledged, so the piece is sent again.
