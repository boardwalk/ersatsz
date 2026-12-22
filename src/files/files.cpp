#include "files/files.h"

#include <fstream>
#include <ios>
#include <iterator>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace files {

namespace {

// Makes the folder a file goes in, if it has one and it is not there.
void make_folder_of(const std::filesystem::path& path) {
    if (path.has_parent_path()) {
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
    }
}

} // namespace

std::optional<std::string> read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad()) {
        return std::nullopt;
    }
    return bytes;
}

bool write(const std::filesystem::path& path, std::span<const std::string_view> parts,
           Readers readers) {
    make_folder_of(path);
    std::filesystem::path beside = path;
    beside += ".new";
    std::error_code error;
    bool written = false;
    {
        std::ofstream out(beside, std::ios::binary | std::ios::trunc);
        if (out && readers == Readers::Owner) {
            std::filesystem::permissions(
                beside, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                std::filesystem::perm_options::replace, error);
        }
        if (out && !error) {
            for (const std::string_view part : parts) {
                out.write(part.data(), static_cast<std::streamsize>(part.size()));
            }
            out.flush();
            written = static_cast<bool>(out);
        }
    }
    if (written) {
        std::filesystem::rename(beside, path, error);
        written = !error;
    }
    if (!written) {
        std::filesystem::remove(beside, error);
    }
    return written;
}

bool write(const std::filesystem::path& path, std::string_view bytes, Readers readers) {
    return write(path, std::span<const std::string_view>(&bytes, 1), readers);
}

bool append(const std::filesystem::path& path, std::string_view bytes) {
    make_folder_of(path);
    std::ofstream out(path, std::ios::binary | std::ios::app);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    return static_cast<bool>(out);
}

#ifdef _WIN32

std::optional<Claim> Claim::of(const std::filesystem::path& path, bool& taken) {
    make_folder_of(path);
    // Opened to be shared with nobody.
    HANDLE const file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    taken = file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION;
    if (file == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }
    return Claim(reinterpret_cast<std::intptr_t>(file));
}

Claim::~Claim() {
    if (held_ != kNone) {
        CloseHandle(reinterpret_cast<HANDLE>(held_));
    }
}

#else

std::optional<Claim> Claim::of(const std::filesystem::path& path, bool& taken) {
    make_folder_of(path);
    taken = false;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the system's own.
    const int file = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (file < 0) {
        return std::nullopt;
    }
    if (flock(file, LOCK_EX | LOCK_NB) != 0) {
        taken = errno == EWOULDBLOCK;
        close(file);
        return std::nullopt;
    }
    return Claim(file);
}

Claim::~Claim() {
    if (held_ != kNone) {
        close(static_cast<int>(held_));
    }
}

#endif

} // namespace files
