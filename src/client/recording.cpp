#include "client/recording.h"
#include "files/files.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <string_view>
#include <system_error>

namespace client {

namespace {

static_assert(std::endian::native == std::endian::little,
              "recordings are written as the machine holds numbers, which is little-endian");

constexpr std::string_view kMagic = "ersatsz recording 19\n";
// Limits how much is lost if the game crashes.
constexpr std::uint64_t kFlushEvery = 60;

class Writer {
public:
    template <typename T> void put(T value) {
        std::array<char, sizeof(T)> bytes{};
        std::memcpy(bytes.data(), &value, sizeof(T));
        bytes_.append(bytes.data(), bytes.size());
    }
    void put_text(std::string_view text) {
        put(static_cast<std::uint32_t>(text.size()));
        bytes_.append(text);
    }
    [[nodiscard]] const std::string& get_bytes() const {
        return bytes_;
    }

private:
    std::string bytes_;
};

// Reads past the end return empty values and set truncated_.
class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}
    template <typename T> T take() {
        if (bytes_.size() < sizeof(T)) {
            truncated_ = true;
            bytes_ = {};
            return T{};
        }
        std::array<char, sizeof(T)> bytes{};
        std::copy_n(bytes_.begin(), sizeof(T), bytes.begin());
        bytes_.remove_prefix(sizeof(T));
        return std::bit_cast<T>(bytes);
    }
    std::string take_text() {
        const auto size = take<std::uint32_t>();
        if (bytes_.size() < size) {
            truncated_ = true;
            bytes_ = {};
            return {};
        }
        std::string text(bytes_.substr(0, size));
        bytes_.remove_prefix(size);
        return text;
    }
    [[nodiscard]] bool is_empty() const {
        return bytes_.empty();
    }
    [[nodiscard]] bool is_truncated() const {
        return truncated_;
    }

private:
    std::string_view bytes_;
    bool truncated_ = false;
};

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
    Writer out;
    out.put_text(initial_tape);
    file_ << kMagic << out.get_bytes();
    file_.flush();
    return file_.good();
}

void Recorder::add_frame(const RecordedFrame& frame) {
    if (!file_.is_open()) {
        return;
    }
    Writer out;
    out.put(static_cast<std::uint8_t>(frame.marked));
    out.put(frame.ticks);
    out.put(frame.seconds);
    out.put(frame.tick_fraction);
    out.put_text(frame.tape);
    file_ << out.get_bytes();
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
    Reader in(std::string_view(bytes).substr(kMagic.size()));
    Recording recording;
    recording.initial_tape = in.take_text();
    if (in.is_truncated()) {
        return std::nullopt;
    }
    // Drop a last frame that was only partly written.
    while (!in.is_empty()) {
        RecordedFrame frame;
        frame.marked = in.take<std::uint8_t>() != 0;
        frame.ticks = in.take<std::uint32_t>();
        frame.seconds = in.take<float>();
        frame.tick_fraction = in.take<float>();
        frame.tape = in.take_text();
        if (in.is_truncated()) {
            break;
        }
        recording.frames.push_back(std::move(frame));
    }
    return recording;
}

} // namespace client
