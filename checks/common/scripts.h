#pragma once

#include "script/scripts.h"
#include "sim/scripts.h"

namespace check {

// Reads the scripts once. Call assets::use_game() before this.
[[nodiscard]] inline const script::SharedScripts& get_scripts() {
    static const script::SharedScripts scripts = script::read_scripts();
    return scripts;
}

[[nodiscard]] inline sim::Kinds load_kinds() {
    return sim::load_kinds(get_scripts());
}

} // namespace check
