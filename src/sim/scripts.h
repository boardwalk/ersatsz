#pragma once

#include "script/scripts.h"
#include "sim/kinds.h"

#include <cstdint>
#include <string>

namespace sim {

// Loads each script kinds/NAME as the rule of the kind NAME. Scripts cannot read
// files, the clock or random numbers.
[[nodiscard]] Kinds load_kinds(const script::SharedScripts& scripts, script::Version version = {});

// The contents of assets/types/sim.luau.
[[nodiscard]] std::string get_script_types();

} // namespace sim
