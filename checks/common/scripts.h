#pragma once

#include "dungeon/generator.h"
#include "script/scripts.h"
#include "sim/scripts.h"

#include <memory>
#include <stdexcept>
#include <string_view>

namespace check {

// Reads the scripts once. Call assets::use_game() before this.
[[nodiscard]] inline const script::SharedScripts& get_scripts() {
    static const script::SharedScripts scripts = script::read_scripts();
    return scripts;
}

[[nodiscard]] inline sim::Kinds load_kinds() {
    return sim::load_kinds(get_scripts());
}

[[nodiscard]] inline const dungeon::SharedGenerator& get_dungeons() {
    static const auto dungeons = std::make_shared<const dungeon::Generator>(get_scripts());
    return dungeons;
}

// An envelope of the usual size, for a kind that the scripts must have.
[[nodiscard]] inline world::Box make_envelope(std::string_view kind, world::Cell low) {
    const dungeon::Kind* found = get_dungeons()->find_kind(kind);
    if (found == nullptr) {
        throw std::invalid_argument("there is no such kind of dungeon");
    }
    return dungeon::make_envelope(*found, low);
}

} // namespace check
