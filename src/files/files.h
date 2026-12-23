#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace files {

// Returns nothing if the file cannot be read.
[[nodiscard]] std::optional<std::string> read(const std::filesystem::path& path);

// Users of the machine who may read the file.
enum class Readers : std::uint8_t {
    Any,
    Owner,
};

// Writes a temporary file and renames it, so the old file is never half
// overwritten. Creates the folder. Returns false on failure.
[[nodiscard]] bool write(const std::filesystem::path& path, std::span<const std::string_view> parts,
                         Readers readers = Readers::Any);
[[nodiscard]] bool write(const std::filesystem::path& path, std::string_view bytes,
                         Readers readers = Readers::Any);

// Creates the file and its folder if needed. A crash can leave part of the
// data.
[[nodiscard]] bool append(const std::filesystem::path& path, std::string_view bytes);

// Lets one program at a time use a file. The system releases it when the
// program ends, even after a crash.
class FileLock {
public:
    // Creates the file if needed. Sets `already_locked` if another program has
    // it.
    [[nodiscard]] static std::optional<FileLock> acquire(const std::filesystem::path& path,
                                                         bool& already_locked);

    FileLock(FileLock&& other) noexcept : handle_(std::exchange(other.handle_, kNone)) {}
    FileLock& operator=(FileLock&& other) noexcept {
        std::swap(handle_, other.handle_);
        return *this;
    }
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    ~FileLock();

private:
    // A handle on Windows, and a file descriptor elsewhere.
    static constexpr std::intptr_t kNone = -1;
    explicit FileLock(std::intptr_t held) : handle_(held) {}

    std::intptr_t handle_ = kNone;
};

} // namespace files
