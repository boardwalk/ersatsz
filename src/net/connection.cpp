#include "net/connection.h"

#include "net/bytes.h"
#include "net/datagrams.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

namespace net {

namespace {

constexpr std::uint8_t kAcknowledgementFrame = 1;
constexpr std::uint8_t kStreamFrame = 2;
constexpr std::uint8_t kLooseFrame = 3;
constexpr std::uint8_t kGoodbyeFrame = 4;

constexpr std::size_t kPacketHeaderSize = 1 + 4 + 4;
constexpr std::size_t kSealSize = 16;
constexpr std::size_t kAcknowledgementSize = 1 + 4 + 8;
constexpr std::size_t kStreamHeaderSize = 1 + 8 + 2;
constexpr std::size_t kLooseHeaderSize = 1 + 2;
constexpr std::size_t kMaxFramesSize = kMaxDatagramSize - kPacketHeaderSize - kSealSize;

constexpr std::size_t kMaxPacketsPerTick = 16;
// A packet is lost after this many round trips and some extra time, or after
// the default if no round trip is known.
constexpr double kRoundTripsToWait = 2.0;
constexpr double kExtraSecondsToWait = 4.0 / 60.0;
constexpr double kDefaultWait = 0.5; // seconds
// With nothing to send, send an empty packet this often.
constexpr double kKeepAliveSeconds = 1.0;
constexpr std::size_t kMaxEarlyPieces = 8192;
// For each tick that packets are made for. About seven packets, so that some are left for
// the stream.
constexpr std::size_t kMaxLooseBytes = 8000;
constexpr std::size_t kMaxOlderReceived = 8;
constexpr std::uint64_t kMaxWaitFactor = 16;
// Twice the largest message.
constexpr std::size_t kMaxUnconfirmed = std::size_t{32} << 20U;
// Set in the length of a message in the stream that is compressed as a whole.
constexpr std::uint32_t kCompressedBit = std::uint32_t{1} << 31U;
// Leaves some for saying goodbye.
constexpr std::uint64_t kMaxPacketNumber = 0xFFFF'0000;
// Lost packets are remembered this long.
constexpr double kLostPacketSeconds = 10.0;

} // namespace

Connection::Connection(std::uint32_t id, ReceiveLimits limits) : id_(id), limits_(limits) {}

void Connection::send(std::string_view message) {
    if (broken_) {
        return;
    }
    const std::optional<std::string> compressed =
        compressor_ && message.size() > kMaxFramesSize ? compress_whole(message) : std::nullopt;
    if (compressed) {
        message = *compressed;
    }
    Writer length;
    length.write_u32(static_cast<std::uint32_t>(message.size()) |
                     (compressed ? kCompressedBit : 0U));
    unconfirmed_ += length.take();
    unconfirmed_ += message;
    broken_ = broken_ || unconfirmed_.size() > kMaxUnconfirmed;
}

void Connection::send_loose(std::string message) {
    if (message.size() + kLooseHeaderSize + kAcknowledgementSize > kMaxFramesSize) {
        stats_.messages_dropped += 1;
        return;
    }
    loose_outbox_bytes_ += message.size();
    loose_outbox_.push_back(std::move(message));
}

std::vector<std::string> Connection::take_messages() {
    return std::exchange(messages_, {});
}

std::vector<std::string> Connection::take_loose_messages() {
    return std::exchange(loose_messages_, {});
}

namespace {

constexpr std::uint64_t kReceivedHistory = 64;

} // namespace

bool Connection::has_received(std::uint64_t number) const {
    if (number >= newest_received_) {
        return number == newest_received_;
    }
    const std::uint64_t distance = newest_received_ - number;
    // Packets that are too old to know count as received.
    return distance > kReceivedHistory ||
           (received_before_ & (std::uint64_t{1} << (distance - 1))) != 0;
}

void Connection::add_received(std::uint64_t number) {
    if (number > newest_received_) {
        // The next acknowledgement will not reach back to what was last reported.
        if (number - newest_reported_ > kReceivedHistory && newest_received_ > newest_reported_) {
            older_received_.push_back({.newest = newest_received_, .before = received_before_});
            newest_reported_ = newest_received_;
            if (older_received_.size() > kMaxOlderReceived) {
                older_received_.pop_front();
            }
        }
        const std::uint64_t distance = number - newest_received_;
        received_before_ = distance >= kReceivedHistory ? 0 : received_before_ << distance;
        if (newest_received_ != 0 && distance <= kReceivedHistory) {
            received_before_ |= std::uint64_t{1} << (distance - 1);
        }
        newest_received_ = number;
    } else if (number < newest_received_ && newest_received_ - number <= kReceivedHistory) {
        received_before_ |= std::uint64_t{1} << (newest_received_ - number - 1);
    }
}

bool Connection::receive(std::string_view datagram, std::uint64_t now) {
    if (datagram.size() < kPacketHeaderSize + kSealSize) {
        return false;
    }
    Reader reader(datagram.substr(1, kPacketHeaderSize - 1));
    const std::uint64_t id = reader.read_u32();
    const std::uint64_t number = reader.read_u32();
    if (id != id_ || number == 0) {
        return false;
    }
    std::string frame_bytes;
    std::string_view frames =
        datagram.substr(kPacketHeaderSize, datagram.size() - kPacketHeaderSize - kSealSize);
    if (keys_) {
        std::optional<std::string> unsealed =
            unseal(keys_->receiving, number, datagram.substr(0, kPacketHeaderSize),
                   datagram.substr(kPacketHeaderSize));
        if (!unsealed) {
            return false;
        }
        frame_bytes = std::move(*unsealed);
        frames = frame_bytes;
    }
    std::string decompressed_frames;
    if (static_cast<DatagramType>(datagram.front()) == DatagramType::CompressedPacket) {
        std::optional<std::string> decompressed =
            compressor_ ? compressor_->decompress(frames, kMaxFramesSize) : std::nullopt;
        if (!decompressed) {
            return false;
        }
        decompressed_frames = std::move(*decompressed);
        frames = decompressed_frames;
    }
    is_last_newest_ = number > highest_number_;
    highest_number_ = std::max(highest_number_, number);
    if (has_received(number)) {
        return true;
    }
    last_heard_ = now;
    stats_.packets_received += 1;
    bool all_kept = true;
    const std::size_t loose_before = loose_messages_.size();
    if (!read_frames(frames, all_kept)) {
        return false;
    }
    if (all_kept) {
        add_received(number);
    } else {
        // It is not acknowledged, so its pieces are sent again. Another copy of it may
        // still arrive, so its loose messages count as lost.
        loose_messages_.resize(loose_before);
    }
    return true;
}

bool Connection::read_frames(std::string_view frames, bool& all_kept) {
    Reader reader(frames);
    while (reader.count_remaining() > 0 && reader.is_valid()) {
        const std::uint8_t frame = reader.read_u8();
        if (frame == kAcknowledgementFrame) {
            const std::uint64_t newest = reader.read_u32();
            const std::uint64_t before = reader.read_u64();
            if (reader.is_valid()) {
                handle_acknowledgement(newest, before);
            }
        } else if (frame == kStreamFrame) {
            const std::uint64_t start = reader.read_u64();
            const std::string_view bytes = reader.read_bytes(reader.read_u16());
            if (reader.is_valid()) {
                all_kept = receive_piece(start, bytes) && all_kept;
                must_reply_ = true;
            }
        } else if (frame == kLooseFrame) {
            const std::string_view bytes = reader.read_bytes(reader.read_u16());
            if (reader.is_valid()) {
                loose_messages_.emplace_back(bytes);
                must_reply_ = true;
            }
        } else if (frame == kGoodbyeFrame) {
            peer_left_ = true;
        } else {
            return false;
        }
    }
    return reader.is_valid();
}

void Connection::handle_acknowledgement(std::uint64_t newest, std::uint64_t before) {
    // The other end cannot have received it yet.
    if (newest >= next_number_) {
        return;
    }
    const auto arrived = [&](std::uint64_t number) {
        return number == newest || (before & (std::uint64_t{1} << (newest - number - 1))) != 0;
    };
    // Only those that it can name, since anyone can send many acknowledgements.
    auto sent =
        sent_packets_.lower_bound(newest > kReceivedHistory ? newest - kReceivedHistory : 0);
    while (sent != sent_packets_.end() && sent->first <= newest) {
        if (!arrived(sent->first)) {
            ++sent;
            continue;
        }
        if (sent->first == newest && last_heard_ >= sent->second.sent_at) {
            // Count late ones too, or the wait would never become long enough.
            const auto round_trip = static_cast<double>(last_heard_ - sent->second.sent_at);
            round_trip_ =
                has_round_trip_ ? round_trip_ + ((round_trip - round_trip_) / 8.0) : round_trip;
            has_round_trip_ = true;
        }
        wait_factor_ = 1;
        for (const Piece& piece : sent->second.pieces) {
            confirm_piece(piece);
        }
        sent = sent_packets_.erase(sent);
    }
}

void Connection::confirm_piece(const Piece& piece) {
    std::uint64_t start = std::max(piece.start, unconfirmed_start_);
    std::uint64_t end = piece.start + piece.length;
    if (end <= start) {
        return;
    }
    // Join it to the ranges that it touches.
    auto next = confirmed_.lower_bound(start);
    if (next != confirmed_.begin() && std::prev(next)->second >= start) {
        --next;
        start = next->first;
    }
    while (next != confirmed_.end() && next->first <= end) {
        end = std::max(end, next->second);
        next = confirmed_.erase(next);
    }
    confirmed_[start] = end;
    const auto first = confirmed_.begin();
    if (first->first <= unconfirmed_start_) {
        unconfirmed_.erase(0, static_cast<std::size_t>(first->second - unconfirmed_start_));
        unconfirmed_start_ = first->second;
        confirmed_.erase(first);
    }
}

void Connection::resend_lost_pieces(std::uint64_t now) {
    const std::uint64_t normal_wait =
        has_round_trip_
            ? static_cast<std::uint64_t>(round_trip_ * kRoundTripsToWait) +
                  std::max<std::uint64_t>(tick_rate_.convert_to_ticks(kExtraSecondsToWait), 1)
            : tick_rate_.convert_to_ticks(kDefaultWait);
    const std::uint64_t kept = tick_rate_.convert_to_ticks(kLostPacketSeconds);
    const std::uint64_t wait = normal_wait * wait_factor_;
    bool any_lost = false;
    for (auto sent = sent_packets_.begin(); sent != sent_packets_.end();) {
        if (sent->second.lost) {
            sent = now >= sent->second.sent_at + kept ? sent_packets_.erase(sent) : std::next(sent);
            continue;
        }
        if (now < sent->second.sent_at + wait) {
            ++sent;
            continue;
        }
        for (const Piece& piece : sent->second.pieces) {
            // Another packet may have delivered it since.
            const auto range = confirmed_.upper_bound(piece.start);
            const bool arrived = piece.start + piece.length <= unconfirmed_start_ ||
                                 (range != confirmed_.begin() &&
                                  std::prev(range)->second >= piece.start + piece.length);
            if (!arrived) {
                lost_pieces_.push_back(piece);
            }
        }
        sent->second.lost = true;
        any_lost = any_lost || !sent->second.pieces.empty();
        ++sent;
    }
    // The acknowledgements may only be slow.
    if (any_lost) {
        wait_factor_ = std::min(wait_factor_ * 2, kMaxWaitFactor);
    }
}

bool Connection::receive_piece(std::uint64_t start, std::string_view bytes) {
    const bool already_received =
        start <= stream_received_ && stream_received_ - start >= bytes.size();
    if (broken_ || bytes.empty() || already_received) {
        return true;
    }
    if (start > stream_received_) {
        const auto early = early_pieces_.find(start);
        const std::size_t old_size = early != early_pieces_.end() ? early->second.size() : 0;
        if (bytes.size() <= old_size) {
            return true;
        }
        if (start - stream_received_ > limits_.early - bytes.size() ||
            early_bytes_ - old_size + bytes.size() > limits_.early ||
            (early == early_pieces_.end() && early_pieces_.size() >= kMaxEarlyPieces)) {
            stats_.pieces_refused += 1;
            return false;
        }
        // The longer of two pieces with the same start replaces the other.
        early_bytes_ += bytes.size() - old_size;
        early_pieces_[start] = bytes;
        return true;
    }
    unread_ += bytes.substr(static_cast<std::size_t>(stream_received_ - start));
    stream_received_ = start + bytes.size();
    while (!early_pieces_.empty() && early_pieces_.begin()->first <= stream_received_) {
        const auto next = early_pieces_.begin();
        const std::uint64_t end = next->first + next->second.size();
        if (end > stream_received_) {
            unread_ += std::string_view(next->second)
                           .substr(static_cast<std::size_t>(stream_received_ - next->first));
            stream_received_ = end;
        }
        early_bytes_ -= next->second.size();
        early_pieces_.erase(next);
    }
    read_messages();
    return true;
}

void Connection::read_messages() {
    std::size_t position = 0;
    while (unread_.size() - position >= 4) {
        Reader length(std::string_view(unread_).substr(position, 4));
        const std::uint32_t told = length.read_u32();
        const std::uint32_t size = told & ~kCompressedBit;
        if (size > limits_.message) {
            broken_ = true;
            break;
        }
        if (unread_.size() - position - 4 < size) {
            break;
        }
        std::string message(unread_, position + 4, size);
        if ((told & kCompressedBit) != 0) {
            std::optional<std::string> whole =
                compressor_ ? decompress_whole(message, limits_.message) : std::nullopt;
            if (!whole) {
                broken_ = true;
                break;
            }
            message = std::move(*whole);
        }
        messages_.push_back(std::move(message));
        position += 4 + size;
    }
    unread_.erase(0, position);
}

void Connection::write_acknowledgements(Writer& frames) {
    if (newest_received_ == 0) {
        return;
    }
    older_received_.push_back({.newest = newest_received_, .before = received_before_});
    for (const Received& each : older_received_) {
        frames.write_u8(kAcknowledgementFrame);
        frames.write_u32(static_cast<std::uint32_t>(each.newest));
        frames.write_u64(each.before);
    }
    older_received_.clear();
    newest_reported_ = newest_received_;
}

void Connection::write_loose_messages(Writer& frames) {
    while (!loose_outbox_.empty() &&
           frames.get_size() + kLooseHeaderSize + loose_outbox_.front().size() <= kMaxFramesSize) {
        frames.write_u8(kLooseFrame);
        frames.write_u16(static_cast<std::uint16_t>(loose_outbox_.front().size()));
        frames.write_bytes(loose_outbox_.front());
        loose_outbox_bytes_ -= loose_outbox_.front().size();
        loose_outbox_.pop_front();
    }
}

std::optional<Connection::Piece> Connection::take_next_piece(std::size_t room) {
    while (!lost_pieces_.empty()) {
        Piece piece = lost_pieces_.front();
        lost_pieces_.pop_front();
        // Leave out the part that was confirmed since.
        const std::uint64_t skip =
            piece.start < unconfirmed_start_ ? unconfirmed_start_ - piece.start : 0;
        if (skip >= piece.length) {
            continue;
        }
        piece = {.start = piece.start + skip, .length = piece.length - skip};
        if (piece.length > room) {
            lost_pieces_.push_front({.start = piece.start + room, .length = piece.length - room});
            piece.length = room;
        }
        stats_.pieces_resent += 1;
        return piece;
    }
    if (stream_sent_ >= unconfirmed_start_ + unconfirmed_.size()) {
        return std::nullopt;
    }
    const Piece piece{
        .start = stream_sent_,
        .length =
            std::min<std::uint64_t>(room, unconfirmed_start_ + unconfirmed_.size() - stream_sent_),
    };
    stream_sent_ += piece.length;
    return piece;
}

std::vector<Connection::Piece> Connection::write_stream(Writer& frames) {
    std::vector<Piece> pieces;
    while (frames.get_size() + kStreamHeaderSize < kMaxFramesSize) {
        const std::optional<Piece> piece =
            take_next_piece(kMaxFramesSize - frames.get_size() - kStreamHeaderSize);
        if (!piece) {
            break;
        }
        frames.write_u8(kStreamFrame);
        frames.write_u64(piece->start);
        frames.write_u16(static_cast<std::uint16_t>(piece->length));
        frames.write_bytes(std::string_view(unconfirmed_)
                               .substr(static_cast<std::size_t>(piece->start - unconfirmed_start_),
                                       static_cast<std::size_t>(piece->length)));
        pieces.push_back(*piece);
    }
    return pieces;
}

std::string Connection::make_packet(std::string_view frames) {
    const std::optional<std::string> compressed =
        compressor_ ? compressor_->compress(frames) : std::nullopt;
    if (compressed) {
        frames = *compressed;
    }
    Writer header;
    header.write_u8(static_cast<std::uint8_t>(compressed ? DatagramType::CompressedPacket
                                                         : DatagramType::Packet));
    header.write_u32(id_);
    header.write_u32(static_cast<std::uint32_t>(next_number_));
    std::string packet = header.take();
    packet += keys_ ? seal(keys_->sending, next_number_, packet, frames)
                    : std::string(frames) + std::string(kSealSize, '\0');
    next_number_ += 1;
    return packet;
}

std::string Connection::make_goodbye() {
    Writer frames;
    frames.write_u8(kGoodbyeFrame);
    return make_packet(frames.take());
}

std::vector<std::string> Connection::make_packets(std::uint64_t now, std::uint64_t ticks) {
    // A number may not be used twice, and has only 32 bits in a packet.
    broken_ = broken_ || next_number_ > kMaxPacketNumber;
    if (broken_) {
        return {};
    }
    resend_lost_pieces(now);
    while (loose_outbox_bytes_ > kMaxLooseBytes * ticks) {
        loose_outbox_bytes_ -= loose_outbox_.front().size();
        loose_outbox_.pop_front();
        stats_.messages_dropped += 1;
    }
    const bool is_silent = now >= last_sent_ + tick_rate_.convert_to_ticks(kKeepAliveSeconds);
    std::vector<std::string> packets;
    while (packets.size() < kMaxPacketsPerTick * ticks) {
        Writer frames;
        const bool has_older = !older_received_.empty();
        write_acknowledgements(frames);
        const std::size_t empty_size = frames.get_size();
        write_loose_messages(frames);
        SentPacket sent{.sent_at = now, .pieces = write_stream(frames)};
        const bool has_messages = frames.get_size() > empty_size;
        const bool has_content = has_messages || has_older;
        // Reply, or keep the connection alive.
        const bool is_due = packets.empty() && (must_reply_ || is_silent);
        if (!has_content && !is_due) {
            break;
        }
        // The other end only replies to messages.
        if (has_messages) {
            sent_packets_.emplace(next_number_, std::move(sent));
        }
        must_reply_ = false;
        last_sent_ = now;
        packets.push_back(make_packet(frames.take()));
        stats_.packets_sent += 1;
        stats_.bytes_sent += packets.back().size();
        if (!has_content) {
            break;
        }
    }
    return packets;
}

} // namespace net
