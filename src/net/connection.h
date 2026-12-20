#pragma once

#include "net/bytes.h"
#include "net/datagrams.h"
#include "net/noise.h"
#include "net/pack.h"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace net {

// How a connection has gone: packets sent and come, bytes sent, pieces of
// the stream sent again, pieces that came too far ahead to be kept, and
// messages that were too big to send loose or came broken.
struct ConnectionStats {
    std::uint64_t packets_sent = 0;
    std::uint64_t packets_come = 0;
    std::uint64_t bytes_sent = 0;
    std::uint64_t sent_again = 0;
    std::uint64_t refused = 0;
    std::uint64_t dropped = 0;
};

// One end of a connection between two machines, over datagrams. It gives
// two ways of sending a message, which is some bytes:
//
//   - in order and never lost: every message sent this way arrives, once,
//     in the order sent, however long that takes. All of them are one
//     stream of bytes, sent a piece at a time and again until the other
//     end says it has them; so a message may be of any length.
//   - loose: a message sent this way goes once, in one packet, and arrives
//     once, or not at all, in any order. For what is soon out of date and
//     is sent again or made up for by whoever sends it. It must fit a
//     packet; and when more wait to go than a few packets hold, the oldest
//     are let go, since the newest are worth more.
//
// A packet is one datagram: which connection it is of, its number, which
// counts up and is never used twice, and then frames, each a piece of the
// stream, a loose message, which packets have come from the other end, or
// a goodbye. Once the two ends have agreed keys (net/noise.h) the frames
// are sealed, with the packet's number and with what goes before them
// beside: nobody else can read a packet, change one, or make one, and one
// that comes twice is taken once. Its last sixteen bytes are the seal.
// With a packer, the frames of a packet go packed where that is shorter,
// and the packet says that they are (net/pack.h).
//
// This does not send or take datagrams itself: it is given what has come
// and gives what is to go, and time is told it, in ticks. Something else
// finds the other end and says which connection a datagram is of
// (net/peer.h).
class Connection {
public:
    explicit Connection(std::uint64_t id);

    [[nodiscard]] std::uint64_t id() const {
        return id_;
    }

    void send(std::string_view message);
    void send_loose(std::string message);
    // Has a packet go at the next chance though there is nothing to send:
    // so that the other end hears from this one.
    void say_something() {
        to_say_ = true;
    }

    // From now on packets are sealed with these keys as they go and
    // unsealed as they come, and one that does not unseal is no packet.
    void seal_with(const Handshake::Keys& keys) {
        keys_ = keys;
    }
    // From now on what a packet carries goes packed, where that makes it
    // shorter, and what comes packed is unpacked: the other end has to
    // have a packer with the same dictionary.
    void pack_with(std::shared_ptr<Packer> packer) {
        packer_ = std::move(packer);
    }
    // A packet that says this end is done with the connection: to be sent
    // as it is, more than once since any may be lost. And whether the
    // other end has said so.
    [[nodiscard]] std::string goodbye();
    [[nodiscard]] bool said_goodbye() const {
        return goodbye_;
    }

    // The messages that have come since last asked: those that come in
    // order, in order; and those sent loose.
    [[nodiscard]] std::vector<std::string> received();
    [[nodiscard]] std::vector<std::string> received_loose();

    // A datagram that has come, said to be a packet of this connection.
    // False if it is not one: not a packet at all, or not sealed by the
    // other end. One that came before is nothing new, and not wrong.
    bool take(std::string_view datagram, std::uint64_t now);

    // The datagrams to send now, whole: what was sent loose, what of the
    // stream is new or lost, and which packets have come. A few at most,
    // so that a great deal waiting goes over several ticks.
    [[nodiscard]] std::vector<std::string> packets(std::uint64_t now);

