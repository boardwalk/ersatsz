#include "files/files.h"

#include <fstream>
#include <ios>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// After windows.h, which it needs.
#include <sddl.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace files {

namespace {

void make_parent_folder(const std::filesystem::path& path) {
    if (path.has_parent_path()) {
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
    }
}

// Creates an empty file that only the owner can ever open. A file left by a
// crash is removed first, as others may have it open.
bool create_private_file(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
#ifdef _WIN32
    // For the owner and the system only, whatever the folder's own permissions are.
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;FA;;;OW)(A;;FA;;;SY)", SDDL_REVISION_1, &attributes.lpSecurityDescriptor,
            nullptr) == 0) {
        return false;
    }
    HANDLE const file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(attributes.lpSecurityDescriptor);
    return file != INVALID_HANDLE_VALUE && CloseHandle(file) != 0;
#else
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the system's own.
    const int file = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    return file >= 0 && close(file) == 0;
#endif
}

// Waits until the contents are on the disk.
bool flush_to_disk(const std::filesystem::path& path) {
#ifdef _WIN32
    HANDLE const file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    const bool is_flushed = FlushFileBuffers(file) != 0;
    return CloseHandle(file) != 0 && is_flushed;
#else
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the system's own.
    const int file = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (file < 0) {
        return false;
    }
    const bool is_flushed = fsync(file) == 0;
    return close(file) == 0 && is_flushed;
#endif
}

} // namespace

std::optional<std::string> read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string bytes;
    const auto read_more = [&](std::size_t most) {
        const std::size_t before = bytes.size();
        bytes.resize_and_overwrite(before + most, [&](char* to, std::size_t) {
            in.read(to + before, static_cast<std::streamsize>(most));
            return before + static_cast<std::size_t>(in.gcount());
        });
    };
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    read_more(error ? 0 : static_cast<std::size_t>(size));
    // Some files do not tell their size, such as those in /proc.
    while (in && in.peek() != std::ifstream::traits_type::eof()) {
        constexpr std::size_t kBlock = std::size_t{64} * 1024;
        read_more(kBlock);
    }
    if (in.bad()) {
        return std::nullopt;
    }
    return bytes;
}

bool write(const std::filesystem::path& path, std::span<const std::string_view> parts,
           Readers readers) {
    make_parent_folder(path);
    std::filesystem::path temporary = path;
    temporary += ".new";
    std::error_code error;
    bool written = false;
    if (readers == Readers::Any || create_private_file(temporary)) {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        for (const std::string_view part : parts) {
            out.write(part.data(), static_cast<std::streamsize>(part.size()));
        }
        out.flush();
        written = static_cast<bool>(out);
    }
    // Or a power cut could leave an empty file under the new name. The others can be made
    // again, and are written during play.
    if (written && readers == Readers::Owner) {
        written = flush_to_disk(temporary);
    }
    if (written) {
        std::filesystem::rename(temporary, path, error);
        written = !error;
    }
    if (!written) {
        std::filesystem::remove(temporary, error);
    }
    return written;
}

bool write(const std::filesystem::path& path, std::string_view bytes, Readers readers) {
    return write(path, std::span<const std::string_view>(&bytes, 1), readers);
}

#ifdef _WIN32

std::optional<FileLock> FileLock::acquire(const std::filesystem::path& path, bool& already_locked) {
    make_parent_folder(path);
    HANDLE const file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    already_locked = file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION;
    if (file == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }
    return FileLock(reinterpret_cast<std::intptr_t>(file));
}

FileLock::~FileLock() {
    if (handle_ != kNone) {
        CloseHandle(reinterpret_cast<HANDLE>(handle_));
    }
}

#else

std::optional<FileLock> FileLock::acquire(const std::filesystem::path& path, bool& already_locked) {
    make_parent_folder(path);
    already_locked = false;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the system's own.
    const int file = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (file < 0) {
        return std::nullopt;
    }
    if (flock(file, LOCK_EX | LOCK_NB) != 0) {
        already_locked = errno == EWOULDBLOCK;
        close(file);
        return std::nullopt;
    }
    return FileLock(file);
}

FileLock::~FileLock() {
    if (handle_ != kNone) {
        close(static_cast<int>(handle_));
    }
}

#endif

} // namespace files
