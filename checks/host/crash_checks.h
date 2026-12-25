#pragma once

#include "land/map_land.h"

#include <filesystem>
#include <memory>

// Checks of what a host does so that crashes are rare and lose little, and of
// its characters.
namespace hostcheck {

// A host saves while the game goes on, so a crash loses at most a minute. World
// time goes on while a world is closed.
void check_saving(const std::shared_ptr<const land::MapLand>& map,
                  const std::filesystem::path& keep);

// A character gets no invalid requests. One that dies goes back to its bind
// place, however far, and a distant client stays in step.
void check_characters(const std::shared_ptr<const land::MapLand>& map);

} // namespace hostcheck
