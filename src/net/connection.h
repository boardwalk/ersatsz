#pragma once

#include "net/bytes.h"
#include "net/compression.h"
#include "net/noise.h"
#include "timing/tick_rate.h"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace net {

struct ConnectionStats {
    std::uint64_t packets_sent = 0;
    std::uint64_t packets_received = 0;
    std::uint64_t bytes_sent = 0;
    std::uint64_t pieces_resent = 0;
    std::uint64_t pieces_refused = 0;
    std::uint64_t messages_dropped = 0;
};

// The most that the other end may send, in bytes.
struct ReceiveLimits {
    std::uint32_t message = 16U << 20U;
    // For all that arrives before the bytes ahead of it. Also limits how far ahead.
    std::size_t early = 4U << 20U;
};

// One end of a connection. It turns messages into packets and back, and the
// caller sends and receives the packets. docs/network.md explains the format.
class Connection {
public:
    explicit Connection(std::uint32_t id, ReceiveLimits limits = {});

    [[nodiscard]] std::uint32_t get_id() const {
        return id_;
    }

    // Arrives once and in order. The connection breaks if the other end leaves too much
    // unconfirmed.
    void send(std::string_view message);
    // May be lost or arrive out of order. Dropped if it does not fit in a
    // packet, or if many newer ones are waiting when packets are made.
    void send_loose(std::string message);
    // Sends a packet soon, even if it is empty.
    void request_packet() {
        must_reply_ = true;
    }

    void set_tick_rate(timing::TickRate tick_rate) {
        tick_rate_ = tick_rate;
    }
    void set_keys(const Handshake::Keys& keys) {
        keys_ = keys;
    }
    void set_compressor(std::shared_ptr<Compressor> compressor) {
        compressor_ = std::move(compressor);
    }
    // Send several, because any of them may be lost.
    [[nodiscard]] std::string make_goodbye();
    [[nodiscard]] bool has_peer_left() const {
        return peer_left_;
    }

    [[nodiscard]] std::vector<std::string> take_messages();
    [[nodiscard]] std::vector<std::string> take_loose_messages();

    // `now` counts ticks. Returns false if the packet is not from the other end.
    bool receive(std::string_view datagram, std::uint64_t now);
    // The last packet was newer than all before it, so it is not a copy that someone else
    // sent again.
    [[nodiscard]] bool is_last_newest() const {
        return is_last_newest_;
    }

    // Returns a limited number, so large messages take several ticks.
    // `ticks` is how many ticks these packets are for, which allows as many more.
    [[nodiscard]] std::vector<std::string> make_packets(std::uint64_t now, std::uint64_t ticks = 1);

    [[nodiscard]] std::uint64_t get_last_heard() const {
        return last_heard_;
    }
    [[nodiscard]] bool is_all_confirmed() const {
        return unconfirmed_.empty();
    }
    [[nodiscard]] std::size_t count_early_pieces() const {
        return early_pieces_.size();
    }
    // The other end sent something that is not a valid stream.
    [[nodiscard]] bool is_broken() const {
        return broken_;
    }

    [[nodiscard]] const ConnectionStats& get_stats() const {
        return stats_;
    }

private:
    // A range of bytes in the stream.
    struct Piece {
        std::uint64_t start = 0;
        std::uint64_t length = 0;
    };
    struct SentPacket {
        std::uint64_t sent_at = 0;
        std::vector<Piece> pieces;
        // Still kept for a while, in case the acknowledgement is only late.
        bool lost = false;
    };

    void handle_acknowledgement(std::uint64_t newest, std::uint64_t before);
    void confirm_piece(const Piece& piece);
    void resend_lost_pieces(std::uint64_t now);
    // `all_kept` is set to false if a piece could not be kept.
    [[nodiscard]] bool read_frames(std::string_view frames, bool& all_kept);
    // Returns false if there is no room to keep it.
    [[nodiscard]] bool receive_piece(std::uint64_t start, std::string_view bytes);
    // Takes the messages out of `unread_` that are complete.
    void read_messages();
    [[nodiscard]] bool has_received(std::uint64_t number) const;
    void add_received(std::uint64_t number);
    void write_acknowledgements(Writer& frames);
    void write_loose_messages(Writer& frames);
    [[nodiscard]] std::string make_packet(std::string_view frames);
    [[nodiscard]] std::optional<Piece> take_next_piece(std::size_t room);
    [[nodiscard]] std::vector<Piece> write_stream(Writer& frames);

    std::uint32_t id_;
    ReceiveLimits limits_;
    timing::TickRate tick_rate_;
    // The end of the outgoing stream, from the first byte that is not
    // confirmed.
    std::string unconfirmed_;
    std::uint64_t unconfirmed_start_ = 0;
    std::uint64_t stream_sent_ = 0;
    // Confirmed ranges after that byte, as start and end.
    std::map<std::uint64_t, std::uint64_t> confirmed_;
    std::deque<Piece> lost_pieces_;
    std::map<std::uint64_t, SentPacket> sent_packets_;
    std::deque<std::string> loose_outbox_;
    std::size_t loose_outbox_bytes_ = 0;
    std::uint64_t next_number_ = 1;
    std::uint64_t last_sent_ = 0;
    // In ticks, as a running average.
    double round_trip_ = 0.0;
    bool has_round_trip_ = false;
    // Doubles with each loss, and goes back to 1 when an acknowledgement
    // arrives.
    std::uint64_t wait_factor_ = 1;
    std::uint64_t newest_received_ = 0;
    // Includes packets that are not acknowledged.
    std::uint64_t highest_number_ = 0;
    bool is_last_newest_ = false;
    // One bit for each of the 64 packets before the newest.
    std::uint64_t received_before_ = 0;
    // The same two, from before packets that came since the last acknowledgement.
    struct Received {
        std::uint64_t newest = 0;
        std::uint64_t before = 0;
    };
    std::deque<Received> older_received_;
    std::uint64_t newest_reported_ = 0;
    bool must_reply_ = false;
    // Incoming bytes of messages that are not complete yet.
    std::string unread_;
    std::uint64_t stream_received_ = 0;
    // Pieces that arrived before the ones ahead of them, by start.
    std::map<std::uint64_t, std::string> early_pieces_;
    std::size_t early_bytes_ = 0;
    std::vector<std::string> messages_;
    std::vector<std::string> loose_messages_;
    std::uint64_t last_heard_ = 0;
    bool broken_ = false;
    std::optional<Handshake::Keys> keys_;
    bool peer_left_ = false;
    std::shared_ptr<Compressor> compressor_;
    ConnectionStats stats_;
};

// The first byte of every datagram.
enum class DatagramType : std::uint8_t {
    Hello = 1,
    Welcome = 2,
    Refuse = 3,
    Packet = 4,
    Finish = 5,
    CompressedPacket = 6,
};

} // namespace net
