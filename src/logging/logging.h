// What the program says of itself as it runs: lines for whoever looks into
// what went on, each with how much it matters and which part of the
// program said it.
//
//     namespace { const logging::Tag kLog("store"); }
//     logging::warn(kLog, "{} could not be read", path);
//
// Lines go to the terminal's error stream until they are sent to a file
// (to), which is written as files are: a line is in the file when enough
// have been said after it, or at once if it is an error, or when the
// program ends as it should. A program that dies otherwise loses its last
// lines.
//
// Which lines are written is read once, as the program starts, from the
// environment's ERSATSZ_LOG, as Rust's RUST_LOG is: levels and names with
// commas between,
//
//     ERSATSZ_LOG=warn,net=debug,sim.objects=trace
//
// A level alone is for everything; NAME=LEVEL is for the tag of that name
// and those under it (net.pack is under net), and the longest name that
// fits a tag is the one that counts. The levels are off, error, warn,
// info, debug and trace. With nothing said, info and what matters more is
// written.
//
// A line that is not written costs a comparison: what it would say is not
// put together. What is given to say is still worked out, so something
// costly to work out goes behind tag.on(level).
//
// Tags are made before the program's threads are: as it starts, at
// namespace scope. Lines may be said from any thread.
#pragma once

#include <cstdint>
#include <filesystem>
#include <format>
#include <string_view>

namespace logging {

// How much a line matters: each level is written with those above it.
enum class Level : std::uint8_t { Off, Error, Warn, Info, Debug, Trace };

// The level `filter` gives the tag called `name`: see above. What is not
// understood in a filter is left out of it, and named in `wrong` if that
// is given.
[[nodiscard]] Level level_of(std::string_view filter, std::string_view name,
                             std::string* wrong = nullptr);

// A part of the program, by name: letters with dots between, the wider
// part first.
class Tag {
public:
    // The name is kept as it is given: text that lasts as long as the
    // program does, as what is written between quotes does.
    explicit Tag(const char* name) noexcept;

    // Whether lines of this level are written for it.
    [[nodiscard]] bool on(Level level) const noexcept {
        return level <= *level_;
    }
    [[nodiscard]] std::string_view name() const noexcept {
        return name_;
    }

private:
    std::string_view name_;
    const Level* level_;
};

// Sends the lines to a file from now on, made new. False if it cannot be
// written, and then they go where they went.
bool to(const std::filesystem::path& file);

// Writes out every line still waiting to be, and gives the descriptor of
// the file they go to: for a program that is failing, which writes what
// it last has to say straight to it.
[[nodiscard]] int flush() noexcept;

// Writes a line, whatever its level: what the functions below come to.
void write(const Tag& tag, Level level, std::string_view format, std::format_args with) noexcept;

// Something is wrong, and what was to be done was not.
template <typename... With>
void error(const Tag& tag, std::format_string<With...> format, With&&... with) noexcept {
    if (tag.on(Level::Error)) {
        write(tag, Level::Error, format.get(), std::make_format_args(with...));
    }
}

// Something is not as it should be, and the program goes on.
template <typename... With>
void warn(const Tag& tag, std::format_string<With...> format, With&&... with) noexcept {
    if (tag.on(Level::Warn)) {
        write(tag, Level::Warn, format.get(), std::make_format_args(with...));
    }
}

// What happened, for whoever reads the log of a run that went well.
template <typename... With>
void info(const Tag& tag, std::format_string<With...> format, With&&... with) noexcept {
    if (tag.on(Level::Info)) {
        write(tag, Level::Info, format.get(), std::make_format_args(with...));
    }
}

// What helps to find a fault in this part.
template <typename... With>
void debug(const Tag& tag, std::format_string<With...> format, With&&... with) noexcept {
    if (tag.on(Level::Debug)) {
        write(tag, Level::Debug, format.get(), std::make_format_args(with...));
    }
}

// Everything this part does, step by step.
template <typename... With>
void trace(const Tag& tag, std::format_string<With...> format, With&&... with) noexcept {
    if (tag.on(Level::Trace)) {
        write(tag, Level::Trace, format.get(), std::make_format_args(with...));
    }
}

} // namespace logging
