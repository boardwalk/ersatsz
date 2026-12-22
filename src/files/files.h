// Reading a file whole, writing one whole or not at all, and claiming one.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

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

// A file claimed: while this is, no other claim on it is given, to this
// program or another. The system gives it up when the program ends, however
// it does, so what is left of the file says nothing.
class Claim {
public:
    // Claims a file, making it, and the folder it is in, if they are not
    // there. Nothing if it cannot be; then `taken` is whether that is because
    // it is claimed already.
    [[nodiscard]] static std::optional<Claim> of(const std::filesystem::path& path, bool& taken);

    Claim(Claim&& other) noexcept : held_(std::exchange(other.held_, kNone)) {}
    Claim& operator=(Claim&& other) noexcept {
        std::swap(held_, other.held_);
        return *this;
    }
    Claim(const Claim&) = delete;
    Claim& operator=(const Claim&) = delete;
    ~Claim();

private:
    // What the system knows the open file by, of whichever system.
    static constexpr std::intptr_t kNone = -1;
    explicit Claim(std::intptr_t held) : held_(held) {}

    std::intptr_t held_ = kNone;
};

} // namespace files
