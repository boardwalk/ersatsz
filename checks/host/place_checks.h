#pragma once

#include "land/map_land.h"

#include <filesystem>
#include <memory>

// Checks how places are placed, saved and shown. The map makes level land.
namespace hostcheck {

void check_planner(const std::shared_ptr<const land::MapLand>& map);
void check_places(const std::shared_ptr<const land::MapLand>& map,
                  const std::filesystem::path& keep);
void check_place_range(const std::shared_ptr<const land::MapLand>& map);

} // namespace hostcheck
