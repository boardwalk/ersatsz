#include "client/recording.h"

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

constexpr std::string_view kMagic = "ersatsz recording 6\n";
// Written out at least this often, in frames, so that little is lost if the
// game stops without warning.
constexpr std::uint64_t kFlushEvery = 60;

// Builds up what is written.
class Out {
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
    [[nodiscard]] const std::string& bytes() const {
        return bytes_;
    }

private:
    std::string bytes_;
};

// Takes apart what was read. Once anything is missing, it is short, and
// everything after reads as nothing.
class In {
public:
    explicit In(std::string_view bytes) : bytes_(bytes) {}
    template <typename T> T take() {
        if (bytes_.size() < sizeof(T)) {
            short_ = true;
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
            short_ = true;
            bytes_ = {};
            return {};
        }
        std::string text(bytes_.substr(0, size));
        bytes_.remove_prefix(size);
        return text;
    }
    [[nodiscard]] bool done() const {
        return bytes_.empty();
    }
    [[nodiscard]] bool short_of() const {
        return short_;
    }

private:
    std::string_view bytes_;
    bool short_ = false;
};

void put_position(Out& out, const world::Position& position) {
    out.put(position.sector.x);
    out.put(position.sector.y);
    out.put(position.sector.z);
    out.put(position.offset.x);
    out.put(position.offset.y);
    out.put(position.offset.z);
}

world::Position take_position(In& in) {
    world::Position position;
    position.sector.x = in.take<std::int32_t>();
    position.sector.y = in.take<std::int32_t>();
    position.sector.z = in.take<std::int32_t>();
    position.offset.x = in.take<float>();
    position.offset.y = in.take<float>();
    position.offset.z = in.take<float>();
    return position;
}

// What a look's yes and noes are written as, together.
constexpr std::uint8_t kFlying = 1;
constexpr std::uint8_t kBehind = 2;
constexpr std::uint8_t kJumped = 4;

void put_look(Out& out, const Look& look) {
    out.put(look.seat);
    put_position(out, look.eye);
    put_position(out, look.aim);
    out.put(look.wider);
    out.put(look.facing.x);
    out.put(look.facing.y);
    out.put(look.facing.z);
    out.put(static_cast<std::uint8_t>((look.flying ? kFlying : 0U) | (look.behind ? kBehind : 0U) |
                                      (look.jumped ? kJumped : 0U)));
}

Look take_look(In& in) {
    Look look;
    look.seat = in.take<std::uint32_t>();
    look.eye = take_position(in);
    look.aim = take_position(in);
    look.wider = in.take<float>();
    look.facing.x = in.take<float>();
    look.facing.y = in.take<float>();
    look.facing.z = in.take<float>();
    const auto flags = in.take<std::uint8_t>();
    look.flying = (flags & kFlying) != 0;
    look.behind = (flags & kBehind) != 0;
    look.jumped = (flags & kJumped) != 0;
    return look;
}

} // namespace

bool Recorder::start(const std::filesystem::path& path, std::string_view before) {
    // Another recording may have been made before this one.
    if (file_.is_open()) {
        file_.close();
    }
    file_.clear();
    frames_ = 0;
    file_.open(path, std::ios::binary | std::ios::trunc);
    if (!file_) {
        return false;
    }
    Out out;
    out.put_text(before);
    file_ << kMagic << out.bytes();
    file_.flush();
    return file_.good();
}

void Recorder::frame(const RecordedFrame& frame) {
    if (!file_.is_open()) {
        return;
    }
    Out out;
    out.put(static_cast<std::uint8_t>(frame.marked));
    out.put(frame.ticks);
    out.put(frame.seconds);
    out.put(frame.between);
    out.put(static_cast<std::uint32_t>(frame.looks.size()));
    for (const Look& look : frame.looks) {
        put_look(out, look);
    }
    out.put_text(frame.taped);
    file_ << out.bytes();
    frames_ += 1;
    if (frame.marked || frames_ % kFlushEvery == 0) {
        file_.flush();
    }
}

std::optional<Recording> read_recording(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (!bytes.starts_with(kMagic)) {
        return std::nullopt;
    }
    In in(std::string_view(bytes).substr(kMagic.size()));
    Recording recording;
    recording.before = in.take_text();
    if (in.short_of()) {
        return std::nullopt;
    }
    // A frame cut short, by the game stopping as it was written, is left
    // out.
    while (!in.done()) {
        RecordedFrame frame;
        frame.marked = in.take<std::uint8_t>() != 0;
        frame.ticks = in.take<std::uint32_t>();
        frame.seconds = in.take<float>();
        frame.between = in.take<float>();
        const auto looks = in.take<std::uint32_t>();
        for (std::uint32_t i = 0; i < looks && !in.short_of(); ++i) {
            frame.looks.push_back(take_look(in));
        }
        frame.taped = in.take_text();
        if (in.short_of()) {
            break;
        }
        recording.frames.push_back(std::move(frame));
    }
    return recording;
}

std::filesystem::path next_recording(const std::filesystem::path& folder, std::size_t kept) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::vector<std::filesystem::path> there;
    for (std::filesystem::directory_iterator file(folder, error);
         !error && file != std::filesystem::directory_iterator(); file.increment(error)) {
        if (file->path().extension() == ".rec") {
            there.push_back(file->path());
        }
    }
    // Named by when they were made, so the oldest come first.
    std::ranges::sort(there);
    while (!there.empty() && there.size() + 1 > kept) {
        std::filesystem::remove(there.front(), error);
        there.erase(there.begin());
    }

    SDL_Time now = 0;
    SDL_DateTime when{};
    std::array<char, 32> name{};
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &when, true)) {
        SDL_snprintf(name.data(), name.size(), "%04d-%02d-%02d-%02d%02d%02d", when.year, when.month,
                     when.day, when.hour, when.minute, when.second);
    } else {
        SDL_snprintf(name.data(), name.size(), "recording");
    }
    std::filesystem::path path = folder / (std::string(name.data()) + ".rec");
    for (int again = 2; std::filesystem::exists(path, error); ++again) {
        path = folder / (std::string(name.data()) + "-" + std::to_string(again) + ".rec");
    }
    return path;
}

} // namespace client
