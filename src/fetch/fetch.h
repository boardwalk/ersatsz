// Fetching the files the game does not carry (assets/assets.h): each is
// downloaded once, opened (seal/seal.h), checked against the hash the
// manifest gives, and kept in the cache by that hash. The cache holds what
// the manifest names and nothing else.
#pragma once

#include "assets/assets.h"

#include <filesystem>
#include <functional>
#include <string_view>

namespace fetch {

// Whether a file is carried, so needs no fetching.
using Carried = std::function<bool(std::string_view name)>;

// Brings `cache` to what `manifest` names, for the files not carried: what
// is in it that the manifest does not name is taken away, and what the
// manifest names and it does not have is fetched. If every file is carried,
// as in the repository, the cache is not looked at at all. False, having
// said why in the log, if a file could not be had.
[[nodiscard]] bool bring_up_to_date(const assets::Manifest& manifest,
                                    const std::filesystem::path& cache, const Carried& carried);

// The same for the game's own manifest and cache, if it has a manifest.
[[nodiscard]] bool bring_up_to_date();

} // namespace fetch
