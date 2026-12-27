#include "user/folder.h"

#include <SDL3/SDL.h>

namespace user {

std::optional<std::filesystem::path> get_user_folder() {
    char* folder = SDL_GetPrefPath("", "ersatsz");
    if (folder == nullptr) {
        return std::nullopt;
    }
    std::filesystem::path path(folder);
    SDL_free(folder);
    return path;
}

} // namespace user
