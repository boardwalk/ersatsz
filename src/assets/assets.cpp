#include "assets/assets.h"

#include "files/files.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <system_error>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#elif defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace assets {
namespace {

bool is_hash(std::string_view text) {
    return text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}

} // namespace

std::filesystem::path program_folder() {
    std::error_code error;
#ifdef __APPLE__
    std::array<char, 4096> path{};
    auto size = static_cast<std::uint32_t>(path.size());
    if (_NSGetExecutablePath(path.data(), &size) == 0) {
        const std::filesystem::path program = std::filesystem::canonical(path.data(), error);
        if (!error) {
            const std::filesystem::path folder = program.parent_path();
            const std::filesystem::path resources = folder.parent_path() / "Resources";
            const bool in_app =
                folder.filename() == "MacOS" && std::filesystem::is_directory(resources, error);
            return in_app ? resources : folder;
        }
    }
#elif defined(_WIN32)
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length > 0 && length < path.size()) {
        return std::filesystem::path(path.data()).parent_path();
    }
#else
    const std::filesystem::path program = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error) {
        return program.parent_path();
    }
#endif
    return std::filesystem::current_path(error);
}

std::optional<std::filesystem::path> carried(std::string_view name) {
    std::error_code error;
    for (std::filesystem::path folder = program_folder();; folder = folder.parent_path()) {
        std::filesystem::path there = folder / "assets" / name;
        if (std::filesystem::exists(there, error)) {
            return there;
        }
        if (folder == folder.parent_path()) {
            return std::nullopt;
        }
    }
}

std::filesystem::path find(std::string_view name) {
    if (std::optional<std::filesystem::path> there = carried(name)) {
        return *there;
    }
    if (const std::optional<Manifest> fetched = manifest()) {
        for (const Fetched& file : fetched->files) {
            if (file.name == name) {
                return cache() / file.hash;
            }
        }
    }
    return program_folder() / "assets" / name;
}

std::optional<Manifest> manifest_of(std::string_view text) {
    Manifest manifest;
    std::istringstream lines{std::string(text)};
    std::string line;
    while (std::getline(lines, line)) {
        if (const std::size_t note = line.find('#'); note != std::string::npos) {
            line.erase(note);
        }
        std::istringstream words(line);
        std::string first;
        if (!(words >> first)) {
            continue;
        }
        std::string more;
        if (first == "from") {
            if (!(words >> manifest.from) || (words >> more)) {
                return std::nullopt;
            }
            if (!manifest.from.ends_with('/')) {
                manifest.from += '/';
            }
            continue;
        }
        Fetched file;
        file.name = first;
        if (!(words >> file.size >> file.hash) || (words >> more) || !is_hash(file.hash)) {
            return std::nullopt;
        }
        manifest.files.push_back(std::move(file));
    }
    if (manifest.from.empty() && !manifest.files.empty()) {
        return std::nullopt;
    }
    return manifest;
}

std::optional<Manifest> manifest() {
    const std::optional<std::filesystem::path> file = carried("fetched.txt");
    if (!file) {
        return std::nullopt;
    }
    const std::optional<std::string> text = files::read(*file);
    return text ? manifest_of(*text) : std::nullopt;
}

std::filesystem::path cache() {
    std::filesystem::path base;
#ifdef __APPLE__
    if (const char* home = std::getenv("HOME"); home != nullptr) {
        base = std::filesystem::path(home) / "Library" / "Caches";
    }
#elif defined(_WIN32)
    // The user's own folder on this machine, kept apart from what follows
    // them from one machine to another.
    if (const char* local = std::getenv("LOCALAPPDATA"); local != nullptr) {
        base = local;
    }
#else
    if (const char* said = std::getenv("XDG_CACHE_HOME"); said != nullptr && *said != '\0') {
        base = said;
    } else if (const char* home = std::getenv("HOME"); home != nullptr) {
        base = std::filesystem::path(home) / ".cache";
    }
#endif
    return base / "ersatsz" / "assets";
}

} // namespace assets
