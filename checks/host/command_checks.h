#pragma once

#include "land/map_land.h"

#include <filesystem>
#include <memory>

namespace hostcheck {

// Only admins can send commands, and a mistyped one does nothing.
void check_commands(const std::shared_ptr<const land::MapLand>& map,
                    const std::filesystem::path& folder);

} // namespace hostcheck
