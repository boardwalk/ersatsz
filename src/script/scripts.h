#pragma once

#include "record/fields.h"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <string>

namespace script {

// The text of each script of a game, by its path from the game's folder without
// ".luau", such as "kinds/door".
using Scripts = std::map<std::string, std::string, std::less<>>;
// Whatever runs the same world must share these, so that it runs the same scripts.
using SharedScripts = std::shared_ptr<const Scripts>;

// The number of a set of scripts that a host has read. It starts at zero and goes up by
// one each time, so that everyone can say which set they mean.
struct Version {
    std::uint32_t value = 0;

    constexpr auto operator<=>(const Version&) const = default;
    [[nodiscard]] constexpr Version get_next() const {
        return {value + 1};
    }
};

// Saved and sent as its number.
[[nodiscard]] inline record::Value encode(Version version) {
    return record::make_value(version.value);
}

[[nodiscard]] inline bool decode(const record::Value& value, Version& version) {
    return record::read_value(value, version.value);
}

// Adds a script, or all in a folder and the folders in it. Throws if one cannot be read.
void add_scripts(Scripts& scripts, const std::filesystem::path& place);

// Reads the game's kinds, dungeons and planner. Those of the interface are apart,
// because every client has its own.
[[nodiscard]] SharedScripts read_scripts();

} // namespace script

// Written as its number.
template <> struct std::formatter<script::Version> : std::formatter<std::uint32_t> {
    auto format(script::Version version, std::format_context& context) const {
        return std::formatter<std::uint32_t>::format(version.value, context);
    }
};
