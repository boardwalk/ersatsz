#pragma once

#include "land/map_land.h"

#include <filesystem>
#include <memory>

namespace hostcheck {

// Places that nobody was near for a while are forgotten, apart from what should
// stay, and made again when someone comes back.
void check_forgetting(const std::shared_ptr<const land::MapLand>& map,
                      const std::filesystem::path& keep);

} // namespace hostcheck
