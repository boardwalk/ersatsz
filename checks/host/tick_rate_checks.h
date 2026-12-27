#pragma once

#include "land/map_land.h"

#include <filesystem>
#include <memory>

namespace hostcheck {

void check_tick_rate_changed(const std::shared_ptr<const land::MapLand>& map,
                             const std::filesystem::path& folder);

} // namespace hostcheck
