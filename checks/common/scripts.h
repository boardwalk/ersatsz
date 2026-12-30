#pragma once

#include "dungeon/generator.h"
#include "script/scripts.h"
#include "sim/scripts.h"

#include <memory>
#include <string_view>

namespace check {

// The size of the small game's character, in metres.
inline constexpr float kBodyRadius = 0.35F;
inline constexpr float kBodyHeight = 1.6F;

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

// The small game's only place, by itself on a level field.
[[nodiscard]] inline dungeon::GeneratedDungeon make_hall(std::uint64_t seed, world::Cell low) {
    return get_dungeons()->make_alone("tower", "hall", seed, low);
}

} // namespace check
