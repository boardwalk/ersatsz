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

constexpr Level kDefaultLevel = Level::Info;
constexpr std::array<std::string_view, 6> kLevels = {
    "off", "error", "warn", "info", "debug", "trace",
};

std::optional<Level> parse_level(std::string_view name) {
    for (std::size_t level = 0; level < kLevels.size(); ++level) {
        if (kLevels.at(level) == name) {
            return static_cast<Level>(level);
        }
    }
    return std::nullopt;
}

bool is_within(std::string_view name, std::string_view prefix) {
    return name.starts_with(prefix) && (name.size() == prefix.size() || name[prefix.size()] == '.');
}

struct TagLevel {
    std::string name;
    Level level = kDefaultLevel;
};

// Made by the first tag, because the order of globals is not known.
struct State {
    std::string filter;
    std::deque<TagLevel> tags;
    std::FILE* out = stderr;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();

    State() {
        // Safe, as no other thread runs yet.
        if (const char* level_text = std::getenv("ERSATSZ_LOG"); level_text != nullptr) {
            filter = level_text;
            std::string invalid_parts;
            static_cast<void>(find_level(filter, "", &invalid_parts));
            if (!invalid_parts.empty()) {
                static_cast<void>(std::fprintf(
                    stderr, "ersatsz: ERSATSZ_LOG: \"%s\" is not understood, and is left out\n",
                    invalid_parts.c_str()));
            }
        }
    }
};

State& get_state() {
    static State all;
    return all;
}

constexpr Level kFallback = kDefaultLevel;

} // namespace

Level find_level(std::string_view filter, std::string_view name, std::string* invalid_parts) {
    Level level = kDefaultLevel;
    std::size_t matched_length = 0;
    while (!filter.empty()) {
        const std::size_t comma = filter.find(',');
        const std::string_view part = filter.substr(0, comma);
        filter.remove_prefix(comma == std::string_view::npos ? filter.size() : comma + 1);
        if (part.empty()) {
            continue;
        }
        const std::size_t equals = part.find('=');
        const std::string_view prefix =
            equals == std::string_view::npos ? "" : part.substr(0, equals);
        const std::optional<Level> level_text =
            parse_level(equals == std::string_view::npos ? part : part.substr(equals + 1));
        if (!level_text || (equals != std::string_view::npos && prefix.empty())) {
            if (invalid_parts != nullptr) {
                invalid_parts->append(invalid_parts->empty() ? "" : ", ").append(part);
            }
            continue;
        }
        if (prefix.empty() ? matched_length == 0
                           : (is_within(name, prefix) && prefix.size() >= matched_length)) {
            level = *level_text;
            matched_length = prefix.size();
        }
    }
    return level;
}

Tag::Tag(const char* name) noexcept : name_(name), level_(&kFallback) {
    try {
        State& all = get_state();
        for (const TagLevel& slot : all.tags) {
            if (slot.name == name_) {
                name_ = slot.name;
                level_ = &slot.level;
                return;
            }
        }
        const TagLevel& slot =
            all.tags.emplace_back(std::string(name_), find_level(all.filter, name_));
        name_ = slot.name;
        level_ = &slot.level;
    } catch (...) {
        level_ = &kFallback;
    }
}

bool write_to_file(const std::filesystem::path& file) {
    State& all = get_state();
    std::FILE* opened_file = std::fopen(file.string().c_str(), "w");
    if (opened_file == nullptr) {
        return false;
    }
    std::FILE* previous = std::exchange(all.out, opened_file);
    if (previous != stderr) {
        static_cast<void>(std::fclose(previous));
    }
    return true;
}

int flush() noexcept {
    try {
        std::FILE* out = get_state().out;
        static_cast<void>(std::fflush(out));
        return fileno(out);
    } catch (...) {
        return fileno(stderr);
    }
}

void write(const Tag& tag, Level level, std::string_view format,
           std::format_args arguments) noexcept {
    try {
        const State& all = get_state();
        const std::chrono::duration<double> since = std::chrono::steady_clock::now() - all.start;
        // One write per line, so that lines from different threads do not mix.
        const std::string line = std::format("{:10.3f} {:<5} {}: {}\n", since.count(),
                                             kLevels.at(static_cast<std::size_t>(level)),
                                             tag.get_name(), std::vformat(format, arguments));
        static_cast<void>(std::fwrite(line.data(), 1, line.size(), all.out));
        if (level == Level::Error) {
            static_cast<void>(std::fflush(all.out));
        }
    } catch (...) {
        return;
    }
}

} // namespace logging
