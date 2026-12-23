#pragma once

#include "sim/object.h"

#include <filesystem>
#include <string>

namespace sim {

// Loads every NAME.luau in a folder as the rule of the kind NAME. Scripts
// cannot read files, the clock or random numbers.
[[nodiscard]] Kinds load_kinds(const std::filesystem::path& folder);

// The contents of assets/types/sim.luau.
[[nodiscard]] std::string get_script_types();

} // namespace sim
