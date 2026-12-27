#pragma once

#include "dungeon/generator.h"
#include "script/scripts.h"

namespace measure {

// Reads the game's scripts once.
[[nodiscard]] inline const script::SharedScripts& get_scripts() {
    static const script::SharedScripts scripts = script::read_scripts();
    return scripts;
}

[[nodiscard]] inline const dungeon::Generator& get_dungeons() {
    static const dungeon::Generator dungeons(get_scripts());
    return dungeons;
}

} // namespace measure
