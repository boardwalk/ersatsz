#include "logging/logging.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <optional>
#include <string>
#include <utility>

namespace logging {
namespace {

constexpr Level kUnlessSaid = Level::Info;
constexpr std::array<std::string_view, 6> kLevels = {
    "off", "error", "warn", "info", "debug", "trace",
};

std::optional<Level> level_named(std::string_view name) {
    for (std::size_t level = 0; level < kLevels.size(); ++level) {
        if (kLevels.at(level) == name) {
            return static_cast<Level>(level);
        }
    }
    return std::nullopt;
}

// Whether the tag called `name` is the one called `wider` or one under it.
bool under(std::string_view name, std::string_view wider) {
    return name.starts_with(wider) && (name.size() == wider.size() || name[wider.size()] == '.');
}

// A tag's name and its level, kept where it does not move.
struct Slot {
    std::string name;
    Level level = kUnlessSaid;
};

// Everything the log holds. It is made when it is first wanted, which is
// by the first tag made, so that tags may be made in any order as the
// program starts.
struct State {
    std::string filter;
    std::deque<Slot> slots;
    std::FILE* out = stderr;
    std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();

    State() {
        // Nothing else of the program runs yet, to change the environment.
        if (const char* said = std::getenv("ERSATSZ_LOG"); said != nullptr) {
            filter = said;
            std::string wrong;
            static_cast<void>(level_of(filter, "", &wrong));
            if (!wrong.empty()) {
                static_cast<void>(std::fprintf(
                    stderr, "ersatsz: ERSATSZ_LOG: \"%s\" is not understood, and is left out\n",
                    wrong.c_str()));
            }
        }
    }
};

State& state() {
    static State all;
    return all;
}

// What every tag is given if the log cannot hold it.
constexpr Level kFallback = kUnlessSaid;

} // namespace

Level level_of(std::string_view filter, std::string_view name, std::string* wrong) {
    Level level = kUnlessSaid;
    // How long the name was that gave the level: nothing yet, then a level
    // alone, then names by their length.
    std::size_t fit = 0;
    while (!filter.empty()) {
        const std::size_t comma = filter.find(',');
        const std::string_view part = filter.substr(0, comma);
        filter.remove_prefix(comma == std::string_view::npos ? filter.size() : comma + 1);
        if (part.empty()) {
            continue;
        }
        const std::size_t equals = part.find('=');
        const std::string_view wider =
            equals == std::string_view::npos ? "" : part.substr(0, equals);
        const std::optional<Level> said =
            level_named(equals == std::string_view::npos ? part : part.substr(equals + 1));
        if (!said || (equals != std::string_view::npos && wider.empty())) {
            if (wrong != nullptr) {
                wrong->append(wrong->empty() ? "" : ", ").append(part);
            }
            continue;
        }
        if (wider.empty() ? fit == 0 : (under(name, wider) && wider.size() >= fit)) {
            level = *said;
            fit = wider.size();
        }
    }
    return level;
}

Tag::Tag(const char* name) noexcept : name_(name), level_(&kFallback) {
    try {
        State& all = state();
        for (const Slot& slot : all.slots) {
            if (slot.name == name_) {
                name_ = slot.name;
                level_ = &slot.level;
                return;
            }
        }
        const Slot& slot = all.slots.emplace_back(std::string(name_), level_of(all.filter, name_));
        name_ = slot.name;
        level_ = &slot.level;
    } catch (...) {
        // It keeps the level everything has, and the name it was given.
        level_ = &kFallback;
    }
}

bool to(const std::filesystem::path& file) {
    State& all = state();
    std::FILE* opened = std::fopen(file.string().c_str(), "w");
    if (opened == nullptr) {
        return false;
    }
    std::FILE* before = std::exchange(all.out, opened);
    if (before != stderr) {
        static_cast<void>(std::fclose(before));
    }
    return true;
}

int flush() noexcept {
    try {
        std::FILE* out = state().out;
        static_cast<void>(std::fflush(out));
        return fileno(out);
    } catch (...) {
        // The log could not even be made: nothing waits to be written.
        return fileno(stderr);
    }
}

void write(const Tag& tag, Level level, std::string_view format, std::format_args with) noexcept {
    try {
        const State& all = state();
        const std::chrono::duration<double> since = std::chrono::steady_clock::now() - all.began;
        // A line whole, so that lines said at once from two threads do not
        // run into each other: the stream takes one thing written at a time.
        const std::string line = std::format("{:10.3f} {:<5} {}: {}\n", since.count(),
                                             kLevels.at(static_cast<std::size_t>(level)),
                                             tag.name(), std::vformat(format, with));
        static_cast<void>(std::fwrite(line.data(), 1, line.size(), all.out));
        if (level == Level::Error) {
            static_cast<void>(std::fflush(all.out));
        }
    } catch (...) {
        // A line that cannot be put together is not said.
        return;
    }
}

} // namespace logging
