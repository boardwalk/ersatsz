// Downloads the big files that the game does not ship with into the user's
// cache. The manifest (assets/assets.h) lists them with their hashes.
#pragma once

#include "assets/assets.h"

#include <filesystem>
#include <functional>
#include <string_view>

namespace fetch {

using IsShipped = std::function<bool(std::string_view name)>;

// Downloads missing files and removes any the manifest does not list.
// Returns false, after logging the reason, if a download fails.
[[nodiscard]] bool update_cache(const assets::Manifest& manifest,
                                const std::filesystem::path& cache, const IsShipped& is_shipped);

// Uses the game's own manifest and the user's cache.
[[nodiscard]] bool update_cache();

} // namespace fetch
