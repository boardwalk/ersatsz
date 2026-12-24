#pragma once

#include "land/map_land.h"

#include <filesystem>
#include <memory>

// Checks of what a host does so that crashes are rare and lose little.
namespace hostcheck {

// A host saves while the game goes on, so a crash loses at most a minute.
void check_saving_while_playing(const std::shared_ptr<const land::MapLand>& map,
                                const std::filesystem::path& keep);

// Requests that a character does not accept never reach its script, or the
// clients.
void check_invalid_requests(const std::shared_ptr<const land::MapLand>& map);

} // namespace hostcheck
