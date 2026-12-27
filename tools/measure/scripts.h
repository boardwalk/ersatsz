#pragma once

#include "script/scripts.h"

namespace measure {

// Reads the game's scripts once.
[[nodiscard]] inline const script::SharedScripts& get_scripts() {
    static const script::SharedScripts scripts = script::read_scripts();
    return scripts;
}

} // namespace measure
