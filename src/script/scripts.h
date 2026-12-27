#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace script {

// The text of each script of a game, by its path from the game's folder without
// ".luau", such as "kinds/door".
using Scripts = std::map<std::string, std::string, std::less<>>;
// Whatever runs the same world must share these, so that it runs the same scripts.
using SharedScripts = std::shared_ptr<const Scripts>;

// Adds a script, or all in a folder and the folders in it. Throws if one cannot be read.
void add_scripts(Scripts& scripts, const std::filesystem::path& place);

// Reads the game's kinds, dungeons and planner. Those of the interface are apart,
// because every client has its own.
[[nodiscard]] SharedScripts read_scripts();

// Reads them only if the file "reload" is among them, and deletes that file. So all of the
// scripts can be put in place before any is read. Returns null otherwise.
[[nodiscard]] SharedScripts take_new_scripts();

} // namespace script
