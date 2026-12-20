#include "client/dated.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <string>
#include <system_error>
#include <vector>

namespace client {

std::filesystem::path next_dated(const std::filesystem::path& folder, std::string_view extension,
                                 std::size_t kept) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::vector<std::filesystem::path> there;
    for (std::filesystem::directory_iterator file(folder, error);
         !error && file != std::filesystem::directory_iterator(); file.increment(error)) {
        if (file->path().extension() == extension) {
            there.push_back(file->path());
        }
    }
    // Named by when they were made, so the oldest come first.
    std::ranges::sort(there);
    while (!there.empty() && there.size() + 1 > kept) {
        std::filesystem::remove(there.front(), error);
        there.erase(there.begin());
    }

    SDL_Time now = 0;
    SDL_DateTime when{};
    std::array<char, 32> name{};
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &when, true)) {
        SDL_snprintf(name.data(), name.size(), "%04d-%02d-%02d-%02d%02d%02d", when.year, when.month,
                     when.day, when.hour, when.minute, when.second);
    } else {
        SDL_snprintf(name.data(), name.size(), "undated");
    }
    const std::string dated = name.data();
    std::filesystem::path path = folder / std::string(dated).append(extension);
    for (int again = 2; std::filesystem::exists(path, error); ++again) {
        path = folder / (dated + "-" + std::to_string(again)).append(extension);
    }
    return path;
}

} // namespace client
