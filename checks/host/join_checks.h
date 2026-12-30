#pragma once

#include "land/map_land.h"

#include <filesystem>
#include <memory>

namespace hostcheck {

// Old worlds that are moved aside, a crowd of new characters, and what clients are told of
// their logins.
void check_joining(const std::shared_ptr<const land::MapLand>& map,
                   const std::filesystem::path& folder);

} // namespace hostcheck
