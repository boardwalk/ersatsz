#include "client/recording.h"
#include "files/files.h"
#include "net/bytes.h"

#include <bit>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace client {

namespace {

constexpr std::string_view kMagic = "ersatsz recording\n";
// Limits how much is lost if the game crashes.
constexpr std::uint64_t kFlushEvery = 60;

} // namespace

bool Recorder::start(const std::filesystem::path& path, std::string_view initial_tape) {
    if (file_.is_open()) {
        file_.close();
    }
    file_.clear();
    frames_ = 0;
    file_.open(path, std::ios::binary | std::ios::trunc);
    if (!file_) {
        return false;
    }
    net::Writer out;
    out.write_counted(initial_tape);
    file_ << kMagic << out.take();
    file_.flush();
    return file_.good();
}

void Recorder::add_frame(const RecordedFrame& frame) {
    if (!file_.is_open()) {
        return;
    }
    net::Writer out;
    out.write_u8(static_cast<std::uint8_t>(frame.marked));
    out.write_u32(frame.ticks);
    out.write_u32(std::bit_cast<std::uint32_t>(frame.seconds));
    out.write_u32(std::bit_cast<std::uint32_t>(frame.tick_fraction));
    out.write_counted(frame.tape);
    file_ << out.take();
    frames_ += 1;
    if (frame.marked || frames_ % kFlushEvery == 0) {
        file_.flush();
    }
}

std::optional<Recording> read_recording(const std::filesystem::path& path) {
    const std::optional<std::string> read = files::read(path);
    if (!read) {
        return std::nullopt;
    }
    const std::string& bytes = *read;
    if (!bytes.starts_with(kMagic)) {
        return std::nullopt;
    }
    net::Reader in(std::string_view(bytes).substr(kMagic.size()));
    Recording recording;
    recording.initial_tape = in.read_counted();
    if (!in.is_valid()) {
        return std::nullopt;
    }
    // Drop a last frame that was only partly written.
    while (in.count_remaining() > 0) {
        RecordedFrame frame;
        frame.marked = in.read_u8() != 0;
        frame.ticks = in.read_u32();
        frame.seconds = std::bit_cast<float>(in.read_u32());
        frame.tick_fraction = std::bit_cast<float>(in.read_u32());
        frame.tape = in.read_counted();
        if (!in.is_valid()) {
            break;
        }
        recording.frames.push_back(std::move(frame));
    }
    return recording;
}

} // namespace client
