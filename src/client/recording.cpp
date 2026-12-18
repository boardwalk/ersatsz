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

constexpr std::string_view kMagic = "ersatsz recording 2\n";
// Written out at least this often, in frames, so that little is lost if the
// game stops without warning.
constexpr std::uint64_t kFlushEvery = 60;

// What kind of event a recorded one is, in the file.
enum class Kind : std::uint8_t {
    none = 0,
    key = 1,
    motion = 2,
    wheel = 3,
    button = 4,
    pad = 5,
    pad_button = 6,
    pad_axis = 7,
};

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

void put_event(Out& out, const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        out.put(Kind::key);
        out.put(static_cast<std::uint8_t>(event.key.down));
        out.put(static_cast<std::uint8_t>(event.key.repeat));
        out.put(static_cast<std::uint32_t>(event.key.scancode));
        out.put(static_cast<std::uint32_t>(event.key.key));
        break;
    case SDL_EVENT_MOUSE_MOTION:
        out.put(Kind::motion);
        out.put(static_cast<std::uint32_t>(event.motion.state));
        out.put(event.motion.xrel);
        out.put(event.motion.yrel);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        out.put(Kind::wheel);
        out.put(event.wheel.y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        out.put(Kind::button);
        out.put(static_cast<std::uint8_t>(event.button.down));
        out.put(event.button.button);
        out.put(static_cast<std::uint64_t>(event.button.timestamp));
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
        out.put(Kind::pad);
        out.put(static_cast<std::uint8_t>(event.type == SDL_EVENT_GAMEPAD_ADDED));
        out.put(static_cast<std::uint32_t>(event.gdevice.which));
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        out.put(Kind::pad_button);
        out.put(static_cast<std::uint8_t>(event.gbutton.down));
        out.put(static_cast<std::uint32_t>(event.gbutton.which));
        out.put(event.gbutton.button);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        out.put(Kind::pad_axis);
        out.put(static_cast<std::uint32_t>(event.gaxis.which));
        out.put(event.gaxis.axis);
        out.put(event.gaxis.value);
        break;
    default:
        break;
    }
}

// The event read, or nothing if what was read is not one.
std::optional<SDL_Event> take_event(In& in) {
    SDL_Event event{};
    switch (in.take<Kind>()) {
    case Kind::key: {
        const bool down = in.take<std::uint8_t>() != 0;
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.down = down;
        event.key.repeat = in.take<std::uint8_t>() != 0;
        event.key.scancode = static_cast<SDL_Scancode>(in.take<std::uint32_t>());
        event.key.key = in.take<std::uint32_t>();
        break;
    }
    case Kind::motion:
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.state = in.take<std::uint32_t>();
        event.motion.xrel = in.take<float>();
        event.motion.yrel = in.take<float>();
        break;
    case Kind::wheel:
        event.type = SDL_EVENT_MOUSE_WHEEL;
        event.wheel.y = in.take<float>();
        break;
    case Kind::button: {
        const bool down = in.take<std::uint8_t>() != 0;
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.down = down;
        event.button.button = in.take<std::uint8_t>();
        event.button.timestamp = in.take<std::uint64_t>();
        break;
    }
    case Kind::pad:
        event.type =
            in.take<std::uint8_t>() != 0 ? SDL_EVENT_GAMEPAD_ADDED : SDL_EVENT_GAMEPAD_REMOVED;
        event.gdevice.which = in.take<std::uint32_t>();
        break;
    case Kind::pad_button: {
        const bool down = in.take<std::uint8_t>() != 0;
        event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
        event.gbutton.down = down;
        event.gbutton.which = in.take<std::uint32_t>();
        event.gbutton.button = in.take<std::uint8_t>();
        break;
    }
    case Kind::pad_axis:
        event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        event.gaxis.which = in.take<std::uint32_t>();
        event.gaxis.axis = in.take<std::uint8_t>();
        event.gaxis.value = in.take<std::int16_t>();
        break;
    default:
        return std::nullopt;
    }
    return event;
}

} // namespace

bool recorded(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return true;
    default:
        return false;
    }
}

bool Recorder::start(const std::filesystem::path& path, const std::vector<KeptFile>& kept) {
    file_.open(path, std::ios::binary | std::ios::trunc);
    if (!file_) {
        return false;
    }
    Out out;
    out.put(static_cast<std::uint32_t>(kept.size()));
    for (const KeptFile& one : kept) {
        out.put_text(one.name);
        out.put_text(one.text);
    }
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
    out.put(static_cast<std::uint32_t>(frame.events.size()));
    for (const SDL_Event& event : frame.events) {
        put_event(out, event);
    }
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
    const auto files = in.take<std::uint32_t>();
    for (std::uint32_t i = 0; i < files && !in.short_of(); ++i) {
        KeptFile one;
        one.name = in.take_text();
        one.text = in.take_text();
        recording.kept.push_back(std::move(one));
    }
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
        const auto events = in.take<std::uint32_t>();
        bool whole = !in.short_of();
        for (std::uint32_t i = 0; i < events && whole; ++i) {
            const std::optional<SDL_Event> event = take_event(in);
            whole = event && !in.short_of();
            if (whole) {
                frame.events.push_back(*event);
            }
        }
        if (!whole) {
            break;
        }
        recording.frames.push_back(std::move(frame));
    }
    return recording;
}

std::vector<KeptFile> kept_files(const std::filesystem::path& folder) {
    std::vector<KeptFile> kept;
    std::error_code error;
    for (std::filesystem::directory_iterator file(folder, error);
         !error && file != std::filesystem::directory_iterator(); file.increment(error)) {
        const std::string name = file->path().filename().string();
        const bool keeps = name == "places.txt" || name == "locks.txt" ||
                           (name.starts_with("player-") && name.ends_with(".txt"));
        if (!keeps || !file->is_regular_file(error)) {
            continue;
        }
        std::ifstream in(file->path(), std::ios::binary);
        kept.push_back({
            .name = name,
            .text =
                std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()),
        });
    }
    std::ranges::sort(kept, {}, &KeptFile::name);
    return kept;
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
