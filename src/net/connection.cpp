#include "net/connection.h"

#include "net/bytes.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

namespace net {

namespace {

// What a frame is, in its first byte.
constexpr std::uint8_t kCame = 1;
constexpr std::uint8_t kStream = 2;
constexpr std::uint8_t kLoose = 3;
constexpr std::uint8_t kGone = 4;

// A packet's head: what it is, its connection and its number. And the
// bytes kept at its end for sealing it.
constexpr std::size_t kHead = 1 + 8 + 8;
constexpr std::size_t kSeal = 16;
// A frame's own head: of which packets have come, of a piece of the
// stream, and of a loose message.
constexpr std::size_t kCameFrame = 1 + 8 + 8;
constexpr std::size_t kStreamHead = 1 + 8 + 2;
constexpr std::size_t kLooseHead = 1 + 2;
// The most a packet's frames come to.
constexpr std::size_t kMostFrames = kMostDatagram - kHead - kSeal;

// The most packets sent in one tick.
constexpr std::size_t kMostPackets = 16;
// A packet is taken for lost when it has been waited for this many times
// as long as answers take, and so many ticks more; half a second at first,
// when that is not known. Later packets having come says little: what is
// sent in one tick is many packets, and they come as they like.
constexpr double kWaits = 2.0;
constexpr std::uint64_t kWaitsMore = 4;
constexpr std::uint64_t kFirstWait = 30;
// With nothing to send, something is sent this often all the same, so the
// other end knows this one is there: a second.
constexpr std::uint64_t kQuiet = 60;
// A message's length goes before it in the stream. One longer than this is
// no message of ours: sixteen megabytes.
constexpr std::uint32_t kLongestMessage = 16U << 20U;
// The most kept of the stream that has come before what goes before it:
// so many bytes, no further on than that from what has come in order, in
// no more pieces than this. A piece that is not kept is not said to have
// come, so it is sent again.
constexpr std::size_t kMostEarly = 4U << 20U;
constexpr std::size_t kMostEarlyPieces = 8192;
// The most loose messages kept to go, in bytes: about seven packets, so
// that they never take all a tick's packets from the stream.
constexpr std::size_t kMostLoose = 8000;
// The longest a packet is waited for is this many times the usual; and a
// packet taken for lost is remembered for this many ticks, ten seconds, in
// case its answer is only late.
constexpr std::uint64_t kMostPatience = 16;
constexpr std::uint64_t kRemembered = 600;

} // namespace

Connection::Connection(std::uint64_t id) : id_(id) {}

void Connection::send(std::string_view message) {
    Writer length;
    length.u32(static_cast<std::uint32_t>(message.size()));
    out_ += length.take();
    out_ += message;
}

void Connection::send_loose(std::string message) {
    if (message.size() + kLooseHead + kCameFrame > kMostFrames) {
        stats_.dropped += 1;
        return;
    }
    loose_bytes_ += message.size();
    loose_out_.push_back(std::move(message));
    // What has waited longest is the most out of date.
    while (loose_bytes_ > kMostLoose) {
        loose_bytes_ -= loose_out_.front().size();
        loose_out_.pop_front();
        stats_.dropped += 1;
    }
}

std::vector<std::string> Connection::received() {
    return std::exchange(messages_, {});
}

std::vector<std::string> Connection::received_loose() {
    return std::exchange(loose_in_, {});
}

namespace {

// How many packets before the highest that has come are kept track of.
constexpr std::uint64_t kKept = 64;

} // namespace

// Whether a packet has come before.
bool Connection::seen(std::uint64_t number) const {
    if (number >= largest_) {
        return number == largest_;
    }
    const std::uint64_t back = largest_ - number;
    // Too long ago to know: taken to have come.
    return back > kKept || (before_ & (std::uint64_t{1} << (back - 1))) != 0;
}

// A packet that had not come before has, and is said to have.
void Connection::note(std::uint64_t number) {
    if (number > largest_) {
        const std::uint64_t by = number - largest_;
        // The one that was highest is now `by` before the highest.
        before_ = by >= kKept ? 0 : before_ << by;
        if (largest_ != 0 && by <= kKept) {
            before_ |= std::uint64_t{1} << (by - 1);
        }
        largest_ = number;
    } else if (number < largest_ && largest_ - number <= kKept) {
        before_ |= std::uint64_t{1} << (largest_ - number - 1);
    }
}

bool Connection::take(std::string_view datagram, std::uint64_t now) {
    if (datagram.size() < kHead + kSeal) {
        return false;
    }
    Reader head(datagram.substr(1, kHead - 1));
    const std::uint64_t id = head.u64();
    const std::uint64_t number = head.u64();
    if (id != id_ || number == 0) {
        return false;
    }
    // Unsealed before anything is made of it: what is not from the other
    // end is not even counted as having come.
    std::string unsealed;
    std::string_view frames = datagram.substr(kHead, datagram.size() - kHead - kSeal);
    if (keys_) {
        std::optional<std::string> opened =
            unseal(keys_->receiving, number, datagram.substr(0, kHead), datagram.substr(kHead));
        if (!opened) {
            return false;
        }
        unsealed = std::move(*opened);
        frames = unsealed;
    }
    // Unpacked, if it says it is packed: to no more than a packet's frames
    // ever come to, whatever it would unpack to.
    std::string unpacked;
    if (static_cast<Kind>(datagram.front()) == Kind::Packed) {
        std::optional<std::string> plain =
            packer_ ? packer_->unpack(frames, kMostFrames) : std::nullopt;
        if (!plain) {
            return false;
        }
        unpacked = std::move(*plain);
        frames = unpacked;
    }
    if (seen(number)) {
        return true;
    }
    heard_at_ = now;
    stats_.packets_come += 1;
    // Whether all it carried of the stream was kept: if not, it is as if
    // it had not come, and what it carried is sent again.
    bool kept = true;
    if (!frames_came(frames, kept)) {
        return false;
    }
    if (kept) {
        note(number);
    }
    return true;
}

// Takes a packet's frames, and says whether all they carried of the
// stream was kept. False if they are not frames of ours.
bool Connection::frames_came(std::string_view frames, bool& kept) {
    Reader reader(frames);
    // Any packet but one that only says what has come is to be answered.
    while (reader.left() > 0 && reader.good()) {
        const std::uint8_t frame = reader.u8();
        if (frame == kCame) {
            const std::uint64_t largest = reader.u64();
            const std::uint64_t before = reader.u64();
            if (reader.good()) {
                came(largest, before);
            }
        } else if (frame == kStream) {
            const std::uint64_t from = reader.u64();
            const std::string_view bytes = reader.bytes(reader.u16());
            if (reader.good()) {
                kept = stream_came(from, bytes) && kept;
                to_say_ = true;
            }
        } else if (frame == kLoose) {
            const std::string_view bytes = reader.bytes(reader.u16());
            if (reader.good()) {
                loose_in_.emplace_back(bytes);
                to_say_ = true;
            }
        } else if (frame == kGone) {
            goodbye_ = true;
        } else {
            return false;
        }
    }
    return reader.good();
}

// The other end says which packets have come to it: the pieces they
// carried have arrived.
void Connection::came(std::uint64_t largest, std::uint64_t before) {
    if (largest >= next_number_) {
        // No packet of that number has been sent.
        return;
    }
    const auto has = [&](std::uint64_t number) {
        if (number == largest) {
            return true;
        }
        const std::uint64_t back = largest - number;
        return number < largest && back <= 64 && (before & (std::uint64_t{1} << (back - 1))) != 0;
    };
    for (auto sent = flying_.begin(); sent != flying_.end();) {
        if (!has(sent->first)) {
            ++sent;
            continue;
        }
        if (sent->first == largest && heard_at_ >= sent->second.at) {
            // How long the answer took: a running mean, an eighth of each
            // new one. One that took longer than was waited for counts as
            // any other, or the wait would never grow to fit.
            const auto took = static_cast<double>(heard_at_ - sent->second.at);
            took_ = timed_ ? took_ + ((took - took_) / 8.0) : took;
            timed_ = true;
        }
        patience_ = 1;
        for (const Piece& piece : sent->second.pieces) {
            arrived(piece);
        }
        sent = flying_.erase(sent);
    }
}

// A piece of the stream has arrived: what has arrived from the start of
// what is kept is kept no longer.
void Connection::arrived(const Piece& piece) {
    std::uint64_t from = std::max(piece.from, out_from_);
    std::uint64_t to = piece.from + piece.length;
    if (to <= from) {
        return;
    }
    // Joined with any piece it touches.
    auto next = arrived_.lower_bound(from);
    if (next != arrived_.begin() && std::prev(next)->second >= from) {
        --next;
        from = next->first;
    }
    while (next != arrived_.end() && next->first <= to) {
        to = std::max(to, next->second);
        next = arrived_.erase(next);
    }
    arrived_[from] = to;
    const auto first = arrived_.begin();
    if (first->first <= out_from_) {
        out_.erase(0, static_cast<std::size_t>(first->second - out_from_));
        out_from_ = first->second;
        arrived_.erase(first);
    }
}

// The packets that carried pieces and are now taken for lost: their pieces
// go again.
void Connection::find_lost(std::uint64_t now) {
    const std::uint64_t usual =
        timed_ ? static_cast<std::uint64_t>(took_ * kWaits) + kWaitsMore : kFirstWait;
    const std::uint64_t wait = usual * patience_;
    bool any = false;
    for (auto sent = flying_.begin(); sent != flying_.end();) {
        if (sent->second.lost) {
            // Its answer is not coming.
            sent = now >= sent->second.at + kRemembered ? flying_.erase(sent) : std::next(sent);
            continue;
        }
        if (now < sent->second.at + wait) {
            ++sent;
            continue;
        }
        for (const Piece& piece : sent->second.pieces) {
            // Unless it has arrived by another packet since.
            const auto within = arrived_.upper_bound(piece.from);
            const bool has = piece.from + piece.length <= out_from_ ||
                             (within != arrived_.begin() &&
                              std::prev(within)->second >= piece.from + piece.length);
            if (!has) {
                again_.push_back(piece);
            }
        }
        sent->second.lost = true;
        any = true;
        ++sent;
    }
    // Perhaps the answers are only slow: the next are waited for longer.
    if (any) {
        patience_ = std::min(patience_ * 2, kMostPatience);
    }
}

// A piece of the stream has come: what is in order is added to what has
// come, and read as messages; what is ahead of that is kept until what
// goes before it comes. False if it is ahead and there is no room to keep
// it.
bool Connection::stream_came(std::uint64_t from, std::string_view bytes) {
    // Nothing, and what has come already, need no keeping.
    const bool old = from <= in_to_ && in_to_ - from >= bytes.size();
    if (broken_ || bytes.empty() || old) {
        return true;
    }
    if (from > in_to_) {
        const auto held = early_.find(from);
        const std::size_t had = held != early_.end() ? held->second.size() : 0;
        if (bytes.size() <= had) {
            return true;
        }
        if (from - in_to_ > kMostEarly - bytes.size() ||
            early_bytes_ - had + bytes.size() > kMostEarly ||
            (held == early_.end() && early_.size() >= kMostEarlyPieces)) {
            stats_.refused += 1;
            return false;
        }
        // The longer of two from the same place is the one kept.
        early_bytes_ += bytes.size() - had;
        early_[from] = bytes;
        return true;
    }
    in_ += bytes.substr(static_cast<std::size_t>(in_to_ - from));
    in_to_ = from + bytes.size();
    // And any that came early and now follow on.
    while (!early_.empty() && early_.begin()->first <= in_to_) {
        const auto next = early_.begin();
        const std::uint64_t end = next->first + next->second.size();
        if (end > in_to_) {
            in_ += std::string_view(next->second)
                       .substr(static_cast<std::size_t>(in_to_ - next->first));
            in_to_ = end;
        }
        early_bytes_ -= next->second.size();
        early_.erase(next);
    }
    std::size_t at = 0;
    while (in_.size() - at >= 4) {
        Reader length(std::string_view(in_).substr(at, 4));
        const std::uint32_t size = length.u32();
        if (size > kLongestMessage) {
            broken_ = true;
            break;
        }
        if (in_.size() - at - 4 < size) {
            break;
        }
        messages_.emplace_back(in_, at + 4, size);
        at += 4 + size;
    }
    in_.erase(0, at);
    return true;
}

// Puts the loose messages that fit into a packet's frames.
void Connection::put_loose(Writer& frames) {
    while (!loose_out_.empty() &&
           frames.size() + kLooseHead + loose_out_.front().size() <= kMostFrames) {
        frames.u8(kLoose);
        frames.u16(static_cast<std::uint16_t>(loose_out_.front().size()));
        frames.bytes(loose_out_.front());
        loose_bytes_ -= loose_out_.front().size();
        loose_out_.pop_front();
    }
}

// The next piece of the stream to send, no longer than `room`: what is to
// go again first, then what is new. Nothing if there is none.
std::optional<Connection::Piece> Connection::next_piece(std::size_t room) {
    while (!again_.empty()) {
        Piece piece = again_.front();
        again_.pop_front();
        // What has arrived since is left, and what will not fit waits.
        const std::uint64_t skip = piece.from < out_from_ ? out_from_ - piece.from : 0;
        if (skip >= piece.length) {
            continue;
        }
        piece = {.from = piece.from + skip, .length = piece.length - skip};
        if (piece.length > room) {
            again_.push_front({.from = piece.from + room, .length = piece.length - room});
            piece.length = room;
        }
        stats_.sent_again += 1;
        return piece;
    }
    if (out_sent_ >= out_from_ + out_.size()) {
        return std::nullopt;
    }
    const Piece piece{
        .from = out_sent_,
        .length = std::min<std::uint64_t>(room, out_from_ + out_.size() - out_sent_),
    };
    out_sent_ += piece.length;
    return piece;
}

// Puts as much of the stream as fits into a packet's frames, and says
// which pieces those are.
std::vector<Connection::Piece> Connection::put_stream(Writer& frames) {
    std::vector<Piece> pieces;
    while (frames.size() + kStreamHead < kMostFrames) {
        const std::optional<Piece> piece = next_piece(kMostFrames - frames.size() - kStreamHead);
        if (!piece) {
            break;
        }
        frames.u8(kStream);
        frames.u64(piece->from);
        frames.u16(static_cast<std::uint16_t>(piece->length));
        frames.bytes(
            std::string_view(out_).substr(static_cast<std::size_t>(piece->from - out_from_),
                                          static_cast<std::size_t>(piece->length)));
        pieces.push_back(*piece);
    }
    return pieces;
}

// A packet with these frames and the next number: sealed, if there are
// keys, with its head beside.
std::string Connection::packet_of(std::string_view frames) {
    // Packed, if there is something to pack with and it comes out shorter.
    const std::optional<std::string> packed = packer_ ? packer_->pack(frames) : std::nullopt;
    if (packed) {
        frames = *packed;
    }
    Writer head;
    head.u8(static_cast<std::uint8_t>(packed ? Kind::Packed : Kind::Packet));
    head.u64(id_);
    head.u64(next_number_);
    std::string packet = head.take();
    packet += keys_ ? seal(keys_->sending, next_number_, packet, frames)
                    : std::string(frames) + std::string(kSeal, '\0');
    next_number_ += 1;
    return packet;
}

std::string Connection::goodbye() {
    Writer frames;
    frames.u8(kGone);
    return packet_of(frames.take());
}

std::vector<std::string> Connection::packets(std::uint64_t now) {
    find_lost(now);
    std::vector<std::string> packets;
    while (packets.size() < kMostPackets) {
        Writer frames;
        if (largest_ != 0) {
            frames.u8(kCame);
            frames.u64(largest_);
            frames.u64(before_);
        }
        const std::size_t only_came = frames.size();
        put_loose(frames);
        Sent sent{.at = now, .pieces = put_stream(frames)};
        // Worth sending if it carries anything; or says something has
        // come that has not been said; or nothing has gone for a while.
        const bool carries = frames.size() > only_came;
        const bool owed = packets.empty() && (to_say_ || now >= sent_at_ + kQuiet);
        if (!carries && !owed) {
            break;
        }
        if (!sent.pieces.empty()) {
            flying_.emplace(next_number_, std::move(sent));
        }
        to_say_ = false;
        sent_at_ = now;
        packets.push_back(packet_of(frames.take()));
        stats_.packets_sent += 1;
        stats_.bytes_sent += packets.back().size();
        if (!carries) {
            break;
        }
    }
    return packets;
}

} // namespace net
