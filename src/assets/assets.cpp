#include "assets/assets.h"

#include <array>
#include <cstdint>
#include <system_error>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace assets {
namespace {

// The folder the program is in, or the one it is run from if that cannot
// be told.
std::filesystem::path program_folder() {
    std::error_code error;
#ifdef __APPLE__
    std::array<char, 4096> path{};
    auto size = static_cast<std::uint32_t>(path.size());
    if (_NSGetExecutablePath(path.data(), &size) == 0) {
        const std::filesystem::path program = std::filesystem::canonical(path.data(), error);
        if (!error) {
            return program.parent_path();
        }
    }
#else
    const std::filesystem::path program = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error) {
        return program.parent_path();
    }
#endif
    return std::filesystem::current_path(error);
}

} // namespace

std::filesystem::path find(std::string_view name) {
    const std::filesystem::path beside = program_folder();
    std::error_code error;
    for (std::filesystem::path folder = beside;; folder = folder.parent_path()) {
        std::filesystem::path there = folder / "assets" / name;
        if (std::filesystem::exists(there, error)) {
            return there;
        }
        if (folder == folder.parent_path()) {
            break;
        }
    }
    return beside / "assets" / name;
}

} // namespace assets
