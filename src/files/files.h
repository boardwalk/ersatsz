// Reading a file whole, and writing one whole or not at all.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace files {

// Everything in a file, as it is, byte for byte; nothing if it cannot be
// read.
[[nodiscard]] std::optional<std::string> read(const std::filesystem::path& path);

// Who on the machine may read a file that is written.
enum class Readers : std::uint8_t {
    // Whoever the system's own rules let.
    Any,
    // Its owner alone, from before anything is in it.
    Owner,
};

// Puts `parts`, one after another, in a file in place of whatever was
// there: whole, or not at all. They are written to a file beside it first,
// which is then put in its place, so a program stopped as it writes leaves
// what was there before. Makes the folder it is in if need be. False if it
// could not be written; then nothing has changed.
[[nodiscard]] bool write(const std::filesystem::path& path, std::span<const std::string_view> parts,
                         Readers readers = Readers::Any);
[[nodiscard]] bool write(const std::filesystem::path& path, std::string_view bytes,
                         Readers readers = Readers::Any);

// Adds `bytes` to the end of a file, making it, and the folder it is in, if
// they are not there. A program stopped as it writes may leave only some of
// them.
[[nodiscard]] bool append(const std::filesystem::path& path, std::string_view bytes);

} // namespace files
