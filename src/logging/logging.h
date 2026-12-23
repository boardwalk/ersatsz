#pragma once

#include <cstdint>
#include <filesystem>
#include <format>
#include <string_view>

// The program's log. Declare a tag at namespace scope: `const logging::Tag
// kLog("store");`. Any thread may write lines. docs/running.md explains
// ERSATSZ_LOG, which chooses the lines that are written.
namespace logging {

// Each level includes the ones before it.
enum class Level : std::uint8_t { Off, Error, Warn, Info, Debug, Trace };

// Collects what it does not understand in `invalid_parts`.
[[nodiscard]] Level find_level(std::string_view filter, std::string_view name,
                               std::string* invalid_parts = nullptr);

// A part of the program. Parts can be nested, as in "net.pack".
class Tag {
public:
    // The name must be a literal.
    explicit Tag(const char* name) noexcept;

    // Only needed before slow work: the log functions check this too.
    [[nodiscard]] bool is_enabled(Level level) const noexcept {
        return level <= *level_;
    }
    [[nodiscard]] std::string_view get_name() const noexcept {
        return name_;
    }

private:
    std::string_view name_;
    const Level* level_;
};

// Until this is called, lines go to the terminal. Returns false on failure.
bool write_to_file(const std::filesystem::path& file);

// Returns the file descriptor of the log, for crash reports.
[[nodiscard]] int flush() noexcept;

void write(const Tag& tag, Level level, std::string_view format,
           std::format_args arguments) noexcept;

// Something failed.
template <typename... Arguments>
void log_error(const Tag& tag, std::format_string<Arguments...> format,
               Arguments&&... arguments) noexcept {
    if (tag.is_enabled(Level::Error)) {
        write(tag, Level::Error, format.get(), std::make_format_args(arguments...));
    }
}

// Something is wrong, but the program can continue.
template <typename... Arguments>
void log_warning(const Tag& tag, std::format_string<Arguments...> format,
                 Arguments&&... arguments) noexcept {
    if (tag.is_enabled(Level::Warn)) {
        write(tag, Level::Warn, format.get(), std::make_format_args(arguments...));
    }
}

template <typename... Arguments>
void log_info(const Tag& tag, std::format_string<Arguments...> format,
              Arguments&&... arguments) noexcept {
    if (tag.is_enabled(Level::Info)) {
        write(tag, Level::Info, format.get(), std::make_format_args(arguments...));
    }
}

template <typename... Arguments>
void log_debug(const Tag& tag, std::format_string<Arguments...> format,
               Arguments&&... arguments) noexcept {
    if (tag.is_enabled(Level::Debug)) {
        write(tag, Level::Debug, format.get(), std::make_format_args(arguments...));
    }
}

template <typename... Arguments>
void log_trace(const Tag& tag, std::format_string<Arguments...> format,
               Arguments&&... arguments) noexcept {
    if (tag.is_enabled(Level::Trace)) {
        write(tag, Level::Trace, format.get(), std::make_format_args(arguments...));
    }
}

} // namespace logging