    // When a packet last came, and whether everything sent in order has
    // been said to have arrived.
    [[nodiscard]] std::uint64_t heard_at() const {
        return heard_at_;
    }
    [[nodiscard]] bool all_arrived() const {
        return out_.empty();
    }
    // How many pieces of the stream are kept that came before what goes
    // before them.
    [[nodiscard]] std::size_t waiting() const {
        return early_.size();
    }
    // Whether what came could not be a stream of messages: the other end
    // is not one of ours, and the connection is done with.
    [[nodiscard]] bool broken() const {
        return broken_;
    }

    [[nodiscard]] const ConnectionStats& stats() const {
        return stats_;
    }

private:
    // Some of the stream: from an offset, so many bytes.
    struct Piece {
        std::uint64_t from = 0;
        std::uint64_t length = 0;
    };
    // A packet sent that carried pieces of the stream, and when; and
    // whether it has been taken for lost, and its pieces sent again. It is
    // remembered a while after that: an answer that comes late still says
    // the pieces arrived, and how long answers take.
    struct Sent {
        std::uint64_t at = 0;
        std::vector<Piece> pieces;
        bool lost = false;
    };

    void came(std::uint64_t largest, std::uint64_t before);
    void arrived(const Piece& piece);
    void find_lost(std::uint64_t now);
    [[nodiscard]] bool frames_came(std::string_view frames, bool& kept);
    [[nodiscard]] bool stream_came(std::uint64_t from, std::string_view bytes);
    [[nodiscard]] bool seen(std::uint64_t number) const;
    void note(std::uint64_t number);
    void put_loose(Writer& frames);
    [[nodiscard]] std::string packet_of(std::string_view frames);
    [[nodiscard]] std::optional<Piece> next_piece(std::size_t room);
    [[nodiscard]] std::vector<Piece> put_stream(Writer& frames);

    std::uint64_t id_;
    // Out. The stream's bytes that have not been said to have arrived,
    // from `out_from_` on; how far it has been sent at all; the pieces
    // that have arrived beyond the first that has not, by where they
    // start; the pieces to send again; and the packets that carried
    // pieces and have not been heard of.
    std::string out_;
    std::uint64_t out_from_ = 0;
    std::uint64_t out_sent_ = 0;
    std::map<std::uint64_t, std::uint64_t> arrived_;
    std::deque<Piece> again_;
    std::map<std::uint64_t, Sent> flying_;
    std::deque<std::string> loose_out_;
    std::size_t loose_bytes_ = 0;
    std::uint64_t next_number_ = 1;
    std::uint64_t sent_at_ = 0;
    // How long the other end's answers have taken, in ticks, once one has
    // come: a packet is waited for some while longer before it is taken
    // for lost.
    double took_ = 0.0;
    bool timed_ = false;
    // How many times as long as that it is waited, which doubles each time
    // a packet is taken for lost and is one again once an answer comes.
    std::uint64_t patience_ = 1;
    // In. The highest packet that has come, and which of the sixty-four
    // before it have; whether that is to be said; the stream's bytes that
    // have come in order and not been read as messages yet, and how far
    // the stream has come in order; and pieces that came before what goes
    // before them.
    std::uint64_t largest_ = 0;
    std::uint64_t before_ = 0;
    bool to_say_ = false;
    std::string in_;
    std::uint64_t in_to_ = 0;
    std::map<std::uint64_t, std::string> early_;
    std::size_t early_bytes_ = 0;
    std::vector<std::string> messages_;
    std::vector<std::string> loose_in_;
    std::uint64_t heard_at_ = 0;
    bool broken_ = false;
    // The keys packets are sealed with, once there are any; and whether
    // the other end has said goodbye.
    std::optional<Handshake::Keys> keys_;
    bool goodbye_ = false;
    // What packs and unpacks what packets carry, if anything does.
    std::shared_ptr<Packer> packer_;
    ConnectionStats stats_;
};

// The first byte of a datagram says what it is.
enum class Kind : std::uint8_t {
    Hello = 1,
    Welcome = 2,
    Refuse = 3,
    Packet = 4,
    Finish = 5,
    // A packet whose frames are packed.
    Packed = 6,
};

} // namespace net
